// The extension's content script world: inspectedWindow.eval with
// useContentScriptContext sees fixtureWorld, the page's own world does not.
window.fixtureWorld = "devtools fixture content script";
