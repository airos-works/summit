// Invoked by the integration test with its own loopback WebDriver tab.
let selection;
let picker;

async function chooseFixtureDisplay(url, source) {
    const tabs = await new Promise(resolve => chrome.tabs.query({}, resolve));
    const target = tabs.find(tab => tab.url === url);
    if (!target || new URL(url).hostname !== "127.0.0.1")
        throw new Error("Fixture tab is unavailable");
    selection = null;
    picker = chrome.desktopCapture.chooseDesktopMedia([source], target, (id, options) => {
        selection = { id, audio: options?.canRequestAudioTrack, error: chrome.runtime.lastError?.message };
    });
    return typeof picker === "number";
}
