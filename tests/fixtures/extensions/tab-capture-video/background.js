// The driver opens a solid-colour loopback page and invokes the browser action.
const events = [];
let video;
let result;
chrome.tabCapture.onStatusChanged.addListener(({ tabId, status }) => events.push({ tabId, status }));

chrome.browserAction.onClicked.addListener(async tab => {
    try {
        const page = new URL(tab.url);
        if (page.hostname !== '127.0.0.1' || page.pathname !== '/red')
            throw new Error('Select the red loopback fixture tab');

        const token = await chrome.tabCapture.getMediaStreamId({ targetTabId: tab.id });
        const options = { audio: false, video: { mandatory: { chromeMediaSource: 'tab', chromeMediaSourceId: token } } };
        const stream = await navigator.mediaDevices.getUserMedia(options);
        video = document.createElement('video');
        video.muted = true;
        video.srcObject = stream;
        await video.play();
        let spent = false;
        try {
            const second = await navigator.mediaDevices.getUserMedia(options);
            second.getTracks().forEach(track => track.stop());
        } catch {
            spent = true;
        }
        result = { tabId: tab.id, video: stream.getVideoTracks().length, audio: stream.getAudioTracks().length, spent };
    } catch (error) {
        result = { error: String(error) };
    }
});

function readFixtureFrame() {
    if (!video || video.readyState < HTMLMediaElement.HAVE_CURRENT_DATA)
        return null;
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = 1;
    const context = canvas.getContext('2d', { willReadFrequently: true });
    context.drawImage(video, 0, 0, 1, 1);
    return { rgb: Array.from(context.getImageData(0, 0, 1, 1).data.slice(0, 3)), state: video.srcObject.getVideoTracks()[0].readyState };
}
