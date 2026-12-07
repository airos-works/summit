"""Loopback push service for the extension worker fixture. Requires websockets."""

import json
import threading
import uuid

from websockets.exceptions import ConnectionClosed
from websockets.sync.server import serve


class FixtureService:
    def __init__(self):
        self.identifier = uuid.uuid4().hex
        self.channels = {}
        self.lock = threading.Lock()
        self.version = 0

    def handle(self, socket):
        try:
            for frame in socket:
                message = json.loads(frame)
                kind = message.get("messageType")
                with self.lock:
                    if kind == "hello":
                        if message.get("uaid") == self.identifier:
                            for channel in self.channels:
                                self.channels[channel] = socket
                        reply = dict(messageType=kind, uaid=self.identifier, status=200, use_webpush=True)
                    elif kind == "register":
                        channel = message["channelID"]
                        self.channels[channel] = socket
                        reply = dict(messageType=kind, channelID=channel, status=200,
                                     pushEndpoint="https://push.summit.invalid/" + channel)
                    elif kind == "unregister":
                        channel = message["channelID"]
                        self.channels.pop(channel, None)
                        reply = dict(messageType=kind, channelID=channel, status=200)
                    elif kind == "ack":
                        print("Acknowledged", message["updates"], flush=True)
                        continue
                    else:
                        reply = {}
                socket.send(json.dumps(reply))
        except ConnectionClosed:
            pass
        finally:
            with self.lock:
                for channel, connection in self.channels.items():
                    if connection is socket:
                        self.channels[channel] = None

    def send_one(self):
        with self.lock:
            active = [(channel, connection) for channel, connection in self.channels.items() if connection]
            if len(active) != 1:
                print(f"Expected one connected fixture subscription, found {len(active)}.")
                return
            channel, connection = active[0]
            self.version += 1
            message = dict(messageType="notification", channelID=channel, version=str(self.version))
        try:
            connection.send(json.dumps(message))
        except ConnectionClosed:
            print("The browser disconnected.")


if __name__ == "__main__":
    fixture = FixtureService()
    with serve(fixture.handle, "127.0.0.1", 18996, subprotocols=["push-notification"], ping_interval=None) as server:
        thread = threading.Thread(target=server.serve_forever)
        thread.start()
        try:
            while input("Press Enter to send one push, or type quit. ").strip().lower() != "quit":
                fixture.send_one()
        except (KeyboardInterrupt, EOFError):
            pass
        finally:
            server.shutdown()
            thread.join()
