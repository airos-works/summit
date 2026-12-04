// Paste into the field without a user gesture: clipboardRead allows it (#362).
window.pasteNow = () => {
    const field = document.getElementById('paste');
    field.value = '';
    field.focus();
    const done = document.execCommand('paste');
    return { done, value: field.value };
};
window.readNow = async () => {
    const text = await navigator.clipboard.readText();
    const items = await navigator.clipboard.read();
    return { text, types: items.map(item => item.types) };
};
