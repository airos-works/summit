// #445: downloads.open from a click in the extension's page asks the user first.
document.getElementById("open").addEventListener("click", () => {
    browser.downloads.open(1).then(() => { result.textContent = "ok"; }, (error) => { result.textContent = "error: " + error.message; });
});
