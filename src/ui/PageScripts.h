#pragma once
#include <initializer_list>
#include <string>
#include <string_view>

namespace summit {
// Scripts every web tab gets at document start, in every frame
// (BWebKitView::AddUserScript). Each talks to the browser through its script
// message handler, with JSON text. Pop-ups, DRM and Picture in Picture stand
// in for page APIs and run in the page's own world, so the browser checks
// what they post as it would the page's; passwords, passkeys and AutoFill run
// in the browser's isolated world, out of the page's reach.
//   summitPopups:    {url, target} for each window.open() the browser refused.
//   summitPip:       the Picture in Picture API: {type: "enter", token},
//                    {type: "exit"}, {type: "context", token} (the video under
//                    a context menu). window.__summitPipLargest() names the
//                    largest video of the frame. A Picture in Picture button
//                    shows over the video under the pointer.
//   summitPasswords: {type: "submit", username, password} after a sign-in;
//                    {type: "field", left, top, right, bottom, width, text}
//                    when the user starts on a sign-in form of the top
//                    document: the browser lists the saved accounts natively
//                    and replies with the chosen one ({username, password})
//                    only, or empty; {type: "filter", text}, {type: "leave"}.
extern const char* const kPopupScript;
// DRM-protected media (#194): where the engine has no Encrypted Media
// Extensions, navigator.requestMediaKeySystemAccess() is answered as a browser
// without the key system answers (NotSupportedError), and summitDrm hears
// {keySystem} once per page for a key system other than Clear Key, so that
// the browser can say why the site's protected video does not play. In secure
// contexts only, as the real method is; mediaCapabilities.decodingInfo() with a
// keySystemConfiguration answers unsupported too (#608, Windows).
extern const char* const kDrmScript;
extern const char* const kPictureInPictureScript;
extern const char* const kPasswordScript;
// The first three without a trace in the page (#789): a message handler in the
// page's world makes window.webkit, which a script cannot take away. page, for
// the page's world, stands in for the APIs only, with no name and no handler;
// browser, for the browser's isolated world, talks to the application and has
// the button on videos. How to use them, the same for every platform:
//   1. A channel for each view (or for the views that share a content
//      manager): small letters and digits, random, never logged. A page that
//      knew it could listen.
//   2. The handlers summitPopups, summitDrm and summitPip in the browser's
//      world, never in the page's. Their messages are those above.
//   3. browser as a user script of that world, page as one of the page's
//      (unless empty), both at document start and in every frame. If the
//      platform has Automatic Picture in Picture, its script belongs in the
//      same world: the two share a video's mark.
//   4. kLargestVideoScript for the menu's Picture in Picture.
// send is what the browser script sends with, a JavaScript function
// (name, text) that says whether the handler is there; kSendToHandlers is the
// one for window.webkit.messageHandlers.
// The two speak through an event of visualViewport. What comes that way is
// the page's word: Picture in Picture starts only on the user's click or key
// (navigator.userActivation, asked in the browser's world), and the
// application checks the rest as if the page had posted it.
struct PageStandIns {
    std::string page, browser;
};
extern const char* const kSendToHandlers;
PageStandIns StandInsForPages(bool popups, bool drm, bool pictureInPicture, std::string_view channel,
    std::string_view send = kSendToHandlers);
// Links clicked in the main frame go to summitFollow (the browser's world):
// for new documents (a script of the browser's world, after the one above),
// and for the open one (any isolated world).
extern const char* const kFollowLinksScript;
std::string FollowLinksNowScript(std::string_view channel);
// The marks by which the engine finds a video, where the page cannot see them:
// for an engine that has them (setUserInfo("+pip-<token>") in the browser's
// world), before the other scripts of that world. Without it the mark is the
// attribute data-summit-pip.
extern const char* const kVideoMarks;
// The token of the main frame's largest video, or empty; in any isolated world.
extern const char* const kLargestVideoScript;
// Passkey autofill (#111): tells the browser where a sign-in field marked
// autocomplete="… webauthn" is when the user goes into it, so that the
// native menu of the site's passkeys opens under it. Runs in every frame; a
// frame's field is reported in the page's coordinates.
extern const char* const kPasskeyFieldScript;
// #415, through summitForms in the top document of https pages:
// {type: "insecureForm", action} when the user sends a form to an http
// address; it is held until the reply, "send" sending it.
extern const char* const kInsecureFormScript;
// AutoFill (#149), in every frame, through summitAutoFill:
//   {type: "field", kind: "address"|"card", field, keys, left, top, right,
//    bottom, width} when the user goes into a field it recognises (by its
//    autocomplete token, else its name, id, label or placeholder), with the
//    keys the form has and the field's place in the page (as
//    kPasskeyFieldScript reports it). The reply comes when the user chooses
//    in the browser's list: the entry's values as JSON (AutoFillAddressFields
//    names, or ccName, ccNumber, ccMonth, ccYear), with which the page fills
//    the form; empty when the list closed without a choice.
//   {type: "leave"} when the field is left, typed in or scrolled away.
//   {type: "submit", address, card} when a form with any is sent.
extern const char* const kAutoFillScript;
// The helpers for the user's saved data (passwords, passkeys, AutoFill) as
// one script that starts them with the user (#614): at the frame's first
// trusted key or pointer press, as a sign-in field gets the focus, or when a
// child frame asks where it is. Before that a page's events call only its
// few listeners (Speedometer 3.1 lost 4 % to theirs). Each helper sees
// summitStart, {event, messages}: the event that started it, and the frame
// message handlers it hands back to answer a starting message. Empty when
// all are empty. One per script world: helpers of one world share it.
std::string WhenUserStarts(std::initializer_list<std::string_view> scripts);
// For hosts without frame metadata on isolated-world messages. Only a
// top-frame, trustworthy site may offer synced details. Require direct
// edits to save passwords alongside an OS autofill service.
// cards: the host can keep payment cards; without it no card leaves the page.
// list: the host lists the entries under the field and leaves it the keyboard,
// so typing filters them; else it asks in a dialog.
std::string SavedDetailsScript(bool passwords, bool cards = false, bool list = false);
// Click to load (#469), in the top document, in the browser's world, through
// summitEmbeds: {type: "state"} answers "on" when the blocker stops this
// page's embedded players and posts (contentblocker::EmbedRules); the script
// then puts a placeholder with Load and "Always for this site" in place of
// each, and Load gives the frame its address again with the load marker
// (a YouTube player as youtube-nocookie.com). {type: "always"} allows the
// site's embeds from now on (not saved for private windows).
extern const char* const kEmbedsScript;
}
