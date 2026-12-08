let track;
let video;
let context;
let analyser;
let source;

async function start(token, includeVideo) {
    const selection = { mandatory: { chromeMediaSource: 'tab', chromeMediaSourceId: token } };
    const options = { video: includeVideo ? selection : false, audio: selection };
    const stream = await navigator.mediaDevices.getUserMedia(options);
    track = stream.getAudioTracks()[0];
    video = stream.getVideoTracks()[0];
    context = new AudioContext();
    await context.resume();
    analyser = context.createAnalyser();
    analyser.fftSize = 8192;
    analyser.smoothingTimeConstant = 0;
    source = context.createMediaStreamSource(stream);
    const silence = context.createGain();
    silence.gain.value = 0;
    source.connect(analyser).connect(silence).connect(context.destination);

    let reuseDenied = false;
    try {
        const duplicate = await navigator.mediaDevices.getUserMedia(options);
        for (const extra of duplicate.getTracks())
            extra.stop();
    } catch {
        reuseDenied = true;
    }
    return { tracks: stream.getAudioTracks().length, videoTracks: stream.getVideoTracks().length, reuseDenied };
}

chrome.runtime.onMessage.addListener((message, sender, reply) => {
    if (message.start) {
        start(message.start, message.includeVideo).then(reply, error => reply({ error: String(error) }));
        return true;
    }
    if (message.stopVideo && video) {
        video.stop();
        reply({ audio: track.readyState, video: video.readyState });
        return;
    }
    if (message.state)
        reply(track?.readyState || 'none');
    if (message.sample && analyser) {
        const spectrum = new Float32Array(analyser.frequencyBinCount);
        analyser.getFloatFrequencyData(spectrum);
        const levels = [440, 550, 660, 770, 1320].map(hertz => {
            const bin = Math.round(hertz * analyser.fftSize / context.sampleRate);
            return Math.max(-140, ...spectrum.slice(bin - 2, bin + 3));
        });
        reply({ levels, state: track.readyState });
    }
});
