const result = JSON.parse(decodeURIComponent(location.hash.slice(1)));
document.querySelector("pre").textContent = JSON.stringify(result, null, 2);
const passed = result.omitted === "opened" && result.false === "opened"
    && result.true?.includes("setSelfAsOpener");
document.title = passed ? "Window opener checks passed" : "Window opener checks failed";
