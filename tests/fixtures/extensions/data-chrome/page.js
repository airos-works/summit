// page.html#delay=N asks the event page for an answer N ms later: the reply
// it owes keeps it loaded after this page closes (#370).
const delay = Number((location.hash.match(/^#delay=(\d+)/) || [])[1]);
if (delay) {
  chrome.runtime.sendMessage({delay}, (answer) => { document.title = "answered " + JSON.stringify(answer); });
  document.title = "asked " + Date.now();
}
