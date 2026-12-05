// #451: never on the extension galleries.
document.documentElement.dataset.privacyAudit = "content-script";
browser.runtime.sendMessage({ hello: location.href });
// #452: what the helpers make in the page must not carry this world's objects to it.
if (document.getElementById("privacy-audit-page")) {
    const page = window.wrappedJSObject;
    const cloned = cloneInto({ kind: "clone" }, window);
    page.cloned = cloned;
    cloned.mine = { from: "extension" };
    const made = createObjectIn(window, { defineAs: "made" });
    made.mine = { from: "extension" };
    exportFunction(function (arg) { arg.mine = { from: "extension" }; return "called"; }, window, { defineAs: "exported" });
    document.documentElement.dataset.helpers = "ready";
}
