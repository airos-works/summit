const api = globalThis.browser ?? globalThis.chrome;
const token = location.hash.slice(1);
api.runtime.sendMessage({ token, opener: window.opener?.testOpenerToken ?? null });
