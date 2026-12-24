// A content script asks as its page, http://127.0.0.5: the extension's grant for 127.0.0.2 is not the page's, and the
// server does not allow the page to read the answer.
fetch("http://127.0.0.2:8095/plain").then(() => true, () => false).then(content => chrome.runtime.sendMessage({ content }));
