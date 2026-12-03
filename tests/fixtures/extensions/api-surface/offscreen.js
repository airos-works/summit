chrome.runtime.onMessage.addListener((message, sender, reply) => {
  if (message === 'summit-probe-offscreen-walk') reply({context: 'offscreen', members: summitWalk(chrome)});
});
