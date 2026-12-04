// A top-level listener on onDeterminingFilename must not stop the worker,
// and the worker may download without any page of the extension (#385).
chrome.downloads.onDeterminingFilename.addListener((item, suggest) => {
  chrome.storage.local.set({determined: item.filename});
});
chrome.runtime.onInstalled.addListener(async () => {
  let result;
  try {
    result = "id " + await chrome.downloads.download({url: "http://127.0.0.1:8906/file/mv3-worker.txt", conflictAction: "overwrite"});
  } catch (error) {
    result = "error " + error.message;
  }
  chrome.storage.local.set({download: result});
});
