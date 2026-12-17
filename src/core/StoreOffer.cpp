#include "StoreOffer.h"
#include "StoreOfferLogo.h"
#include <nlohmann/json.hpp>
#include <algorithm>

namespace summit {
namespace {
constexpr const char* kStyle = R"css(
:host { all: initial; }
.card { position: fixed; top: 16px; left: 50%; transform: translateX(-50%); z-index: 2147483647; box-sizing: border-box;
  display: flex; align-items: center; gap: 14px; max-width: min(560px, calc(100vw - 32px));
  padding: 10px 12px 10px 10px; border-radius: 999px; background: #fff; color: #1f2328;
  box-shadow: 0 8px 28px rgba(0, 0, 0, .18), 0 0 0 1px rgba(0, 0, 0, .08);
  font: 400 14px/1.35 system-ui, -apple-system, "Noto Sans", "DejaVu Sans", sans-serif;
  text-align: left; animation: summit-offer-in .18s ease-out; }
@keyframes summit-offer-in { from { opacity: 0; transform: translate(-50%, -8px); } }
.logo { flex: none; width: 48px; height: 48px; border-radius: 50%; display: flex;
  align-items: center; justify-content: center; overflow: hidden; background: #eef4fa;
  box-shadow: inset 0 0 0 1px rgba(0, 0, 0, .06); }
.logo svg { width: 42px; height: 42px; display: block; }
.text { flex: 1 1 auto; min-width: 0; }
.name, .detail { white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
.name { font-weight: 600; font-size: 15px; }
.detail { color: #59636e; font-size: 13px; }
.action { flex: none; padding: 8px 16px; border-radius: 999px; background: #1a6bd6; color: #fff;
  font-weight: 600; text-decoration: none; white-space: nowrap; cursor: pointer; }
.action:hover { background: #1559b4; }
.action:focus-visible, .close:focus-visible, .cancel:focus-visible { outline: 2px solid #1a6bd6; outline-offset: 2px; }
.close { flex: none; width: 30px; height: 30px; border-radius: 50%; display: flex;
  align-items: center; justify-content: center; color: #3b4148; cursor: pointer; }
.close:hover { background: rgba(0, 0, 0, .07); }
.close svg { width: 16px; height: 16px; fill: none; stroke: currentColor; stroke-width: 2; stroke-linecap: round; }
.modal { box-sizing: border-box; width: min(460px, calc(100vw - 32px)); max-width: none; max-height: calc(100vh - 32px);
  margin: auto; padding: 30px 30px 24px; border: none; border-radius: 18px; overflow: auto;
  background: #fff; color: #1f2328; box-shadow: 0 24px 70px rgba(0, 0, 0, .38), 0 0 0 1px rgba(0, 0, 0, .08);
  font: 400 14px/1.45 system-ui, -apple-system, "Noto Sans", "DejaVu Sans", sans-serif;
  text-align: center; animation: summit-modal-in .2s ease-out; }
.modal::backdrop { background: rgba(12, 17, 24, .55); backdrop-filter: blur(3px); animation: summit-fade-in .2s ease-out; }
.modal.quiet, .modal.quiet::backdrop { animation: none; }
@keyframes summit-modal-in { from { opacity: 0; transform: translateY(14px) scale(.97); } }
@keyframes summit-fade-in { from { opacity: 0; } }
.modal .logo { width: 80px; height: 80px; margin: 0 auto 16px; }
.modal .logo svg { width: 70px; height: 70px; }
.modal .title { margin: 0 0 8px; font-size: 21px; font-weight: 650; line-height: 1.3; overflow-wrap: anywhere; }
.modal .message { margin: 0 0 24px; color: #59636e; font-size: 14.5px; }
.buttons { display: flex; gap: 10px; justify-content: center; flex-wrap: wrap; }
.modal .action, .cancel { box-sizing: border-box; min-width: 150px; padding: 11px 20px; border-radius: 999px;
  font: 600 15px/1.2 system-ui, -apple-system, "Noto Sans", "DejaVu Sans", sans-serif; text-align: center; }
.cancel { margin: 0; border: 1px solid rgba(0, 0, 0, .2); background: transparent; color: #1f2328; cursor: pointer; }
.cancel:hover { background: rgba(0, 0, 0, .06); }
@media (prefers-color-scheme: dark) {
  .card, .modal { background: #23272e; color: #e8eaed; box-shadow: 0 8px 28px rgba(0, 0, 0, .5), 0 0 0 1px rgba(255, 255, 255, .1); }
  .logo { background: #2f3640; }
  .detail, .modal .message { color: #a7b0ba; }
  .action { background: #3b82f6; }
  .action:hover { background: #2f6fd8; }
  .close, .cancel { color: #c9d1d9; }
  .cancel { border-color: rgba(255, 255, 255, .25); }
  .close:hover, .cancel:hover { background: rgba(255, 255, 255, .1); }
}
@media (max-width: 520px) { .card { left: 12px; right: 12px; top: 12px; transform: none; } }
)css";

// %OFFER% is the offer's text and links as JSON, or null.
constexpr const char* kScript = R"js((() => {
const offer = %OFFER%;
const item = offer ? offer.item || location.href : '';
// What the page shows, without the links' secret (the page can read the
// host's attributes): the same offer again on the same page changes nothing.
const shown = offer ? JSON.stringify([offer.name, offer.detail, offer.label, offer.store, offer.modal]) : '';
let declined = false, replacing = false;
for (const old of document.querySelectorAll('[data-summit-extension-offer]')) {
  if (offer && old.dataset.summitOfferShown === shown && old.dataset.summitOfferPage === location.href) return 'kept';
  if (offer && old.dataset.summitOfferItem === item && old.hasAttribute('data-summit-offer-declined')) declined = true;
  if (old.hasAttribute('data-summit-offer-open')) replacing = true;
  old.remove();
}
if (!offer || !document.documentElement) return 'removed';
const build = (node) => {
  const element = document.createElementNS('http://www.w3.org/2000/svg', node[0]);
  for (const [name, value] of Object.entries(node[1])) element.setAttribute(name, value);
  for (const child of node[2] || []) element.appendChild(build(child));
  return element;
};
const make = (tag, className, text) => {
  const element = document.createElement(tag);
  element.className = className;
  if (text) element.textContent = text;
  return element;
};
const host = document.createElement('div');
host.setAttribute('data-summit-extension-offer', '');
host.dataset.summitOfferItem = item;
host.dataset.summitOfferShown = shown;
host.dataset.summitOfferPage = location.href;
host.style.setProperty('all', 'initial', 'important');
const root = host.attachShadow({ mode: 'closed' });
const sheet = new CSSStyleSheet();
sheet.replaceSync(%STYLE%);
root.adoptedStyleSheets = [sheet];
const logo = () => {
  const element = make('div', 'logo');
  const icon = build(%LOGO%);
  icon.setAttribute('aria-hidden', 'true');
  element.appendChild(icon);
  return element;
};
// Touch screens (Summit for Android): store pages may take a touch before it
// becomes a click, so the links also answer the end of a touch, once.
const link = (className, text, href) => {
  const element = make('a', className, text);
  element.href = href;
  element.addEventListener('pointerup', event => {
    if (event.pointerType !== 'touch' || element.dataset.followed) return;
    element.dataset.followed = '1';
    event.preventDefault();
    location.href = element.href;
  });
  element.addEventListener('click', event => { if (element.dataset.followed) event.preventDefault(); });
  return element;
};
// The small card at the top: the extension, Install or Manage, and Close.
const showCard = () => {
  const card = make('div', 'card');
  card.setAttribute('role', 'region');
  card.setAttribute('aria-label', 'Summit');
  const text = make('div', 'text');
  text.append(make('div', 'name', offer.name), make('div', 'detail', offer.detail));
  const close = link('close', '', offer.dismiss);
  close.title = 'Close';
  close.setAttribute('aria-label', 'Close');
  close.appendChild(build(['svg', { viewBox: '0 0 16 16', 'aria-hidden': 'true' }, [['path', { d: 'M4 4l8 8M12 4l-8 8' }]]]));
  card.append(logo(), text, link('action', offer.label, offer.action), close);
  root.appendChild(card);
};
if (!offer.modal || declined) {
  if (declined) host.setAttribute('data-summit-offer-declined', '');
  showCard();
  document.documentElement.appendChild(host);
  return 'card';
}
// The dialog: in the page's top layer, over everything the page shows, until
// Install Extension or Cancel (Escape, or a click beside it, cancels too).
// Cancelled, it becomes the card, so the page can be read and the extension
// still installed from it.
const dialog = make('dialog', replacing ? 'modal quiet' : 'modal');
dialog.setAttribute('aria-labelledby', 'summit-offer-title');
dialog.setAttribute('aria-describedby', 'summit-offer-message');
const title = make('h2', 'title', offer.name ? 'Add \u201c' + offer.name + '\u201d to Summit?' : 'Add this extension to Summit?');
title.id = 'summit-offer-title';
const message = make('p', 'message', 'Summit installs extensions from ' + (offer.store || 'this store')
  + '. Install it now, or cancel to keep reading about it.');
message.id = 'summit-offer-message';
const cancel = make('button', 'cancel', 'Cancel');
cancel.type = 'button';
const install = link('action', offer.label, offer.action);
const buttons = make('div', 'buttons');
buttons.append(cancel, install);
dialog.append(logo(), title, message, buttons);
let done = false;
const decline = () => {
  if (done) return;
  done = true;
  host.setAttribute('data-summit-offer-declined', '');
  host.removeAttribute('data-summit-offer-open');
  if (dialog.open) dialog.close();
  dialog.remove();
  showCard();
};
cancel.addEventListener('click', decline);
dialog.addEventListener('cancel', event => { event.preventDefault(); decline(); });
dialog.addEventListener('click', event => {
  if (event.target !== dialog) return;
  const box = dialog.getBoundingClientRect();
  if (event.clientX < box.left || event.clientX > box.right || event.clientY < box.top || event.clientY > box.bottom) decline();
});
// After the link has been followed: a link taken out of the document is not.
install.addEventListener('click', () => setTimeout(decline, 0));
root.appendChild(dialog);
host.setAttribute('data-summit-offer-open', '');
document.documentElement.appendChild(host);
try {
  dialog.showModal();
} catch (error) {
  decline();
  return 'card';
}
install.focus({ preventScroll: true });
return 'dialog';
})())js";

void Replace(std::string& text, std::string_view placeholder, const std::string& value)
{
    const auto at = text.find(placeholder);
    if (at != std::string::npos) text.replace(at, placeholder.size(), value);
}
}

std::string StoreOfferLink(const std::string& action, const std::string& token)
{
    return std::string(kStoreOfferScheme) + ":" + action + "?token=" + token;
}

std::optional<StoreOfferChoice> ParseStoreOfferLink(std::string_view url)
{
    const std::string_view scheme = kStoreOfferScheme;
    if (url.size() <= scheme.size() + 1 || url.substr(0, scheme.size()) != scheme || url[scheme.size()] != ':')
        return std::nullopt;
    url.remove_prefix(scheme.size() + 1);
    const auto query = url.find("?token=");
    if (query == std::string_view::npos) return std::nullopt;
    StoreOfferChoice choice { std::string(url.substr(0, query)), std::string(url.substr(query + 7)) };
    if ((choice.action != "install" && choice.action != "manage" && choice.action != "dismiss") || choice.token.empty()
        || !std::all_of(choice.token.begin(), choice.token.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
        return std::nullopt;
    return choice;
}

std::string StoreOfferScript(const StoreOffer* offer)
{
    std::string script = kScript;
    nlohmann::json data = nullptr;
    if (offer) {
        data = {
            {"name", offer->name.empty() ? "This extension" : offer->name},
            {"detail", !offer->installed ? "Available for Summit"
                : offer->disabled ? "Installed in Summit, turned off" : "Installed in Summit"},
            {"label", offer->installed ? "Manage Extension" : "Install Extension"},
            {"action", StoreOfferLink(offer->installed ? "manage" : "install", offer->token)},
            {"dismiss", StoreOfferLink("dismiss", offer->token)},
            {"item", offer->item},
            {"store", offer->store},
            // Installing asks first; an installed extension gets only the card.
            {"modal", !offer->installed},
        };
    }
    // Last placeholder first: the name (from the page) is put in last, so
    // nothing in it can be taken for a placeholder. Invalid UTF-8 in a page
    // title must not break the script.
    Replace(script, "%LOGO%", kStoreOfferLogo);
    Replace(script, "%STYLE%", nlohmann::json(kStyle).dump());
    Replace(script, "%OFFER%", data.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
    return script;
}

std::string StoreItemNameFromTitle(std::string_view title)
{
    for (std::string_view suffix : { " - Chrome Web Store", " – Get this Extension for", " – Add-ons for Firefox" }) {
        if (const auto at = title.find(suffix); at != std::string_view::npos) {
            title = title.substr(0, at);
            break;
        }
    }
    while (!title.empty() && (title.back() == ' ' || title.back() == '\t')) title.remove_suffix(1);
    while (!title.empty() && (title.front() == ' ' || title.front() == '\t')) title.remove_prefix(1);
    return std::string(title);
}

bool StoreTitleShowsExtension(std::string_view title)
{
    return title.find(" \xe2\x80\x93 Get this Extension for") != std::string_view::npos;
}
}
