// The files of resources/ that Summit for Linux builds in (as air/OS's
// Summit.rdef and Android's assets carry them): the content blocker's lists
// and scripts, link privacy's rules, the known fingerprinting scripts and the
// autofill helper (Passwords.cpp), and local translation (Translation.cpp: the
// page script, the translator page, Bergamot's worker and the model registry),
// Certificate Transparency's log list (Browser.cpp), and the sites that ask
// for an off-the-record visit (OffTheRecord.cpp), Kagi's !bangs (Browser.cpp) and Copy Link
// with Highlight's page script (#644).
// SUMMIT_RESOURCES is the repository's resources folder (CMakeLists.txt,
// which also rebuilds this file when one of them changes).
#include "Protections.h"

#include <array>

#define SUMMIT_INCBIN(symbol, file)                                                         \
    __asm__(".section .rodata\n"                                                           \
            ".balign 16\n"                                                                 \
            ".local " #symbol "_start\n" #symbol "_start:\n"                               \
            ".incbin \"" SUMMIT_RESOURCES "/" file "\"\n"                                  \
            ".local " #symbol "_end\n" #symbol "_end:\n"                                   \
            ".byte 0\n"                                                                    \
            ".previous\n");                                                                \
    extern "C" const char symbol##_start[] __asm__(#symbol "_start");                      \
    extern "C" const char symbol##_end[] __asm__(#symbol "_end");

// Tor Browser's built-in bridges (TorService.cpp), as Android's assets carry them.
SUMMIT_INCBIN(summit_tor_bridges, "../android/app/src/main/assets/tor/bridges.json")
SUMMIT_INCBIN(summit_cb_cname, "content-blocker/brave-firstparty-cname.txt")
SUMMIT_INCBIN(summit_cb_cookies, "content-blocker/easylist-cookies.txt")
SUMMIT_INCBIN(summit_cb_easylist, "content-blocker/easylist.txt")
SUMMIT_INCBIN(summit_cb_easyprivacy, "content-blocker/easyprivacy.txt")
SUMMIT_INCBIN(summit_cb_generic, "content-blocker/generic.js")
SUMMIT_INCBIN(summit_cb_picker, "content-blocker/picker.js")
SUMMIT_INCBIN(summit_cb_procedural, "content-blocker/procedural.js")
SUMMIT_INCBIN(summit_cb_redirects, "content-blocker/redirects.json")
SUMMIT_INCBIN(summit_cb_scriptlets, "content-blocker/scriptlets.json")
SUMMIT_INCBIN(summit_cb_badware, "content-blocker/ublock-badware.txt")
SUMMIT_INCBIN(summit_cb_filters, "content-blocker/ublock-filters.txt")
SUMMIT_INCBIN(summit_cb_privacy, "content-blocker/ublock-privacy.txt")
SUMMIT_INCBIN(summit_cb_quickfixes, "content-blocker/ublock-quick-fixes.txt")
SUMMIT_INCBIN(summit_cb_unbreak, "content-blocker/ublock-unbreak.txt")
SUMMIT_INCBIN(summit_lp_query, "link-privacy/query-filter.json")
SUMMIT_INCBIN(summit_lp_clean, "link-privacy/clean-urls.json")
SUMMIT_INCBIN(summit_lp_debounce, "link-privacy/debounce.json")
SUMMIT_INCBIN(summit_lp_summit, "link-privacy/summit-query-filter.json")
SUMMIT_INCBIN(summit_autofill_helper, "autofill/summit-autofill.js")
SUMMIT_INCBIN(summit_reader_probe, "reader/Readability-readerable.js")
SUMMIT_INCBIN(summit_reader_parse, "reader/Readability.js")
SUMMIT_INCBIN(summit_reader_purify, "reader/purify.js")
SUMMIT_INCBIN(summit_reader_extract, "reader/extract.js")
SUMMIT_INCBIN(summit_fp_sites, "fingerprinting/script-sites.txt")
SUMMIT_INCBIN(summit_tr_document, "translation/document.js")
SUMMIT_INCBIN(summit_tr_service, "translation/service.js")
SUMMIT_INCBIN(summit_tr_index, "translation/index.html")
SUMMIT_INCBIN(summit_tr_models, "translation/models.json")
SUMMIT_INCBIN(summit_tr_worker, "translation/bergamot/translator-worker.js")
SUMMIT_INCBIN(summit_tr_bworker, "translation/bergamot/bergamot-translator-worker.js")
SUMMIT_INCBIN(summit_tr_wasm, "translation/bergamot/bergamot-translator-worker.wasm")
SUMMIT_INCBIN(summit_ct_logs, "ct/logs.cnf")
SUMMIT_INCBIN(summit_tls_roots, "ct/roots.pem")
SUMMIT_INCBIN(summit_request_otr, "request-otr/request-otr.json")
SUMMIT_INCBIN(summit_bangs, "bangs/bangs.tsv")
SUMMIT_INCBIN(summit_text_fragment, "text-fragment/selection-link.js")

namespace summit::desktop {

namespace {

struct Resource {
    std::string_view path;
    const char* start;
    const char* end;
};

#define SUMMIT_RESOURCE(symbol, file) Resource { file, symbol##_start, symbol##_end }

const std::array kResources {
    SUMMIT_RESOURCE(summit_tor_bridges, "tor/bridges.json"),
    SUMMIT_RESOURCE(summit_cb_cname, "content-blocker/brave-firstparty-cname.txt"),
    SUMMIT_RESOURCE(summit_cb_cookies, "content-blocker/easylist-cookies.txt"),
    SUMMIT_RESOURCE(summit_cb_easylist, "content-blocker/easylist.txt"),
    SUMMIT_RESOURCE(summit_cb_easyprivacy, "content-blocker/easyprivacy.txt"),
    SUMMIT_RESOURCE(summit_cb_generic, "content-blocker/generic.js"),
    SUMMIT_RESOURCE(summit_cb_picker, "content-blocker/picker.js"),
    SUMMIT_RESOURCE(summit_cb_procedural, "content-blocker/procedural.js"),
    SUMMIT_RESOURCE(summit_cb_redirects, "content-blocker/redirects.json"),
    SUMMIT_RESOURCE(summit_cb_scriptlets, "content-blocker/scriptlets.json"),
    SUMMIT_RESOURCE(summit_cb_badware, "content-blocker/ublock-badware.txt"),
    SUMMIT_RESOURCE(summit_cb_filters, "content-blocker/ublock-filters.txt"),
    SUMMIT_RESOURCE(summit_cb_privacy, "content-blocker/ublock-privacy.txt"),
    SUMMIT_RESOURCE(summit_cb_quickfixes, "content-blocker/ublock-quick-fixes.txt"),
    SUMMIT_RESOURCE(summit_cb_unbreak, "content-blocker/ublock-unbreak.txt"),
    SUMMIT_RESOURCE(summit_lp_query, "link-privacy/query-filter.json"),
    SUMMIT_RESOURCE(summit_lp_clean, "link-privacy/clean-urls.json"),
    SUMMIT_RESOURCE(summit_lp_debounce, "link-privacy/debounce.json"),
    SUMMIT_RESOURCE(summit_lp_summit, "link-privacy/summit-query-filter.json"),
    SUMMIT_RESOURCE(summit_autofill_helper, "autofill/summit-autofill.js"),
    SUMMIT_RESOURCE(summit_reader_probe, "reader/Readability-readerable.js"),
    SUMMIT_RESOURCE(summit_reader_parse, "reader/Readability.js"),
    SUMMIT_RESOURCE(summit_reader_purify, "reader/purify.js"),
    SUMMIT_RESOURCE(summit_reader_extract, "reader/extract.js"),
    SUMMIT_RESOURCE(summit_fp_sites, "fingerprinting/script-sites.txt"),
    SUMMIT_RESOURCE(summit_tr_document, "translation/document.js"),
    SUMMIT_RESOURCE(summit_tr_service, "translation/service.js"),
    SUMMIT_RESOURCE(summit_tr_index, "translation/index.html"),
    SUMMIT_RESOURCE(summit_tr_models, "translation/models.json"),
    SUMMIT_RESOURCE(summit_tr_worker, "translation/bergamot/translator-worker.js"),
    SUMMIT_RESOURCE(summit_tr_bworker, "translation/bergamot/bergamot-translator-worker.js"),
    SUMMIT_RESOURCE(summit_tr_wasm, "translation/bergamot/bergamot-translator-worker.wasm"),
    SUMMIT_RESOURCE(summit_ct_logs, "ct/logs.cnf"),
    SUMMIT_RESOURCE(summit_tls_roots, "ct/roots.pem"),
    SUMMIT_RESOURCE(summit_request_otr, "request-otr/request-otr.json"),
    SUMMIT_RESOURCE(summit_bangs, "bangs/bangs.tsv"),
    SUMMIT_RESOURCE(summit_text_fragment, "text-fragment/selection-link.js"),
};

} // namespace

std::string_view BuiltInResource(std::string_view path)
{
    for (const auto& resource : kResources) {
        if (resource.path == path)
            return { resource.start, static_cast<size_t>(resource.end - resource.start) };
    }
    return { };
}

} // namespace summit::desktop
