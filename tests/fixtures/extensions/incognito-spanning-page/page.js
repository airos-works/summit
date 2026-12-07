// Visit page.html?regular, then page.html?private in an approved private tab.
// Reload the private page to check its storage within the same private session.
(async () => {
  const role = location.search.slice(1);
  const previous = localStorage.getItem("visit");
  localStorage.setItem("visit", role);
  if (role === "regular")
    await browser.storage.local.set({ sample: "extension storage" });
  const { sample } = await browser.storage.local.get("sample");
  const result = {
    role,
    private: browser.extension.inIncognitoContext,
    previous,
    shared: sample,
    serviceWorker: "serviceWorker" in navigator
  };
  document.title = JSON.stringify(result);
  document.getElementById("result").textContent = JSON.stringify(result, null, 2);
})().catch(error => { document.title = String(error); });
