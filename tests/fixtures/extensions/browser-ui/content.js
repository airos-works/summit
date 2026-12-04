// menus.getTargetElement in a page (or frame) the menu was opened on (#374).
browser.runtime.onMessage.addListener((message) => {
  if (message.target === undefined)
    return;
  const element = browser.menus.getTargetElement(message.target);
  return Promise.resolve({ tag: element?.tagName ?? null, id: element?.id ?? null, frame: location.pathname });
});
