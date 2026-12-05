// #448: the manifest's remote host and 'unsafe-eval' must not apply. Run at
// load (a debugger's evaluation may lift the policy while it runs).
let evalResult;
try { evalResult = String(eval("1 + 1")); } catch (error) { evalResult = "blocked: " + error.name; }
window.result = { eval: evalResult };
window.report = () => window.result;
