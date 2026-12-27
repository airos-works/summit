package org.wpewebkit.wpe.services;

import android.Manifest;
import android.annotation.SuppressLint;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.ImageFormat;
import android.hardware.camera2.CameraAccessException;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.hardware.display.DisplayManager;
import android.media.AudioFormat;
import android.media.AudioRecord;
import android.media.Image;
import android.media.ImageReader;
import android.media.MediaRecorder;
import android.media.audiofx.AcousticEchoCanceler;
import android.media.audiofx.NoiseSuppressor;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.util.Log;
import android.util.Range;
import android.util.Size;
import android.view.Display;
import android.view.Surface;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * The camera and the microphone for web pages (#832). The app's process owns the devices, as the interface that asks
 * the person does; a web process gets a socket with pictures or sound, and closes it to stop. CaptureDevices.cpp reads
 * it. A page is asked about first: WebKit does not open a device before the site has the permission.
 */
final class RendererCapture {
    private static final String LOGTAG = "SummitCapture";
    private static final int SAMPLE_RATE = 48000;

    // Who wants each camera, the newest last. Android gives a camera to one client: the newest gets it, and the one
    // before continues when that has ended.
    private static final Map<String, List<Camera>> cameras = new HashMap<>();

    // Nothing sees the person while the app is in the background, and nothing hears them, except a page that had the
    // microphone before, when the app shows that it goes on.
    private static volatile boolean foreground = true;
    private static volatile boolean microphoneInBackground;

    static void setMicrophoneInBackground(boolean on) { microphoneInBackground = on; }

    static void setForeground(boolean on) {
        synchronized (cameras) {
            if (foreground == on)
                return;
            foreground = on;
            for (List<Camera> users : cameras.values())
                for (Camera camera : users)
                    camera.handler.post(on ? camera::openDevice : camera::closeDevice);
        }
    }

    private final Context context;

    RendererCapture(@NonNull Context context) {
        this.context = context.getApplicationContext();
    }

    /** One device a line: kind, ID, name, facing and, for a camera, its sizes with the highest frame rate. */
    @NonNull String devices() {
        StringBuilder lines = new StringBuilder();
        CameraManager manager = context.getSystemService(CameraManager.class);
        List<String> found = new ArrayList<>();
        int number = 0;
        try {
            for (String id : manager == null ? new String[0] : manager.getCameraIdList()) {
                CameraCharacteristics info = manager.getCameraCharacteristics(id);
                Integer facing = info.get(CameraCharacteristics.LENS_FACING);
                boolean front = facing != null && facing == CameraCharacteristics.LENS_FACING_FRONT;
                String sizes = sizes(info);
                if (sizes.isEmpty())
                    continue;
                String side = front ? "front" : facing != null && facing == CameraCharacteristics.LENS_FACING_BACK ? "back" : "external";
                String line = "camera\t" + id + "\tCamera " + number++ + ", facing " + side + "\t" + side + "\t" + sizes + "\n";
                // A page that asks for any camera gets the first, which is the front one, as in Chrome.
                found.add(front ? 0 : found.size(), line);
            }
        } catch (CameraAccessException | RuntimeException e) {
            Log.w(LOGTAG, "Cannot list the cameras", e);
        }
        for (String line : found)
            lines.append(line);
        if (context.getPackageManager().hasSystemFeature(PackageManager.FEATURE_MICROPHONE))
            lines.append("microphone\tdefault\tMicrophone\t\t\n");
        return lines.toString();
    }

    private static String sizes(CameraCharacteristics info) {
        StreamConfigurationMap map = info.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
        Size[] all = map == null ? null : map.getOutputSizes(ImageFormat.YUV_420_888);
        if (all == null)
            return "";
        List<Size> usable = new ArrayList<>();
        for (Size size : all)
            if (size.getWidth() <= 1920 && size.getHeight() <= 1088 && size.getHeight() >= 120)
                usable.add(size);
        // The smallest first: WebKit opens the first one that is as large as the page wants.
        Collections.sort(usable, (a, b) -> Integer.compare(a.getWidth() * a.getHeight(), b.getWidth() * b.getHeight()));
        StringBuilder text = new StringBuilder();
        for (Size size : usable) {
            long shortest = map.getOutputMinFrameDuration(ImageFormat.YUV_420_888, size);
            int rate = shortest <= 0 ? 30 : (int)Math.max(1, Math.min(60, Math.round(1e9 / shortest)));
            text.append(text.length() == 0 ? "" : ",").append(size.getWidth()).append('x').append(size.getHeight()).append('@').append(rate);
        }
        return text.toString();
    }

    /** The stream of a device of devices(), or null. The size and the rate are for a camera, and must be one it has. */
    @Nullable ParcelFileDescriptor open(@Nullable String kind, @Nullable String id, int width, int height, int rate) {
        boolean camera = "camera".equals(kind);
        if ((!camera && !"microphone".equals(kind)) || id == null
            || context.checkSelfPermission(camera ? Manifest.permission.CAMERA : Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED)
            return null;
        ParcelFileDescriptor[] sockets = null;
        try {
            sockets = ParcelFileDescriptor.createSocketPair();
            ParcelFileDescriptor ours = sockets[0];
            if (camera) {
                Camera stream = new Camera(id, width, height, rate, ours);
                new Thread(stream::serve, "Summit camera").start();
            } else
                new Thread(() -> record(ours), "Summit microphone").start();
            return sockets[1];
        } catch (IOException | RuntimeException e) {
            Log.w(LOGTAG, "Cannot open the " + kind, e);
            if (sockets != null)
                for (ParcelFileDescriptor socket : sockets)
                    close(socket);
            return null;
        }
    }

    private static void close(ParcelFileDescriptor socket) {
        try {
            socket.close();
        } catch (IOException ignored) {}
    }

    // Signed 16-bit little endian PCM, one channel, 48 kHz, with nothing around it. Android's voice communication
    // source takes the sound of the speaker out of it (echo cancellation), which calls need.
    @SuppressLint("MissingPermission")
    private void record(ParcelFileDescriptor socket) {
        AudioRecord recorder = null;
        AcousticEchoCanceler echo = null;
        NoiseSuppressor noise = null;
        try (socket; FileOutputStream out = new FileOutputStream(socket.getFileDescriptor())) {
            int least = AudioRecord.getMinBufferSize(SAMPLE_RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
            recorder = new AudioRecord(MediaRecorder.AudioSource.VOICE_COMMUNICATION, SAMPLE_RATE, AudioFormat.CHANNEL_IN_MONO,
                AudioFormat.ENCODING_PCM_16BIT, Math.max(least, SAMPLE_RATE / 5));
            if (recorder.getState() != AudioRecord.STATE_INITIALIZED)
                return;
            if (AcousticEchoCanceler.isAvailable() && (echo = AcousticEchoCanceler.create(recorder.getAudioSessionId())) != null)
                echo.setEnabled(true);
            if (NoiseSuppressor.isAvailable() && (noise = NoiseSuppressor.create(recorder.getAudioSessionId())) != null)
                noise.setEnabled(true);
            byte[] sound = new byte[SAMPLE_RATE / 100 * 2];
            byte[] silence = new byte[sound.length * 10];
            boolean heard = false; // While the person saw the app.
            for (;;) {
                heard |= foreground;
                if (!foreground && !(heard && microphoneInBackground)) {
                    if (recorder.getRecordingState() == AudioRecord.RECORDSTATE_RECORDING)
                        recorder.stop();
                    out.write(silence);
                    SystemClock.sleep(100);
                    continue;
                }
                if (recorder.getRecordingState() != AudioRecord.RECORDSTATE_RECORDING)
                    recorder.startRecording();
                int count = recorder.read(sound, 0, sound.length);
                if (count <= 0)
                    return;
                out.write(sound, 0, count); // Fails once the page has stopped.
            }
        } catch (IOException ignored) {
            // The page stopped.
        } catch (RuntimeException e) {
            Log.w(LOGTAG, "The microphone stopped", e);
        } finally {
            if (echo != null)
                echo.release();
            if (noise != null)
                noise.release();
            if (recorder != null)
                recorder.release();
        }
    }

    private final class Camera {
        private final String id;
        private final int width;
        private final int height;
        private final int rate;
        private final ParcelFileDescriptor socket;
        private final HandlerThread thread = new HandlerThread("Summit camera pictures");
        private final CameraManager manager = context.getSystemService(CameraManager.class);
        private final Display display = context.getSystemService(DisplayManager.class).getDisplay(Display.DEFAULT_DISPLAY);
        private Handler handler;
        private ImageReader reader;
        private FileChannel out;
        private CameraDevice device;
        private boolean opening;
        private boolean ended;
        private boolean front;
        private int orientation;

        // Each picture: eight big endian integers (width, height, the clockwise turn to show it upright, the row
        // strides of the brightness and of the colour, the colour's pixel stride, and the bytes of the brightness and
        // of each colour plane), then the planes as Android has them. The other end packs them.
        private final ByteBuffer header = ByteBuffer.allocateDirect(32);

        Camera(String id, int width, int height, int rate, ParcelFileDescriptor socket) {
            this.id = id;
            this.width = width;
            this.height = height;
            this.rate = rate;
            this.socket = socket;
        }

        void serve() {
            try (socket; FileInputStream in = new FileInputStream(socket.getFileDescriptor());
                 FileOutputStream stream = new FileOutputStream(socket.getFileDescriptor())) {
                CameraCharacteristics info = manager.getCameraCharacteristics(id);
                StreamConfigurationMap map = info.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
                boolean has = false;
                for (Size size : map.getOutputSizes(ImageFormat.YUV_420_888))
                    has |= size.getWidth() == width && size.getHeight() == height;
                if (!has)
                    return;
                Integer facing = info.get(CameraCharacteristics.LENS_FACING);
                front = facing != null && facing == CameraCharacteristics.LENS_FACING_FRONT;
                Integer turned = info.get(CameraCharacteristics.SENSOR_ORIENTATION);
                orientation = turned == null ? 0 : turned;
                out = stream.getChannel();
                thread.start();
                handler = new Handler(thread.getLooper());
                reader = ImageReader.newInstance(width, height, ImageFormat.YUV_420_888, 3);
                reader.setOnImageAvailableListener(this::send, handler);
                want(true);
                while (in.read() >= 0) {} // Ends when the page stops, or its process ends.
            } catch (CameraAccessException | IOException | RuntimeException e) {
                if (!(e instanceof IOException))
                    Log.w(LOGTAG, "The camera stopped", e);
            } finally {
                want(false);
                if (handler != null)
                    handler.post(this::end);
            }
        }

        private void want(boolean on) {
            Camera next;
            synchronized (cameras) {
                List<Camera> users = cameras.computeIfAbsent(id, key -> new ArrayList<>());
                Camera before = users.isEmpty() ? null : users.get(users.size() - 1);
                if (on)
                    users.add(this);
                else
                    users.remove(this);
                next = users.isEmpty() ? null : users.get(users.size() - 1);
                if (next == before)
                    return;
                if (before != null && before != this)
                    before.handler.post(before::closeDevice);
            }
            if (next != null)
                next.handler.post(next::openDevice);
        }

        private boolean first() {
            synchronized (cameras) {
                List<Camera> users = cameras.get(id);
                return users != null && !users.isEmpty() && users.get(users.size() - 1) == this;
            }
        }

        // The rest is for the thread of the pictures.

        private void closeDevice() {
            if (device != null)
                device.close();
            device = null;
        }

        private void end() {
            ended = true;
            closeDevice();
            if (reader != null)
                reader.close();
            thread.quitSafely();
        }

        // Android takes the camera away while the app is in the background, or when another app takes it. The page
        // keeps its track, and the pictures go on when the camera can be opened again.
        private void again() {
            opening = false;
            closeDevice();
            if (!ended && foreground)
                handler.postDelayed(this::openDevice, 1000);
        }

        @SuppressLint("MissingPermission")
        private void openDevice() {
            if (ended || opening || device != null || !foreground || !first())
                return;
            opening = true;
            try {
                manager.openCamera(id, new CameraDevice.StateCallback() {
                    @Override
                    public void onOpened(@NonNull CameraDevice opened) {
                        opening = false;
                        device = opened;
                        if (ended || !foreground || !first())
                            closeDevice();
                        else
                            start(opened);
                    }

                    @Override
                    public void onDisconnected(@NonNull CameraDevice gone) {
                        device = gone;
                        again();
                    }

                    @Override
                    public void onError(@NonNull CameraDevice broken, int error) {
                        Log.w(LOGTAG, "Camera " + id + " failed: " + error);
                        device = broken;
                        again();
                    }
                }, handler);
            } catch (CameraAccessException | RuntimeException e) {
                again();
            }
        }

        private Range<Integer> frameRates() throws CameraAccessException {
            Range<Integer>[] all = manager.getCameraCharacteristics(id).get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES);
            Range<Integer> best = null;
            // The nearest highest rate, and of those the range that goes lowest: it is brighter in the dark.
            for (Range<Integer> range : all == null ? new Range[0] : all) {
                int far = Math.abs(range.getUpper() - rate);
                int bestFar = best == null ? Integer.MAX_VALUE : Math.abs(best.getUpper() - rate);
                if (far < bestFar || (far == bestFar && range.getLower() < best.getLower()))
                    best = range;
            }
            return best;
        }

        @SuppressWarnings("deprecation") // The replacement needs an executor, and does the same.
        private void start(CameraDevice opened) {
            Surface surface = reader.getSurface();
            try {
                CaptureRequest.Builder request = opened.createCaptureRequest(CameraDevice.TEMPLATE_RECORD);
                request.addTarget(surface);
                request.set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_VIDEO);
                Range<Integer> rates = frameRates();
                if (rates != null)
                    request.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, rates);
                opened.createCaptureSession(Collections.singletonList(surface), new CameraCaptureSession.StateCallback() {
                    @Override
                    public void onConfigured(@NonNull CameraCaptureSession session) {
                        if (device != opened)
                            return;
                        try {
                            session.setRepeatingRequest(request.build(), null, handler);
                        } catch (CameraAccessException | RuntimeException e) {
                            again();
                        }
                    }

                    @Override
                    public void onConfigureFailed(@NonNull CameraCaptureSession session) {
                        again();
                    }
                }, handler);
            } catch (CameraAccessException | RuntimeException e) {
                again();
            }
        }

        private int turn() {
            int turned = display == null ? 0 : display.getRotation() * 90;
            return (orientation + (front ? turned : 360 - turned)) % 360;
        }

        private void send(ImageReader from) {
            try (Image image = from.acquireLatestImage()) {
                if (image == null || ended)
                    return;
                Image.Plane[] planes = image.getPlanes();
                header.clear();
                header.putInt(image.getWidth()).putInt(image.getHeight()).putInt(turn())
                    .putInt(planes[0].getRowStride()).putInt(planes[1].getRowStride()).putInt(planes[1].getPixelStride())
                    .putInt(planes[0].getBuffer().remaining()).putInt(Math.min(planes[1].getBuffer().remaining(), planes[2].getBuffer().remaining()));
                int colour = header.getInt(28);
                header.flip();
                write(header);
                write(planes[0].getBuffer());
                for (int i = 1; i < 3; ++i) {
                    ByteBuffer plane = planes[i].getBuffer();
                    plane.limit(plane.position() + colour);
                    write(plane);
                }
            } catch (IOException | RuntimeException e) {
                // The page stopped, which serve() sees too.
                closeDevice();
            }
        }

        private void write(ByteBuffer bytes) throws IOException {
            while (bytes.hasRemaining())
                out.write(bytes);
        }
    }
}
