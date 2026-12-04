// Reads the clipboard both ways, without a click.
window.readClipboard = async () => {
    const result = {};
    try { result.text = await navigator.clipboard.readText(); } catch (error) { result.textError = String(error); }
    try { result.types = (await navigator.clipboard.read()).map(item => item.types); } catch (error) { result.readError = String(error); }
    return result;
};
