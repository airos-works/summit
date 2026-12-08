let original;
let clone;

async function receiveMockDisplay(id, expectedLabel) {
    const stream = await navigator.mediaDevices.getUserMedia({
        audio: false,
        video: { mandatory: { chromeMediaSource: "desktop", chromeMediaSourceId: id } }
    });
    const [track] = stream.getVideoTracks();
    if (!track || track.label !== expectedLabel || stream.getAudioTracks().length) {
        stream.getTracks().forEach(track => track.stop());
        throw new Error("Unexpected display");
    }
    original = track;
    clone = track.clone();
    const { width, height } = track.getSettings();
    return { label: track.label, width, height, state: track.readyState, clone: clone.readyState };
}

async function checkSpentSelection(id) {
    try {
        const stream = await navigator.mediaDevices.getUserMedia({
            audio: false,
            video: { mandatory: { chromeMediaSource: "desktop", chromeMediaSourceId: id } }
        });
        stream.getTracks().forEach(track => track.stop());
        return "unexpected grant";
    } catch (error) {
        return error.name;
    }
}
