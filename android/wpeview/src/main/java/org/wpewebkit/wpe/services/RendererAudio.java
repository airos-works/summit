package org.wpewebkit.wpe.services;

import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;
import android.media.MediaCodec;
import android.media.MediaFormat;
import android.os.ParcelFileDescriptor;
import android.util.Log;

import androidx.annotation.Nullable;

import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.EOFException;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.util.concurrent.Semaphore;

/**
 * Playback for isolated web processes. Android owns the decoder and output.
 * The renderer cannot choose a device, open a file or request audio input.
 * Only the caller's bounded AAC access units or stereo PCM cross this socket.
 */
final class RendererAudio {
    private static final Semaphore total = new Semaphore(24);
    private final Semaphore available = new Semaphore(6);

    @Nullable ParcelFileDescriptor open(boolean decodeAAC) {
        if (!available.tryAcquire())
            return null;
        if (!total.tryAcquire()) {
            available.release();
            return null;
        }
        ParcelFileDescriptor[] sockets = null;
        try {
            sockets = ParcelFileDescriptor.createSocketPair();
            ParcelFileDescriptor output = sockets[0];
            new Thread(() -> serve(output, decodeAAC), "Summit playback").start();
            return sockets[1];
        } catch (IOException | RuntimeException e) {
            if (sockets != null) {
                for (ParcelFileDescriptor socket : sockets) {
                    try {
                        socket.close();
                    } catch (IOException ignored) {}
                }
            }
            total.release();
            available.release();
            return null;
        }
    }

    private void serve(ParcelFileDescriptor socket, boolean decodeAAC) {
        try (socket;
             DataInputStream in = new DataInputStream(new FileInputStream(socket.getFileDescriptor()));
             DataOutputStream out = new DataOutputStream(new FileOutputStream(socket.getFileDescriptor()))) {
            if (decodeAAC)
                decode(in, out);
            else
                play(in);
        } catch (EOFException ignored) {
            // The renderer closed the stream.
        } catch (IOException | RuntimeException e) {
            Log.w("SummitAudio", "Playback channel closed", e);
        } finally {
            total.release();
            available.release();
        }
    }

    // Match the fixed sink caps in RendererAudio.cpp.
    private static void play(DataInputStream in) throws IOException {
        int size = AudioTrack.getMinBufferSize(48000, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT);
        if (size <= 0)
            return;
        AudioTrack track = new AudioTrack.Builder()
            .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build())
            .setAudioFormat(new AudioFormat.Builder().setSampleRate(48000)
                .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).setEncoding(AudioFormat.ENCODING_PCM_16BIT).build())
            .setTransferMode(AudioTrack.MODE_STREAM).setBufferSizeInBytes(Math.max(size, 9600)).build();
        try {
            track.play();
            byte[] pcm = new byte[8192];
            for (;;) {
                int bytes = in.readInt();
                if (bytes <= 0 || bytes > pcm.length || bytes % 4 != 0)
                    return;
                in.readFully(pcm, 0, bytes);
                for (int offset = 0; offset < bytes; ) {
                    int count = track.write(pcm, offset, bytes - offset, AudioTrack.WRITE_BLOCKING);
                    if (count <= 0)
                        return;
                    offset += count;
                }
            }
        } finally {
            track.release();
        }
    }

    private static boolean validFormat(int rate, int channels) {
        return rate >= 8000 && rate <= 96000 && (channels == 1 || channels == 2);
    }

    // All integers are big endian. Start with rate, channels and the
    // length-prefixed AudioSpecificConfig, then one AAC access unit per
    // request. Each reply has length, rate, channel count and frame count followed by
    // signed 16-bit PCM. A zero request drains buffered audio.
    private static void decode(DataInputStream in, DataOutputStream out) throws IOException {
        int rate = in.readInt();
        int channels = in.readInt();
        int size = in.readInt();
        if (!validFormat(rate, channels) || size < 2 || size > 64)
            return;
        byte[] config = new byte[size];
        in.readFully(config);
        MediaFormat format = MediaFormat.createAudioFormat(MediaFormat.MIMETYPE_AUDIO_AAC, rate, channels);
        format.setByteBuffer("csd-0", ByteBuffer.wrap(config));
        format.setInteger(MediaFormat.KEY_PCM_ENCODING, AudioFormat.ENCODING_PCM_16BIT);
        MediaCodec codec = MediaCodec.createDecoderByType(MediaFormat.MIMETYPE_AUDIO_AAC);
        try {
            codec.configure(format, null, null, 0);
            codec.start();
            byte[] packet = new byte[16384];
            byte[] pcm = new byte[32768];
            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            long pts = 0;
            for (;;) {
                int bytes = in.readInt();
                if (bytes < 0 || bytes > packet.length)
                    return;
                in.readFully(packet, 0, bytes);
                int index = codec.dequeueInputBuffer(250000);
                if (index < 0)
                    return;
                ByteBuffer input = codec.getInputBuffer(index);
                if (input == null || input.remaining() < bytes)
                    return;
                input.put(packet, 0, bytes);
                codec.queueInputBuffer(index, 0, bytes, pts, bytes == 0 ? MediaCodec.BUFFER_FLAG_END_OF_STREAM : 0);
                pts += 1024000000L / rate;
                int length = 0;
                int frames = 0;
                boolean done = false;
                while (!done) {
                    int result = codec.dequeueOutputBuffer(info, bytes == 0 ? 250000 : (length == 0 ? 5000 : 0));
                    if (result == MediaCodec.INFO_TRY_AGAIN_LATER)
                        break;
                    if (result == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                        MediaFormat actual = codec.getOutputFormat();
                        rate = actual.getInteger(MediaFormat.KEY_SAMPLE_RATE);
                        channels = actual.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
                        if (length != 0 || !validFormat(rate, channels)
                            || actual.getInteger(MediaFormat.KEY_PCM_ENCODING, AudioFormat.ENCODING_PCM_16BIT)
                                != AudioFormat.ENCODING_PCM_16BIT)
                            return;
                        continue;
                    }
                    if (result < 0)
                        continue;
                    done = (info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0;
                    if (info.size > 0) {
                        ByteBuffer output = codec.getOutputBuffer(result);
                        if (output == null || info.size > pcm.length - length || info.size % (2 * channels) != 0)
                            return;
                        output.get(pcm, length, info.size);
                        length += info.size;
                        ++frames;
                    }
                    codec.releaseOutputBuffer(result, false);
                }
                out.writeInt(length);
                out.writeInt(rate);
                out.writeInt(channels);
                out.writeInt(frames);
                out.write(pcm, 0, length);
                if (bytes == 0)
                    return;
            }
        } finally {
            codec.release();
        }
    }
}
