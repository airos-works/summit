chrome.runtime.onMessage.addListener((message, sender, reply) => {
  if (message !== 'summit-probe-walk') return;
  reply({context: 'content', members: summitWalk(chrome), helpers: ['cloneInto', 'exportFunction', 'createObjectIn']
    .filter((name) => typeof globalThis[name] === 'function'), wrappedJSObject: typeof window.wrappedJSObject});
});
