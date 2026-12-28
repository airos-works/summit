// The Windows stand-in runs in the page. The view is reparented into the
// floating window, so its viewport tracks the area available to the video.
const assert = require('node:assert/strict');
const {execFileSync} = require('node:child_process');
const vm = require('node:vm');
const source = execFileSync(process.argv[2], ['--picture'], {encoding: 'utf8'});

async function test() {
    class Document {}
    class Video extends EventTarget {
        readyState = 4;
        hasAttribute() { return false; }
    }
    const window = new EventTarget();
    const viewport = new EventTarget();
    Object.defineProperty(window, 'visualViewport', {get: () => viewport});
    window.HTMLVideoElement = Video;
    class MouseEvent extends Event {}
    vm.runInNewContext(source, {window, EventTarget, Event, MouseEvent, MessageEvent, DOMException,
        Document, setTimeout, clearTimeout});
    viewport.addEventListener('testchannel', event => event.preventDefault());

    const video = new Video();
    const request = video.requestPictureInPicture();
    function show(type) {
        // Run the capturing listener on the window before the target's.
        const event = new Event(type);
        Object.defineProperty(event, 'target', {value: video});
        window.dispatchEvent(event);
        video.dispatchEvent(new Event(type));
    }
    window.innerWidth = 420;
    window.innerHeight = 236;
    show('enterpictureinpicture');
    const picture = await request;
    assert.deepEqual([picture.width, picture.height], [420, 236]);
    let events = 0, callbacks = 0;
    picture.addEventListener('resize', () => ++events);
    picture.onresize = () => ++callbacks;
    window.innerWidth = 640;
    window.innerHeight = 360;
    window.dispatchEvent(new Event('resize'));
    assert.deepEqual([picture.width, picture.height, events, callbacks], [640, 360, 1, 1]);
    show('leavepictureinpicture');
    window.innerWidth = 1200;
    window.dispatchEvent(new Event('resize'));
    assert.deepEqual([picture.width, picture.height, events, callbacks], [0, 0, 1, 1]);
}
test().catch(error => { console.error(error); process.exitCode = 1; });
