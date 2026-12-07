// Open a normal and a private window, then call this from the background page.
async function privateAccessSnapshot() {
  const allowed = await new Promise(resolve => chrome.extension.isAllowedIncognitoAccess(resolve));
  const windows = await new Promise(resolve => chrome.windows.getAll({}, resolve));
  return {
    allowed,
    mode: chrome.runtime.getManifest().incognito,
    normalWindows: windows.filter(window => !window.incognito).length,
    privateWindows: windows.filter(window => window.incognito).length
  };
}
