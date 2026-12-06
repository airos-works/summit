// #450: getURL gives use_dynamic_url resources the session's dynamic address.
const root = document.documentElement.dataset;
root.warContent = "ran";
root.warStatic = chrome.runtime.getURL("static.png");
root.warDynamic = chrome.runtime.getURL("dyn.png");
const image = new Image();
image.onload = () => { root.warDynamicImage = "loaded"; };
image.onerror = () => { root.warDynamicImage = "failed"; };
image.src = chrome.runtime.getURL("dyn.png");
document.body.append(image);
const frame = document.createElement("iframe");
frame.src = chrome.runtime.getURL("frame.html");
document.body.append(frame);
