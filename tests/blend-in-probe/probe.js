// Blend in (summit#539): what a scope shows of the interfaces Safari on
// macOS lacks. Loaded by index.html (also inlined into its shared
// worker), frame.html and worker.js.
async function blendProbe() {
    const g = self, r = {};
    r.secure = g.isSecureContext;
    r.platform = navigator.platform;
    if (g.screen) {
        const {width, height, availWidth, availHeight, colorDepth, pixelDepth} = g.screen;
        r.screen = {width, height, availWidth, availHeight, colorDepth, pixelDepth};
    }
    r.ua = navigator.userAgent.includes('Haiku') ? 'Haiku' : navigator.userAgent.includes('Macintosh') ? 'Mac' : 'other';
    for (const k of ['usb', 'serial', 'hid', 'bluetooth'])
        r['navigator.' + k] = k in navigator;
    const names = ['Serial', 'SerialPort', 'USB', 'USBDevice', 'USBConnectionEvent', 'USBAlternateInterface', 'USBInTransferResult',
        'HID', 'HIDDevice', 'HIDConnectionEvent', 'HIDInputReportEvent',
        'Bluetooth', 'BluetoothDevice', 'BluetoothUUID', 'BluetoothRemoteGATTServer', 'ValueEvent',
        'Sensor', 'SensorErrorEvent', 'Accelerometer', 'Gyroscope', 'Magnetometer', 'GravitySensor',
        'LinearAccelerationSensor', 'AbsoluteOrientationSensor', 'RelativeOrientationSensor', 'AmbientLightSensor',
        'openDatabase', 'DeviceMotionEvent'];
    r.present = names.filter(k => k in g);
    r.typeofOpenDatabase = typeof g.openDatabase;
    r.ownProperties = Object.getOwnPropertyNames(g).length;
    for (const n of ['accelerometer', 'gyroscope', 'magnetometer']) {
        const timeout = new Promise(resolve => setTimeout(() => resolve({ state: 'no answer in 3 s' }), 3000));
        try { r['permissions.' + n] = (await Promise.race([navigator.permissions.query({ name: n }), timeout])).state; }
        catch (e) { r['permissions.' + n] = e.name + ': ' + e.message; }
    }
    return r;
}
