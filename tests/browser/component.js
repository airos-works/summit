// The element is already in the document when the store loads this module.
customElements.define('order-total', class extends HTMLElement {
    static observedAttributes = ['quantity'];

    attributeChangedCallback(name, oldValue, value) {
        this.textContent = String(Number(value) * 5);
    }
});
