#!/usr/bin/env python3
"""Linux sandbox audio regression test (#486).

Run python3 linux/tests/audio.py BUILD in a disposable container as a
regular user with no host audio devices or sockets. BUILD contains the
two CMake targets. Uses pulseaudio, pactl, GStreamer and Python GI.
"""
import array
import os
from pathlib import Path
import select
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time

# The wire layout in audio/Channel.h.
DEVICE = struct.Struct("=IBB192s192sxx")
ENUMERATE, PLAY, RECORD = range(3)
CLOSED, OPEN, MUTED = (bytes([n]) for n in range(3))


def receive_audio(stream):
    stream.settimeout(8)
    for _ in range(100):
        packet = stream.recv(4096)
        assert 0 < len(packet) <= 960 and len(packet) % 2 == 0
        if max(array.array("h", packet)) > 100:
            return
    raise AssertionError("Expected sound from the virtual microphone")


def check_channel(ui, renderer):
    def connect(kind, number):
        renderer.send(struct.pack("=II", kind, number))
        reply, rights, _, _ = renderer.recvmsg(1, socket.CMSG_SPACE(4))
        if reply == b"\x00":
            assert not rights
            return None
        assert reply == b"\x01" and len(rights) == 1
        assert rights[0][:2] == (socket.SOL_SOCKET, socket.SCM_RIGHTS)
        return socket.socket(fileno=struct.unpack("i", rights[0][2])[0])

    renderer.settimeout(8)
    renderer.send(struct.pack("=II", ENUMERATE, 0))
    devices = list(DEVICE.iter_unpack(renderer.recv(65536)))
    mic, = [number for number, source, _, _, _ in devices if source]
    speaker, = [number for number, source, _, _, _ in devices if not source]
    assert connect(RECORD, mic) is None
    assert connect(PLAY, mic) is None
    ui.send(OPEN)
    assert connect(RECORD, 0) is None and connect(RECORD, speaker) is None
    with connect(RECORD, mic) as stream:
        receive_audio(stream)
        ui.send(MUTED)
        # Drain any samples already in flight.
        time.sleep(0.3)
        while select.select([stream], [], [], 0)[0]:
            assert stream.recv(1024)
        assert not select.select([stream], [], [], 0.2)[0]
        ui.send(OPEN)
        receive_audio(stream)
        ui.send(CLOSED)
        while stream.recv(1024):
            pass
        assert connect(RECORD, mic) is None
    print("Input requires a grant, respects mute, resumes and closes on revocation")


def check_elements(directory, ui, renderer, helper):
    # GStreamer in this process has no direct connection to the server.
    server = os.environ["PULSE_SERVER"]
    os.environ.update(SUMMIT_AUDIO_FD=str(renderer.fileno()), PULSE_SERVER="unix:/nonexistent",
                      GST_PLUGIN_PATH_1_0=str(directory), GST_REGISTRY="renderer-registry")
    import gi
    gi.require_version("Gst", "1.0")
    from gi.repository import GLib, Gst
    Gst.init()
    playback = Gst.parse_launch("audiotestsrc ! audioconvert ! audioresample ! autoaudiosink name=output")
    monitor = Gst.DeviceMonitor.new()
    monitor.add_filter("Audio/Source", None)
    capture = Gst.Pipeline()

    def pactl(*args):
        return subprocess.check_output(["pactl", "--server", server, *args], text=True).strip()

    def wait_for(check):
        context = GLib.MainContext.default()
        for _ in range(100):
            while context.pending():
                context.iteration(False)
            if check():
                return
            time.sleep(0.05)
        raise AssertionError("Timed out waiting for a device or stream change")

    try:
        playback.set_state(Gst.State.PLAYING)
        assert playback.get_state(5 * Gst.SECOND).state == Gst.State.PLAYING
        output = playback.get_by_name("output").get_child_by_index(0)
        assert output.get_factory().get_name() == "summitaudiosink"
        # Each loop of a video performs a flushing seek. This must not
        # leave an idle stream behind, even after more than 32 loops.
        for _ in range(36):
            assert playback.seek_simple(Gst.Format.TIME, Gst.SeekFlags.FLUSH, 0)
            assert playback.get_state(5 * Gst.SECOND).state == Gst.State.PLAYING
        wait_for(lambda: len(pactl("list", "short", "sink-inputs").splitlines()) == 1)
        playback.set_state(Gst.State.PAUSED)
        wait_for(lambda: not pactl("list", "short", "sink-inputs"))
        playback.set_state(Gst.State.PLAYING)

        # Nothing that happens to the sound may stop the video (#927).
        def no_error():
            message = playback.get_bus().pop_filtered(Gst.MessageType.ERROR)
            assert not message, message.parse_error()

        # The start of a pause closes the stream under a waiting buffer.
        for n in range(300):
            playback.set_state(Gst.State.PAUSED)
            playback.set_state(Gst.State.PLAYING)
            time.sleep(n % 7 / 1000)
        assert playback.get_state(5 * Gst.SECOND).state == Gst.State.PLAYING
        no_error()
        # The sound server drops the stream: a new one follows.
        def inputs():
            return [line.split()[0] for line in pactl("list", "short", "sink-inputs").splitlines()]

        time.sleep(1)
        wait_for(lambda: len(inputs()) == 1)
        first = inputs()
        with socket.socket(socket.AF_UNIX) as commands:
            commands.connect(server.removeprefix("unix:") + "-commands")
            commands.sendall(f"kill-sink-input {first[0]}\n".encode())
            wait_for(lambda: inputs() != first)
        wait_for(lambda: len(inputs()) == 1)
        no_error()
        # A helper that answers too late gives silence, then sound again.
        playback.set_state(Gst.State.PAUSED)
        os.kill(helper, signal.SIGSTOP)
        try:
            assert playback.set_state(Gst.State.PLAYING) != Gst.StateChangeReturn.FAILURE
            time.sleep(0.5)
        finally:
            os.kill(helper, signal.SIGCONT)
        wait_for(lambda: len(inputs()) == 1)
        no_error()
        print("Playback goes on through 300 pauses, a lost stream and a late reply")
        assert monitor.start()
        mic, = monitor.get_devices()
        module = pactl("load-module", "module-sine-source", "source_name=second")
        try:
            wait_for(lambda: len(monitor.get_devices()) == 2)
        finally:
            pactl("unload-module", module)
        wait_for(lambda: monitor.get_devices() == [mic])
        assert not pactl("list", "short", "source-outputs")
        print("Playback released on pause after 36 seeks. Device hotplug preserved the original microphone")
        source = mic.create_element(None)
        sink = Gst.ElementFactory.make("appsink")
        sink.set_property("sync", False)
        capture.add(source)
        capture.add(sink)
        assert source.link(sink)
        ui.send(OPEN)
        capture.set_state(Gst.State.PLAYING)
        sample = sink.emit("try-pull-sample", 8 * Gst.SECOND)
        assert sample and sample.get_buffer().get_size()
        for kind in ("sink-inputs", "source-outputs"):
            assert pactl("list", "short", kind), kind
        print("GStreamer output and a virtual microphone work over the renderer channel")
    finally:
        capture.set_state(Gst.State.NULL)
        playback.set_state(Gst.State.NULL)
        monitor.stop()


def run(directory):
    ui, policy = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    renderer, streams = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    helper = str(directory / "summit-audio")
    pid = os.posix_spawn(helper, [helper], os.environ, file_actions=[
        (os.POSIX_SPAWN_DUP2, policy.fileno(), 3), (os.POSIX_SPAWN_DUP2, streams.fileno(), 4)])
    policy.close()
    streams.close()
    try:
        check_channel(ui, renderer)
        check_elements(directory, ui, renderer, pid)
    finally:
        ui.close()
        # UI exit must also stop the helper with a web process still open.
        for _ in range(100):
            child, status = os.waitpid(pid, os.WNOHANG)
            if child:
                assert status == 0
                break
            time.sleep(0.05)
        else:
            os.kill(pid, signal.SIGKILL)
            os.waitpid(pid, 0)
            raise AssertionError("helper did not exit")
        renderer.close()


if __name__ == "__main__":
    directory = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as scratch:
        os.chdir(scratch)
        path = Path(scratch) / "native"
        os.environ.update(HOME=scratch, XDG_RUNTIME_DIR=scratch, PULSE_SERVER="unix:" + str(path))
        pulse = subprocess.Popen(["pulseaudio", "-n", "--exit-idle-time=-1",
                                  "-L", f"module-native-protocol-unix socket={path}",
                                  "-L", f"module-cli-protocol-unix socket={path}-commands",
                                  "-L", "module-null-sink sink_name=dummy",
                                  "-L", "module-sine-source source_name=sine"])
        try:
            for _ in range(100):
                if path.exists():
                    break
                time.sleep(0.05)
            run(directory)
        finally:
            pulse.terminate()
            pulse.wait()
            os.chdir("/")
