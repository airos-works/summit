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
std::string SavedDetailsScript(bool passwords);
// Click to load (#469), in the top document, in the browser's world, through
// summitEmbeds: {type: "state"} answers "on" when the blocker stops this
// page's embedded players and posts (contentblocker::EmbedRules); the script
// then puts a placeholder with Load and "Always for this site" in place of
// each, and Load gives the frame its address again with the load marker
// (a YouTube player as youtube-nocookie.com). {type: "always"} allows the
// site's embeds from now on (not saved for private windows).
extern const char* const kEmbedsScript;
}
