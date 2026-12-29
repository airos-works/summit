#!/usr/bin/env python3
"""The servers of share-race.c: https on 24 ports of 127.0.0.1, each keeping a
connection for a few requests or a short pause, so that pools always hold
connections the other end has closed.  share-race-server.py CERT_AND_KEY.pem"""
import asyncio
import random
import ssl
import sys


async def serve(reader, writer):
    try:
        for _ in range(random.randint(1, 8)):
            await asyncio.wait_for(reader.readuntil(b'\r\n\r\n'), random.choice([.05, .3, 1]))
            body = b'x' * random.randint(10, 30000)
            writer.write(b'HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n' % len(body) + body)
            await writer.drain()
    except (OSError, asyncio.TimeoutError, asyncio.IncompleteReadError, ssl.SSLError):
        pass
    finally:
        writer.close()


async def main():
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(sys.argv[1])
    for port in range(24400, 24424):
        await asyncio.start_server(serve, '127.0.0.1', port, ssl=context, backlog=200)
    print('ready', flush=True)
    await asyncio.sleep(600)


asyncio.run(main())
