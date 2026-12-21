#pragma once

namespace summit {

// YouTube can keep a seek pending while it receives no media for the new
// position. A fresh watch page with a start time can play that same range.
// Run in an isolated world, including on search pages (same-document links).
inline constexpr char kYouTubeSeekScript[] = R"JS((() => {
    if (location.origin !== 'https://www.youtube.com') return;
    let timer, video, target, page, offered = false;
    function clear() {
        clearTimeout(timer);
        if (offered) webkit.messageHandlers.summitSeek.postMessage('');
        offered = false;
        video = null;
    }
    function waiting() {
        return video && video.isConnected && video.seeking && video.readyState < 2
            && !document.hidden && location.href === page && Math.floor(video.currentTime) === target
            && !video.closest('.ad-showing, .ytp-live');
    }
    document.addEventListener('seeking', event => {
        const v = event.target;
        if (!(v instanceof HTMLVideoElement) || !v.matches('#movie_player video.html5-main-video')) return;
        clear();
        if (location.pathname !== '/watch' || !new URL(location.href).searchParams.get('v')
            || !Number.isFinite(v.duration) || v.currentTime < 1 || v.currentTime >= v.duration
            || !v.played.length || v.closest('.ad-showing, .ytp-live')) return;
        video = v;
        target = Math.floor(v.currentTime);
        page = location.href;
        timer = setTimeout(() => {
            if (!waiting()) return;
            offered = true;
            webkit.messageHandlers.summitSeek.postMessage(page);
        }, 5000);
    }, true);
    for (const name of ['seeked', 'playing', 'emptied', 'error'])
        document.addEventListener(name, event => { if (event.target === video) clear(); }, true);
    document.addEventListener('visibilitychange', clear);
    window.addEventListener('pagehide', clear);
    window.summitRetrySeek = () => {
        if (!offered || !waiting()) return;
        const url = new URL(page);
        url.searchParams.set('t', target + 's');
        clear();
        location.replace(url.href);
    };
})())JS";

} // namespace summit
