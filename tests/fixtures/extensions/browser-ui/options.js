// Type in the input and reopen the options. The same document should answer.
const instance = crypto.randomUUID();
browser.runtime.onMessage.addListener(message => {
  if (message === "optionsState")
    return Promise.resolve({ instance, draft: document.getElementById("draft").value });
});
