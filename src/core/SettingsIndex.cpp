#include "SettingsIndex.h"
#include "Commands.h"
#include "Shortcuts.h"
#include <algorithm>

namespace summit::settings {
namespace {
constexpr uint32_t A = kAirOS, G = kGNOME, K = kKDE, W = kWindows, L = G | K, D = A | L, All4 = D | W;

// air/OS writes names in sentence case (Wording.h).
#if defined(__HAIKU__)
constexpr std::string_view kEnergySaver = "Energy saver", kMemorySaver = "Memory saver";
#else
constexpr std::string_view kEnergySaver = "Energy Saver", kMemorySaver = "Memory Saver";
#endif

// Summit's own connections are one list on Linux, folded up at first.
constexpr std::string_view kOwnGNOME = "What Summit connects to", kOwnKDE = "Show What Summit Connects To";

// By section, in the order of air/OS's Preferences. Ids are air/OS's view
// names where it has the setting.
const std::vector<Setting> kSettings {
    // General.
    {"make-default-browser", "Default browser", "general", "make default, open links from other apps", All4,
        "Make Summit the default browser", "", "", "Choose default browser"},
    {"home-url", "Home page", "general", "homepage, start page, home button", All4, "", "Home page (empty for a blank page)"},
    {"search-engine", "Search engine", "general", "default search, google, duckduckgo, bing, kagi", All4, "", "", "", "", "browsing"},
    {"private-search-engine", "Search engine in private windows", "general", "private search, incognito search", All4, "Private windows", "", "Private windows", "Private windows", "browsing"},
    {"open-tab-first", "Return goes to an open tab first", "general", "switch to tab, address field, enter key, already open", All4, "", "", "", "Enter goes to an open tab first", "browsing"},
    {"search-suggestions", "Show suggestions from the search engine", "general", "search suggestions, autocomplete, address field, typed text", A | L | W, "", "", "", "", "browsing"},
    {"own-search-engines", "Your own search engines and site searches", "general",
        "custom search engine, add search engine, keyword search, site search, opensearch, tab to search", All4, "", "Your Search Engines", "Your Search Engines", "Search engines and site searches", "browsing"},
    {"bangs", "Go straight to sites with !bangs", "general", "bang, search shortcuts, site search, duckduckgo bangs", All4,
        "Go straight to sites with !bangs, such as !w or !gh", "", "", "", "browsing"},
    {"bangs-ai", "Include AI answer services in !bangs", "general", "ai, chatgpt, claude, perplexity", All4, "Include AI answer services, such as !chatgpt", "Include AI answer services, such as !chatgpt", "Include AI answer services, such as !chatgpt", "Include AI answer services, such as !chatgpt", "browsing"},
    {"restore-session", "Reopen windows and tabs from last time", "general", "restore, session, startup, start, continue where you left off, load tabs when selected, start fresh, starting and closing", All4,
        "When Summit starts", "When Summit starts", "When Summit starts", "When Summit starts"},
    {"start-pages", "Pages to open at every start", "general", "startup, start page, open at start, addresses, starting and closing", All4,
        "Pages to open at every start, one address a line", "Pages to open at every start (between spaces)"},
    {"open-at-login", "Open Summit at login", "general", "autostart, start automatically, startup, boot, log in, sign in, starting and closing", All4, "Open Summit when I log in"},
    {"ask-close-window", "Ask before closing a window with several tabs", "general", "confirm, warn, question, close window, close all tabs, don't ask again, starting and closing", All4, "",
        "Closing a window with several tabs", "Closing a window with several tabs", "Closing a window with several tabs"},
    {"ask-close-group", "Ask before closing a tab group", "general", "confirm, warn, question, don't ask again", All4, "", "Closing a tab group", "Closing a tab group", "Closing a tab group"},
    {"ask-quit-downloads", "Ask before quitting while files download", "general", "confirm, warn, quit, question, downloads, don't ask again", All4, "",
        "Quitting while files download", "Quitting while files download", "Quitting while files download"},
    {"download-folder", "Folder for downloads", "general", "download location, downloads folder, save files to, save to, directory", L | W},
    {"ask-download-place", "Ask where to save each file", "general", "download location, always ask, save as, choose folder, downloads", L | W},
    {"ask-after-crash", "Ask to send a report after a crash", "general", "crash report, crashed, quit unexpectedly, bug report, developers, problem", L | W},
    {"background-run", "Keep running after the last window closes", "general", "background, notifications, quit", L},
    {"background-notifications", "Keep running after the last window closes", "general", "background, notifications, quit, deskbar", A,
        "Keep running after the last window closes, for notifications from sites"},
    {"recent-tabs", "Cycle through recently used tabs with Ctrl+Tab", "general", "tab switching, recent order, mru", All4, "", "", "", "", "tabs"},
    {"tab-switcher", "Show cards of the tabs while Ctrl+Tab is held", "general", "tab switcher, thumbnails, previews, ctrl tab", All4, "", "", "", "", "tabs"},
    {"selection-search", "Show a Search button at selected text", "general", "highlight, selection, quick search, popup button", All4, "", "", "", "", "browsing"},
    {"auto-picture", "Move playing videos to Picture in Picture when leaving their tab", "general", "automatic picture in picture, pip, floating video, video call", All4,
        "Move playing videos to picture in picture when leaving their tab", "", "", "", "browsing"},
    {"video-codecs", "Video codecs", "general", "h264, h.264, hevc, h265, openh264, ffmpeg, install codecs, black video, video does not play", L, "", "", "", "", "browsing"},
    {"video-help", "Show help on videos that cannot be played", "general", "codecs, h264, hevc, video message, black video", L, "", "", "", "", "browsing"},
    {"dark-pages", "Dark pages", "general", "dark mode, dark reader, night mode, darken websites, force dark", All4,
        "Show light pages dark in the dark appearance", "", "", "", "appearance"},
    {"scroll-toolbar", "Hide the toolbar while scrolling down", "general", "auto-hide toolbar, auto hide, hide address bar, more room, compact", All4, "", "", "", "", "appearance"},
    {"tab-cards", "Show a card with the page when pointing at a tab", "general", "hover card, thumbnail, preview, memory use", All4, "", "", "", "", "tabs"},
    {"tabs-shared", "Show the same tabs in every window", "general", "shared tabs, multiple windows, mirror", All4, "", "", "", "", "tabs"},
    {"new-tab-place", "Where new tabs open", "general", "new tab position, tab order, top of the list, next to the current tab, at the end", A | L | W, "", "", "", "", "tabs"},
    {"new-tabs-in-group", "Open new tabs in the group of the current tab", "general", "tab groups, new tab position", A | L | W, "", "", "", "", "tabs"},
    {"sidebar-side", "Side of the sidebar", "general", "vertical tabs on the right, sidebar right, sidebar left", A | L | W, "", "", "", "Side of the vertical tabs", "appearance"},
    {"tabs-opener", "Return to the opener when closing a tab", "general", "close tab, parent tab", All4, "Closing a tab goes back to the tab that opened it", "", "", "", "tabs"},
    {"switch-open-field", "Switch to the tab that has a link's page open", "general", "duplicate tabs, already open, reuse tab, focus open tab, same page", All4,
        "A link to a page that is open", "Go to the tab that already shows a link", "Go to the tab that already shows a link", "Go to the tab that already shows a link", "tabs"},
    {"tabs-unread", "Show unread counts on pinned tabs", "general", "badge, notifications, unread", All4, "Show unread counts from pinned tabs' titles", "", "", "", "tabs"},
    {"close-unused-field", "Close tabs not used for", "general", "archive tabs, old tabs, auto close, tab clean up", All4, "", "", "", "", "tabs"},
    {"pinned-close-field", "When closing a pinned tab", "general", "pinned tabs, pin", All4, "Closing a pinned tab", "", "", "", "tabs"},
    {"preview-click-field", "Preview links with", "general", "link preview, peek, glance", All4, "Preview a link with", "", "", "", "tabs"},
    {"pop-ups-tabs", "Open pop-up windows as tabs", "general", "popups, window.open, new window, sized window", All4, "", "", "", "", "tabs"},
    {"small-windows-above", "Keep small windows above other windows", "general", "always on top, stay on top, float, mini window, pin window", All4, "", "", "", "", "tabs"},
    {"small-window-hours", "Close small windows not used for", "general", "mini window, little window, auto close", A | L | W, "", "", "", "", "tabs"},
    {"reader-look", "Reader appearance", "general", "reader mode, article, sepia, colors, font, text size, width, lines, theme", A | L | W, "", "", "", "", "appearance"},
    {"reader-font", "Reader font", "general", "reader mode, article, typeface, serif", W, "", "", "", "", "appearance"},
    {"reader-size", "Reader text size", "general", "reader mode, article, font size, bigger text", W, "", "", "", "", "appearance"},
    {"reader-width", "Reader text width", "general", "reader mode, article, column, line length", W, "", "", "", "", "appearance"},
    {"never-suggest", "Sites never suggested", "privacy", "address field, suggestions, hide site, autocomplete", A | L | W},
    {"page-watches", "Pages you hear about when they change", "general", "watched pages, watch page, notify, price, monitor, changes", A | L | W, "", "", "", "", "browsing"},
    {"space-locks", "Lock spaces", "privacy", "locked space, locked spaces, password, hide space, screen lock, lock when the screen saver starts, minutes without input", A | L | W},
    {"space-locks-screen", "Lock those spaces with the screen", "privacy", "locked space, screen lock, lock screen", L | W, "", "", "Also with the screen"},
    {"links-outside", "Open links from other applications in", "general", "external links, new window, private window, small window, mini window", L | W, "", "", "", "", "tabs"},
    {"mouse-gestures", "Mouse gestures", "shortcuts", "gestures, right button, draw, strokes, rocker, mouse buttons, back button, side buttons", All4,
        "Draw gestures with the right button held", "", "", "", "browsing"},
    {"wheel-zoom", "Zoom with Ctrl and the wheel", "general", "ctrl scroll, mouse wheel, page zoom", L | W, "", "", "", "", "browsing"},
    {"mouse-buttons", "What gestures and mouse buttons do", "general", "extra mouse buttons, side buttons, back button", L | W, "", "Gestures and buttons", "Gestures and buttons…", "", "browsing"},
    {"check-for-updates", "Check for updates", "general", "update, upgrade, new version, automatic updates", All4,
        "Check for a new build of Summit once a day", "", "", "Automatically install updates"},
    {"vertical-tabs", "Show vertical tabs in a sidebar", "general", "sidebar, side tabs, tab list, appearance", All4, "", "", "", "Show vertical tabs", "appearance"},
    {"address-in-sidebar", "Show the address field in the sidebar", "general", "address bar, url field, location bar, hide toolbar, vertical tabs, appearance", All4, "", "", "", "", "appearance"},
    {"tab-icons-only", "Show only icons in the vertical tabs", "general", "collapse sidebar, narrow sidebar, tab icons, appearance", W},
    {"show-bookmarks-bar", "Show the bookmarks bar under the toolbar", "general", "favorites bar, bookmark toolbar, appearance", All4, "", "", "", "", "appearance"},
    {"website-colors", "Use website colors for the toolbar and the selected tab", "general", "website colours, theme, tint, appearance", All4,
        "", "", "", "", "appearance"},
    {"style-haiku", "Look of buttons and tabs", "general", "theme, style, appearance, haiku, safari", A, "Haiku: buttons and tabs like other Haiku applications"},
    {"style-safari", "Safari-like toolbar and tabs", "general", "theme, style, appearance, flat toolbar", A, "Safari-like: a flat toolbar with the tabs underneath"},
    {"show-vpn-button", "Show the VPN button in the toolbar", "general", "proton vpn, vpn", D,
        "Show the VPN button in the toolbar (Proton VPN)", "", "", "", "network"},
    {"vpn-network-lock", "Stop loading pages when Proton VPN disconnects", "general", "kill switch, network lock, vpn", D, "", "", "", "", "network"},

    {"profiles", "Profiles", "profiles", "add profile, other person, work, switch user", D},
    {"manage-extensions", "Manage extensions", "general", "add-ons, addons, plugins, developer mode, unpacked extension, sideload", W},

    // Sync: core/SyncPanel's rows (Row::id after "sync:").
    {"sync:provider", "Cloud storage for sync", "sync", "google drive, proton drive, webdav, nextcloud, backup, sync account", All4,
        "Cloud storage", "Cloud storage", "Cloud storage", "Cloud storage"},
    {"sync:interval", "Automatic sync", "sync", "how often, sync interval", All4},
    {"sync:data-1", "Sync preferences and site settings", "sync", "what to sync", All4, "Preferences and site settings", "Preferences and site settings", "Preferences and site settings", "Preferences and site settings"},
    {"sync:data-2", "Sync bookmarks", "sync", "what to sync", All4, "Bookmarks", "Bookmarks", "Bookmarks", "Bookmarks"},
    {"sync:data-64", "Sync the reading list", "sync", "what to sync", All4, "Reading List", "Reading List", "Reading List", "Reading List"},
    {"sync:data-4", "Sync browsing history", "sync", "what to sync", All4, "Browsing history", "Browsing history", "Browsing history", "Browsing history"},
    {"sync:data-256", "Sync open tabs", "sync", "what to sync, tabs from other devices, send to device, send tab", All4, "Open tabs", "Open tabs", "Open tabs", "Open tabs"},
    {"sync:device", "This device’s name", "sync", "rename device, computer name, send to device", All4},
    {"sync:data-8", "Sync addresses and form history", "sync", "what to sync, autofill", All4, "Addresses and form history", "Addresses and form history", "Addresses and form history", "Addresses and form history"},
    {"sync:data-16", "Sync saved passwords", "sync", "what to sync, logins, sign-ins", All4, "Saved website passwords", "Saved website passwords", "Saved website passwords", "Saved website passwords"},
    {"sync:data-32", "Sync passkeys", "sync", "what to sync, webauthn", All4, "Eligible Summit passkeys", "Eligible Summit passkeys", "Eligible Summit passkeys", "Eligible Summit passkeys"},

    // Browsing.
    {"autoplay", "Media that play by themselves", "sites", "autoplay, video, sound, audio", L | W},
    {"block-notification-requests", "Block requests to send notifications", "sites", "notification prompts, stop asking, push", L | W},
    {"muted-sites", "Muted sites", "sites", "mute site, sound, silence, audio", L | W, "", "Muted Sites"},
    {"spell-checking", "Check spelling while typing", "browsing", "spell check, spelling, dictionary, typos", All4},
    {"spelling-language", "Spelling language", "browsing", "dictionary, spell check language, language of the spelling check", All4, "Language"},
    {"caret-browsing", "Move through pages with a text cursor", "browsing", "caret browsing, f7, keyboard, accessibility", All4,
        "Move through pages with a text cursor (caret browsing, F7)", "", "", "", "appearance"},
    {"reduce-motion", "Ask sites to reduce motion and animation", "browsing", "animations, prefers-reduced-motion, accessibility", All4, "", "", "", "", "appearance"},
    {"increase-contrast", "Ask sites for more contrast", "browsing", "high contrast, accessibility", All4, "", "", "", "", "appearance"},
    {"override-colors", "Override the colors pages choose", "browsing", "colours, dark mode, dark pages, night, colors, light text on black, accessibility", D,
        "Override the colors pages choose (light text on black)", "", "", "", "appearance"},
    {"zoom-text-only", "Zoom text only", "browsing", "text zoom, larger text, accessibility", L | W, "", "", "", "", "appearance"},
    {"minimum-font-size", "Smallest text size", "browsing", "minimum font size, small text, fonts, accessibility", All4, "", "", "", "", "appearance"},
    {"unload-tabs", "Unload tabs left in the background when memory runs low", "browsing", "memory, ram, discard, sleep tabs", A,
        "Unload tabs left in the background for 5 minutes when memory runs low"},
    {"freeze-tabs", "Freeze tabs left in the background for 5 minutes", "browsing", "sleep tabs, pause tabs, memory, cpu", All4},
    {"energy-saver", kEnergySaver, "browsing", "battery, power, laptop, low power", All4, "Energy saver", "Energy Saver", "Energy Saver", "Energy Saver"},
    {"unload-unused", "While saving, unload tabs not used for", "browsing", "energy saver, unload tabs, sleep tabs, discard", All4},
    {"memory-saver", kMemorySaver, "browsing", "ram, memory use, unload tabs, sleep tabs, discard, heavy tabs", All4, "Memory saver", "Memory Saver", "Memory Saver", "Memory Saver"},
    {"keep-awake", "Keep these sites awake", "browsing", "never unload, never sleep, energy saver exceptions", All4, "", "Keep these sites awake (between commas)"},
    {"busy-tabs", "Warn about background tabs that use a lot of power", "browsing", "busy tabs, cpu, battery", All4,
        "Tell me when a background tab keeps using a lot of power"},
    {"shift-context-menu", "Shift+right-click shows Summit's menu", "browsing", "context menu, right click blocked", D,
        "Shift+right-click shows Summit's menu, even where a page replaces it", "", "", "", "autofill"},
    {"downloads-folder", "Folder for downloads", "browsing", "download location, downloads folder, save files to, save to, directory", A},
    {"ask-each-download", "Ask where to save each file", "browsing", "download location, always ask, save as, choose folder, downloads", A},
    {"download-origin", "Record where downloaded files came from", "browsing", "downloads, quarantine, file origin", A,
        "Record where downloaded files came from (Tracker shows it; Summit asks before opening risky ones)"},
    {"save-passwords", "Offer to save passwords", "browsing", "password manager, sign-ins, logins, accounts", All4,
        "Offer to save passwords when you sign in", "", "", "", "autofill"},
    {"suggest-passwords", "Suggest strong passwords", "browsing", "password generator, generate password, new password, sign up, register", L | W, "", "", "Suggest strong passwords for new accounts", "", "autofill"},
    {"saved-passwords", "Saved passwords", "browsing", "password list, sign-ins, logins, accounts, show password, passkeys", All4,
        "Show password", "Saved Passwords", "Show Password", "Saved sign-ins", "autofill"},
    {"import-passwords", "Import passwords", "browsing", "csv, move passwords", All4, "Import", "Import", "Import", "", "autofill"},
    {"export-passwords", "Export passwords", "browsing", "csv, back up passwords", All4, "Export", "Export", "Export", "", "autofill"},
    {"password-never", "Sites never asked about", "browsing", "never save passwords, never for this site", W, "", "", "", "", "autofill"},
    {"primary-password", "Primary password", "browsing", "master password, lock passwords", A, "Primary password"},
    {"check-passwords", "Check passwords", "browsing", "weak passwords, reused passwords, breach, leaked, pwned", All4, "Check passwords", "Check Passwords", "Check Passwords", "", "autofill"},
    {"web-apps", "Web apps", "browsing", "installed apps, pwa, remove app, uninstall", All4, "Web apps", "Web Apps", "Web Apps"},

    // AutoFill.
    {"autofill-enabled", "Fill in addresses", "autofill", "autofill, auto fill, forms, address, e-mail, telephone, cards", All4,
        "Fill in forms with saved addresses and cards, and offer to save new ones"},
    {"add-address", "Saved addresses", "autofill", "contact information, autofill, forms", All4, "Contact information and addresses", "Saved Addresses", "Remove Address"},
    {"add-card", "Saved cards", "autofill", "credit cards, payment cards, debit card, add card, wallet", All4, "Payment cards", "Saved Cards", "Add Card"},
    {"form-history-enabled", "Remember what you type into forms", "autofill", "form history, form suggestions", All4, "Remember what I type in forms"},
    {"clear-form-history", "Clear form history", "autofill", "delete form history, forget forms", All4, "Clear form history", "Form history", "Clear Form History"},

    // Languages.
    {"translation-target", "Translate pages to", "languages", "translation, translate, language", All4, "Translate pages and text into"},
    {"translation-offer", "Offer to translate pages", "languages", "translation, translate, foreign language", All4,
        "Offer to translate pages in other languages"},
    {"translation-blend", "Translate automatically when Blend in is on", "languages", "translation, automatic translation", D,
        "Translate automatically with downloaded languages when Blend in is on"},
    {"add-rule", "Translation rules", "languages", "always translate, never translate, site rules", All4, "Add rule", "", "Translation Rules", "Always translated"},
    {"download-pack", "Language packs", "languages", "download languages, offline translation, translate without a connection", D, "", "", "Language Packs"},

    {"since-last-visit", "Offer Track Changes in the page menu", "since-last-visit", "since last visit, tracked pages, changed pages, diff, watch page", All4,
        "Offer Track changes in the page menu"},
    {"since-last-visit-style", "Show changes on tracked pages", "since-last-visit", "track changes, highlight, marks", All4, "Show changes", "Show changes", "Show changes", "Show changes"},
    {"since-last-visit-keep", "Stop tracking pages not visited for", "since-last-visit", "track changes, forget tracked pages", All4},
    {"since-last-visit-stop-all", "Stop tracking every page", "since-last-visit", "track changes, tracked pages, remove", All4,
        "Stop tracking all", "Stop Tracking All", "Stop Tracking All", "Stop tracking all pages"},

    {"shortcuts-search", "Keyboard shortcuts", "shortcuts", "keys, hotkeys, key bindings, record keys", All4, "", "Keyboard Shortcuts", "Reset All"},
    {"shortcuts-policy", "When a page uses the keys", "shortcuts", "shortcut conflict, press again, page keys, web app shortcuts", All4, "", "When a Page Uses the Same Keys", "When a page uses the same keys", "When a page uses the same keys"},
    {"shortcuts-extensions", "Extension shortcuts", "shortcuts", "add-on keys, extension keys, commands of extensions", All4, "Extension shortcuts", "Extension Shortcuts", "Extension Shortcuts"},
    {"shortcuts-arc", "Use Arc’s shortcuts", "shortcuts", "preset, keys of another browser, familiar keys", A | L | W, "", "Use Arc’s Shortcuts", "Use Arc’s Shortcuts"},
    {"shortcuts-reset-all", "Reset all shortcuts", "shortcuts", "default keys", All4, "Reset all", "Reset All", "Reset All", "Reset all"},

    {"user-agent", "Browser identity (user agent)", "compatibility", "identify as, website compatibility, chrome, safari, firefox", All4,
        "User agent", "Identify as", "Identify as", "Compatibility (user agent)"},

    // Privacy.
    {"content-blocking", "Block trackers and ads", "privacy", "adblock, ad block, ad blocker, ads, easylist, ublock, content blocking, tracking protection", All4,
        "", "", "", "Block ads and trackers"},
    {"web-fonts", "Web fonts", "privacy", "block fonts, download fonts, font blocking", D},
    {"content-blocking-cookie-notices", "Hide cookie notices", "privacy", "cookie banner, cookie consent, gdpr", D},
    {"content-blocking-chat", "Hide chat widgets", "privacy", "chat bubble, support chat, annoyances", D},
    {"content-blocking-social", "Hide social media buttons and sign-in prompts", "privacy", "like button, share buttons, sign in with google, annoyances", D},
    {"content-blocking-notices", "Hide newsletter and open-in-app pop-ups", "privacy", "newsletter, open in app, annoyances", D},
    {"content-blocking-embeds", "Click to load embedded videos and posts", "privacy", "youtube, facebook, instagram, tiktok, embeds", D},
    {"content-blocking-lists", "Filter lists", "privacy", "adblock lists, easylist, hosts file, subscriptions, adguard, add a list by address", All4, "Filter lists", "", "Filter Lists"},
    {"my-filters", "My filters", "privacy", "own rules, cosmetic filters, block element, custom filters", All4, "My filters"},
    {"content-blocking-sites", "Sites with their own blocking settings", "privacy", "blocking exceptions, allow ads, whitelist, shield, do not block, ad blocker off", A | W, "Sites with their own settings", "", "", "Do not block on these sites"},
    {"prevent-tracking", "Prevent cross-site tracking", "privacy", "third-party cookies, cross-site cookies, cookies, itp", All4},
    {"cross-site-cookie-site", "Sites allowed cross-site cookies", "privacy", "third-party cookies, cookie exceptions", A | W},
    {"https-first", "Load pages over HTTPS when the site supports it", "privacy", "https upgrade, secure connection", A},
    {"https-only", "Always use HTTPS", "privacy", "https only, secure connection, http warning", All4,
        "Always use HTTPS: warn before loading a page over http", "", "", "", "security"},
    {"local-authorities", "Trust certificate authorities added to this computer", "privacy",
        "certificate, root certificate, ca, company network, inspection, own server, self-signed, update-ca-certificates", L, "", "", "", "", "security"},
    {"hardened-field", "Hardened mode", "privacy", "lockdown mode, jit, javascript hardening, security", All4},
    {"preload-pages", "Preload pages and connect to sites ahead of time", "privacy", "prefetch, prerender, preconnect, faster pages", All4},
    {"device-access", "Let websites ask to use USB, serial, HID and Bluetooth devices", "privacy", "webusb, web serial, webserial, webhid, web bluetooth", A},
    {"webrtc-ip-policy-field", "WebRTC may use", "privacy", "webrtc leak, ip address, calls, local address", All4},
    {"show-privacy-stats", "Show privacy statistics on the start page", "privacy", "privacy report, trackers blocked, start page", A},
    {"remove-tracking-parameters", "Remove tracking parameters from links", "privacy", "clean links, utm, fbclid, gclid, link tracking, links and network", D},
    {"skip-tracking-redirects", "Skip tracking redirects", "privacy", "redirectors, debounce, link tracking, links and network", D},
    {"skip-amp", "Open publishers' pages instead of AMP copies", "privacy", "amp, google amp", A},
    {"forget-bounce-trackers", "Forget sites that pages only bounce through", "privacy", "bounce tracking, redirect tracking", D},
    {"global-privacy-control", "Tell websites not to sell or share my data", "privacy", "global privacy control, gpc, do not track, dnt", All4,
        "Tell websites not to sell or share my data (Global Privacy Control)"},
    {"partition-network-state", "Keep other sites' caches and connections separate for each site", "privacy", "partitioning, state partitioning, cache isolation, links and network", A},
    {"fingerprinting-protection", "Protect against fingerprinting", "privacy", "canvas, webgl, farbling, resist fingerprinting", All4},
    {"fingerprinting-sites", "Sites without fingerprinting protection", "privacy", "canvas, webgl, fingerprinting exceptions, resist fingerprinting", W},
    {"fingerprinting-blend-in", "Blend in: tell protected sites this is Safari on a Mac", "privacy", "resist fingerprinting, identity, time zone", All4},
    {"tor-bridges", "Tor bridges", "privacy", "onion, snowflake, obfs4, meek, censorship", All4, "Connect", "Bridges", "Bridges", "Bridges"},
    {"tor-custom-bridges", "Your own Tor bridges", "privacy", "bridge lines", D, "Use these bridges", "Your bridges", "Your bridges"},
    {"tor-open-onion", "Open sites' .onion addresses automatically in Tor windows", "privacy", "onion location", D},
    {"tor-updates", "Use Tor for lists, updates and extension downloads", "privacy", "tor for own connections", A},
    {"own-connections-enabled", "Let Summit make its own connections", "privacy", "telemetry, phone home, background requests, offline, summit's own connections", All4,
        "", "", "", "Summit’s own connections"},
    // Its rows on air/OS: one for each of core/OwnConnections' with a switch.
    {"own-connection-updates", "Summit updates", "privacy", "own connections, update check", D, "", kOwnGNOME, kOwnKDE},
    {"own-connection-extension-updates", "Extension updates", "privacy", "own connections, add-on updates", D, "", kOwnGNOME, kOwnKDE},
    {"own-connection-extension-blocklist", "Malicious extension list", "privacy", "own connections, blocklist, bad add-ons", D, "", kOwnGNOME, kOwnKDE},
    {"own-connection-revocations", "Certificate revocations", "privacy", "own connections, crl, ocsp", D, "", kOwnGNOME, kOwnKDE},
    {"own-connection-site-warnings", "Site warning lists", "privacy", "own connections, phishing, malware, safe browsing", D, "", kOwnGNOME, kOwnKDE},
    {"own-connection-filter-lists", "Filter list updates", "privacy", "own connections, easylist, update filter lists", D, "Filter lists", kOwnGNOME, kOwnKDE},
    {"own-connection-link-privacy", "Link privacy lists", "privacy", "own connections, tracking parameters, redirectors", D, "", kOwnGNOME, kOwnKDE},
    {"own-connection-translation-models", "Translation models", "privacy", "own connections, download languages, translate", D, "", kOwnGNOME, kOwnKDE},
    {"own-connection-location", "Finding this computer's location", "privacy", "own connections, geolocation, wi-fi networks, beacondb", D, "Location", kOwnGNOME, kOwnKDE},
    {"own-connection-captive-portal", "Captive portal check", "privacy", "own connections, wi-fi sign-in page, hotel", D, "", kOwnGNOME, kOwnKDE},
    {"own-connection-feeds", "Feeds", "privacy", "own connections, rss, atom, refresh feeds", D, "", kOwnGNOME, kOwnKDE},
    {"own-connection-live-folders", "Live folders", "privacy", "own connections, github, gitlab, pull requests, merge requests, issues", D, "", kOwnGNOME, kOwnKDE},
    {"own-connection-page-watch", "Watched pages", "privacy", "own connections, page changes, notify when a page changes, price", D, "", kOwnGNOME, kOwnKDE},
    {"own-connection-password-check", "Password breach check", "privacy", "own connections, have i been pwned, leaked passwords", D, "", kOwnGNOME, kOwnKDE},

    {"safe-browsing", "Warn about fraudulent and malicious websites", "security", "safe browsing, phishing, malware, scam, dangerous sites", All4},
    {"safe-browsing-update", "Update the lists of fraudulent websites", "security", "safe browsing lists, phishing lists", All4, "Update now", "Update Now", "Update Now", "Lists of fraudulent and malicious websites"},

    // Network.
    {"proxy-manual", "Proxy", "network", "http proxy, socks, socks5, pac, manual proxy, system proxy, https proxy, socks5 host", All4, "Manual proxy", "Connect", "Connect", "Proxy"},
    {"proxy-system", "Use the system's proxy settings", "network", "system proxy, automatic proxy", D | W, "", "Connect", "Connect", "Windows’ proxy"},
    {"proxy-none", "No proxy", "network", "direct connection, turn off the proxy", D | W, "", "Connect", "Connect", "No proxy"},
    {"proxy-use-profile", "Use the proxy of all windows", "network", "private proxy, same proxy in private windows", A},
    {"proxy-pac", "Automatic proxy configuration (PAC)", "network", "pac file, wpad, proxy script", D,
        "Automatic proxy configuration (PAC) address", "Address of a proxy script (PAC)", "Proxy script (PAC)"},
    {"proxy-socks-dns", "Proxy DNS lookups when using SOCKS5", "network", "remote dns, dns leak", A},
    {"proxy-bypass", "Hosts that skip the proxy", "network", "no proxy, proxy exceptions, bypass", All4, "No proxy for", "No proxy for", "No proxy for", "No proxy for"},
    {"proxy-check", "Exit country or zone for Blend in", "network", "proxy time zone, exit location, check with proton", D, "Check with Proton"},
    {"proxy-scope", "Another proxy for a container", "network", "container proxy, proxy for all windows", A, "Settings for"},
    {"proxy-private", "Another proxy for private windows", "network", "private proxy, own proxy, incognito proxy, private windows connect", All4, "Another proxy for private windows", "Private windows connect", "Private windows connect"},
    {"secure-dns", "Secure DNS", "network", "dns over https, doh, name server, cloudflare, quad9", All4},
    {"secure-dns-nextdns", "NextDNS configuration", "network", "nextdns id", All4, "NextDNS ID", "NextDNS configuration ID", "NextDNS configuration ID"},
    {"secure-dns-custom", "DNS over HTTPS address", "network", "custom dns, doh server", All4, "Address", "DNS over HTTPS address (https://…)"},

    // Containers.
    {"container-new-tabs", "Container for new tabs", "containers", "temporary container, new tabs open in", All4, "New tabs open in", "New tabs open in", "New tabs open in", "New tabs open in"},
    {"container-create", "Containers", "containers", "new container, multi-account, separate cookies, contextual identities", All4,
        "New container", "New Container", "New Container"},
    {"container-sites", "Sites that always open in a container", "containers", "assign site, always opens here", All4, "Always opens here",
        "Add a site that always opens here", "Add Site"},
    {"container-history", "Own history of a container", "containers", "separate history, suggestions, form values, keep apart", All4, "Own history", "New Container", "New Container", "Own history"},

    // History and data.
    {"clear-history", "Clear history", "data", "delete history, clear browsing data, erase", All4, "Clear history",
        "Clear History and Website Data", "Clear History and Website Data", "Clear history"},
    {"clear-range", "How far back history and data are cleared", "data", "last hour, today, all time, period", D, "Clear what was saved in", "Clear History and Website Data", "Clear History and Website Data"},
    {"clear-which", "History to clear", "data", "shared history, own history, container", A},
    {"clear-used-before", "Clear a time range also for sites used before", "data", "sites you know, older sites, last hour, stay signed in", kAirOS, "Also for sites you already used before"},
    {"clear-cache", "Clear the cache", "data", "delete cache, cached files", All4, "Clear cache", "Clear History and Website Data", "Clear History and Website Data"},
    {"clear-site-data", "Clear cookies and site data", "data", "delete cookies, website data, storage, sign out everywhere", All4, "Clear cookies and site data", "Clear History and Website Data", "Clear History and Website Data"},
    {"quit-history", "When Summit quits, clear", "data", "clear on exit, delete on close, clear cookies on quit, forget history, forgetting", All4, "History", {}, {}, "History"},
    {"quit-forms", "Clear form values when Summit quits", "data", "clear on exit, delete on close, form history, typed into forms, autocomplete", All4, "Form values", "Form values", "Form values", "Form values"},
    {"quit-cache", "Clear the cache when Summit quits", "data", "clear on exit, delete on close", All4, "Cache", "Cached pages and images", "Cached pages and images", "The cache"},
    {"quit-cookies", "Clear cookies and site data when Summit quits", "data", "clear on exit, delete on close, clear cookies on quit", All4, "Cookies and site data", "Cookies and website data", "Cookies and website data", "Cookies and site data"},
    {"quit-downloads", "Clear the downloads list when Summit quits", "data", "clear on exit, delete on close", All4, "Downloads list", "The downloads list", "The downloads list", "Downloads list"},
    {"forget-on-close", "Forget sites when their last tab closes", "data", "forgetful browsing, delete cookies, keep these sites, forgetting", D,
        "Forget sites when their last tab closes, except", "Forget sites when their last tab closes", "Forget sites when their last tab closes"},
    {"kept-sites", "Sites to keep", "data", "never forget these sites, stay signed in, keep cookies, exceptions, forgetting", L, "", "", "Sites to Keep"},
    {"lock-private", "Lock private and Tor windows", "data", "private windows password, fingerprint, lock incognito", All4},
    {"lock-private-saver", "Lock private windows when the screen saver starts", "data", "screen lock", All4, "Also when the screen saver starts",
        "Also lock them when the screen saver starts", "Also when the screen saver starts", "Also lock them with the screen"},
    {"close-private", "Close private and Tor windows", "data", "close incognito, idle", All4},
    {"site-data", "Site data", "data", "stored data, storage used, remove site data, cookies of a site, list of cookies", D, "", "", "Site Data"},
    {"forget-certificates", "Trusted certificates", "data", "accepted certificates, tls exceptions, certificate errors", All4,
        "Forget trusted certificates", "Accepted Certificates", "Accepted certificates", "Accepted certificates", "sites"},

    {"site-autoplay", "Media that start by themselves", "sites", "autoplay, video, sound, audio, play, for all sites", A},
    {"block-notifications", "Don't let sites ask to send notifications", "sites", "notification requests, push, block, prompts, for all sites", A},
    {"site-permissions", "Site permissions", "sites", "camera, microphone, location, notifications, pop-ups, sound, allow, block, remove", All4, "Site permissions", "Saved Answers", "Site Permissions"},
    {"site-zoom", "Zoom levels of sites", "sites", "page zoom, page size, zoom of a site, reset zoom", W, "", "", "", "Zoom"},
    {"unread-sites-off", "Sites whose tabs show no unread counts", "sites", "badge, unread, pinned tabs", W, "", "", "", "No unread counts"},
    {"history-swipe", "Swipe with two fingers to go back or forward", "shortcuts", "touchpad, trackpad, horizontal scroll, history", All4, "", "", "", "", "browsing"},
    {"middle-scroll", "Scroll by pressing the middle button on a page", "shortcuts", "autoscroll, middle click, pan scrolling, wheel button", All4, "", "", "", "", "browsing"},
    {"command-wheel-zoom", "Zoom the page with Command and the mouse wheel", "shortcuts", "ctrl, scroll wheel, page zoom, zooming by accident", A},
    {"link-rules", "Where links open", "links", "link routing, rules, open links in, container for site, small window, other apps, sites to replace, rewrite, redirect, test a link", All4,
        "Where links open", "Link rules", "Link rules", "Link rules", "tabs"},
    {"link-fallback", "Where other links from applications open", "links", "external links, default place, small window, private window", A, "Other links from applications open in"},
    {"link-rewrites", "Other site names", "links", "rewrite, redirect, replace site, old reddit, alternative front end", All4, "Other site names", "Link rules", "Link rules", "Sites to replace", "tabs"},
    {"link-test", "Test a link", "links", "link rules, where does this link open", D, "", "Link rules", "Link rules", "", "tabs"},
    {"link-handlers", "Link handlers", "links", "mailto, protocols, e-mail links, schemes", A, "Link handlers"},

    // Developer.
    {"mcp-enabled", "Let debugging tools connect to Summit", "developer", "mcp, mcp server, claude, automation, remote debugging", All4,
        "Let debugging tools connect to Summit (MCP server)"},
    {"mcp-port", "Port of the debugging server", "developer", "mcp port", All4, "Port", "Port", "Port", "Port"},
    {"mcp-local", "Debugging tools only from this computer", "developer", "mcp, network, localhost", All4, "Only from this computer", "Only from this computer", "Only from this computer", "Only from this computer"},
    {"mcp-private", "Debugging tools in private windows", "developer", "mcp", All4, "Also in private and Tor windows", "Also in private windows", "Also in private windows", "Also in private and Tor windows"},
    {"mcp-ask", "Ask before new MCP clients act", "developer", "mcp approval", All4,
        "Ask before a new client acts (clients from other computers are always asked)", "", "", "Ask before a new client acts"},
    {"mcp-forget", "Forget allowed MCP clients", "developer", "mcp approval, clients allowed always", All4, "Forget allowed clients", "Clients allowed always", "Forget Clients Allowed Always", "Clients allowed always"},
    {"mcp-new-token", "New access token", "developer", "mcp token, reset token", All4, "New access token", "New Access Token", "New Access Token"},
    {"automation-allowed", "Allow remote automation (WebDriver)", "developer", "selenium, webdriver, testing", D,
        "Allow remote automation (WebDriver) of this profile"},
    {"extension-developer-mode", "Extension developer mode", "developer", "unpacked extension, sideload, unsigned extension", D,
        "Extension developer mode: install extensions no store has signed"},

    // Experimental.
    {"page-minimap", "Show a page minimap while scrolling", "experimental", "mini map, page overview, scroll position", All4},
};

// Below a word's start a name counts (commands::Score's classes); less is
// letters scattered through a long title, unless most of them are together.
constexpr double kWordStartScore = 4e4;
constexpr double kEveryWordScore = 3e4;
constexpr double kSectionScore = 1e4;

double Scored(std::string_view typed, std::string_view name)
{
    const double score = commands::Score(typed, name);
    if (score >= kWordStartScore) return score;
    return score >= std::max(92.0, 30.0 * typed.size()) ? score : 0;
}

template<class Visit>
void Split(std::string_view text, char separator, Visit visit)
{
    while (!text.empty()) {
        const auto end = text.find(separator);
        auto part = text.substr(0, end);
        while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
        while (!part.empty() && part.back() == ' ') part.remove_suffix(1);
        if (!part.empty()) visit(part);
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
}

double Best(std::string_view typed, std::string_view label, std::string_view row, std::string_view synonyms)
{
    double best = std::max(Scored(typed, label), Scored(typed, row));
    Split(synonyms, ',', [&](std::string_view synonym) { best = std::max(best, Scored(typed, synonym) * 0.9); });
    return best;
}
}

const std::vector<Setting>& All() { return kSettings; }

const Setting* Find(std::string_view id)
{
    for (const auto& setting : kSettings)
        if (setting.id == id) return &setting;
    return nullptr;
}

std::string_view SectionOn(const Setting& setting, Platform platform)
{
    return (platform == kGNOME || platform == kKDE) && !setting.linuxSection.empty() ? setting.linuxSection : setting.section;
}

std::string_view RowOn(const Setting& setting, Platform platform)
{
    const auto own = platform == kAirOS ? setting.airos : platform == kGNOME ? setting.gnome : platform == kKDE ? setting.kde
        : platform == kWindows ? setting.windows : std::string_view();
    return own.empty() ? setting.label : own;
}

int RowMatch(std::string_view text, std::string_view wanted)
{
    // "_" and "&" are mnemonics, in what a row shows as in the lines above.
    auto plain = [](std::string_view from) {
        std::string to;
        for (const char c : from)
            if (c != '_' && c != '&') to += c;
        for (bool more = true; more;) {
            more = false;
            for (const std::string_view end : {":", " ", "\u2026"})
                if (to.ends_with(end)) {
                    to.resize(to.size() - end.size());
                    more = true;
                }
        }
        return to;
    };
    const auto row = plain(text), want = plain(wanted);
    if (want.empty()) return 0;
    return row == want ? 2 : row.starts_with(want) ? 1 : 0;
}

std::string_view SectionName(std::string_view section)
{
    if (section == "autofill") return "AutoFill";
    // Pages of the Linux Preferences alone.
    if (section == "appearance") return "Appearance";
    if (section == "tabs") return "Tabs";
    if (section == "languages") return "Languages";
    if (section == "shortcuts") return "Shortcuts";
    if (section == "profiles") return "Profiles";
    #if defined(__HAIKU__)
    if (section == "data") return "History and data";
    constexpr std::string_view kSuffix = " settings";
#else
    if (section == "data") return "History and Data";
    constexpr std::string_view kSuffix = " Settings";
#endif
    for (const auto& command : commands::All())
        if (commands::IsSettings(command) && commands::Section(command) == section) {
            auto name = command.label;
            if (name.ends_with(kSuffix)) name.remove_suffix(kSuffix.size());
            return name;
        }
    return {};
}

namespace {
std::string_view Trimmed(std::string_view typed)
{
    while (!typed.empty() && typed.front() == ' ') typed.remove_prefix(1);
    while (!typed.empty() && typed.back() == ' ') typed.remove_suffix(1);
    return typed.size() > 256 ? std::string_view() : typed;
}

template<class Item>
void Rank(std::vector<Item>& found, size_t limit)
{
    std::stable_sort(found.begin(), found.end(), [](const Item& a, const Item& b) { return a.score > b.score; });
    if (found.size() > limit) found.resize(limit);
}
}

std::vector<Found> Search(std::string_view typed, Platform platform, size_t limit, const std::function<bool(const Setting&)>& shown)
{
    typed = Trimmed(typed);
    std::vector<Found> found;
    if (typed.empty()) return found;
    std::vector<std::string_view> words;
    Split(typed, ' ', [&](std::string_view word) { words.push_back(word); });
    for (const auto& setting : kSettings) {
        if (!(setting.platforms & platform) || (shown && !shown(setting))) continue;
        const auto row = RowOn(setting, platform);
        const auto section = SectionName(SectionOn(setting, platform));
        double score = Best(typed, setting.label, row, setting.synonyms);
        if (score < kWordStartScore && words.size() > 1) {
            // Every word starts one of its words, in any order.
            const bool every = std::all_of(words.begin(), words.end(), [&](std::string_view word) {
                return Best(word, setting.label, row, setting.synonyms) >= kWordStartScore * 0.9 || commands::Score(word, section) >= kWordStartScore;
            });
            if (every) score = std::max(score, kEveryWordScore - setting.label.size());
        }
        // One letter is the start of too much to list whole sections.
        if (score < kSectionScore && typed.size() > 1 && commands::Score(typed, section) >= kWordStartScore) score = kSectionScore;
        if (score > 0) found.push_back({&setting, score});
    }
    Rank(found, limit);
    return found;
}

std::vector<FoundCommand> SearchCommands(std::string_view typed, size_t limit, const std::function<bool(std::string_view)>& shown)
{
    typed = Trimmed(typed);
    std::vector<FoundCommand> found;
    if (typed.empty()) return found;
    std::vector<std::string_view> words;
    Split(typed, ' ', [&](std::string_view word) { words.push_back(word); });
    for (const auto* command : shortcuts::Editable()) {
        if (shown && !shown(command->id)) continue;
        double score = Best(typed, command->label, command->label, command->synonyms);
        if (score < kWordStartScore && words.size() > 1
            && std::all_of(words.begin(), words.end(), [&](std::string_view word) {
                return Best(word, command->label, command->label, command->synonyms) >= kWordStartScore * 0.9;
            }))
            score = std::max(score, kEveryWordScore - command->label.size());
        if (score > 0) found.push_back({command, score});
    }
    Rank(found, limit);
    return found;
}

std::string FoundText(size_t settings, size_t commands)
{
    auto count = [](size_t number, const char* what) { return std::to_string(number) + " " + what + (number == 1 ? "" : "s"); };
    if (!settings && !commands) return "Nothing found";
    if (!commands) return count(settings, "setting") + " found";
    if (!settings) return count(commands, "command") + " found";
    return count(settings, "setting") + " and " + count(commands, "command") + " found";
}
}
