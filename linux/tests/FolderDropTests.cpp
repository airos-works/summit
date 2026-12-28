// Drive the desktop drop bridge against a real WPE page and a loopback upload.
// Build with the Linux app and run as for summit-web-tests.
#include "common/PageDrops.h"
#include "common/WorldScripts.h"
#include <wpe/headless/wpe-headless.h>
#include <libsoup/soup.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

namespace {
namespace fs = std::filesystem;
using summit::desktop::PageDrops;
using summit::desktop::HeldWorld;

constexpr char page[] = R"HTML(<!doctype html><style>body{height:400px}</style>
<input type=file webkitdirectory hidden>
<script>
async function upload(files) {
    const pieces = [];
    for (const [path, file] of files.sort(([a], [b]) => a < b ? -1 : a > b ? 1 : 0)) {
        if (file.name !== path.split('/').pop()) throw Error('incorrect file name');
        if (pieces.length) pieces.push('\n');
        pieces.push(path, '=', file);
    }
    const result = await fetch('/upload', {method:'POST', body:new Blob(pieces)});
    document.title = result.ok ? 'PASS' : 'FAIL paths or contents';
}
if (location.hash === '#field') {
    const field = document.querySelector('input');
    field.hidden = false;
    field.onchange = () => upload([...field.files].map(file => ['/' + file.webkitRelativePath, file]))
        .catch(error => document.title = 'FAIL ' + error);
} else {
    ondragover = event => event.preventDefault();
    ondrop = async event => {
        event.preventDefault();
        try {
            const items = [...event.dataTransfer.items].map(item => item.webkitGetAsEntry());
            const direct = location.hash === '#direct';
            if ((direct ? items.length !== 1 : items.length !== 2 || !items[1].isFile)
                || !items[0].isDirectory || items[0].fullPath !== '/photos')
                throw Error('incorrect root entries');
            const found = [];
            async function visit(entry) {
                if (entry.isFile) {
                    const file = await new Promise((ok, fail) => entry.file(ok, fail));
                    found.push([entry.fullPath, file]);
                    return;
                }
                const reader = entry.createReader();
                for (;;) {
                    const entries = await new Promise((ok, fail) => reader.readEntries(ok, fail));
                    if (!entries.length) break;
                    for (const child of entries) await visit(child);
                }
            }
            for (const item of items) await visit(item);
            const gets = path => new Promise(resolve => items[0].getFile(path, {}, () => resolve(true), () => resolve(false)));
            if (!await gets('album 0/0%.txt')) throw Error('missing nested file');
            for (const path of ['../secret', '/secret', 'link', 'loop/secret', '.hidden'])
                if (await gets(path)) throw Error('unexpected access to ' + path);
            await upload(found);
        } catch (error) { document.title = 'FAIL ' + error; }
    };
}
</script>)HTML";

enum class Target { Entries, Field, Direct };

bool run(WPEDisplay* display, const fs::path& root, bool ephemeral, Target kind, std::string expected)
{
    g_autoptr(SoupServer) server = soup_server_new(nullptr, nullptr);
    soup_server_add_handler(server, nullptr, [](SoupServer*, SoupServerMessage* message, const char* path, GHashTable*, gpointer data) {
        if (g_str_equal(path, "/")) {
            soup_server_message_set_status(message, SOUP_STATUS_OK, nullptr);
            soup_server_message_set_response(message, "text/html", SOUP_MEMORY_STATIC, page, sizeof(page) - 1);
            return;
        }
        auto* body = soup_server_message_get_request_body(message);
        bool matches = g_str_equal(path, "/upload") && body->length
            && std::string_view(body->data, body->length) == *static_cast<const std::string*>(data);
        soup_server_message_set_status(message, matches ? SOUP_STATUS_NO_CONTENT : SOUP_STATUS_BAD_REQUEST, nullptr);
    }, &expected, nullptr);
    if (!soup_server_listen_local(server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, nullptr))
        return false;
    auto* addresses = soup_server_get_uris(server);
    g_autofree char* uri = g_uri_to_string(static_cast<GUri*>(addresses->data));
    g_slist_free_full(addresses, [](gpointer p) { g_uri_unref(static_cast<GUri*>(p)); });

    g_autoptr(WebKitNetworkSession) session = ephemeral ? webkit_network_session_new_ephemeral()
        : webkit_network_session_new(root.c_str(), root.c_str());
    g_autoptr(WebKitWebView) view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
        "display", display, "network-session", session, nullptr));
    const bool direct = kind == Target::Direct;
    auto folder = (root / "photos").string();
    PageDrops::pageCreated(view);
    g_signal_connect(view, "run-file-chooser", G_CALLBACK(+[](WebKitWebView* view, WebKitFileChooserRequest* request, gpointer data) -> gboolean {
        if (!data)
            return PageDrops::chooseFiles(view, request);
        const char* files[2];
        files[0] = static_cast<const char*>(data);
        files[1] = nullptr;
        webkit_file_chooser_request_select_files(request, files);
        return true;
    }), direct ? folder.data() : nullptr);
    auto* target = webkit_web_view_get_wpe_view(view);
    wpe_view_resized(target, 640, 480);
    wpe_view_map(target);
    auto fragment = direct ? "#direct" : kind == Target::Field ? "#field" : "#entries";
    webkit_web_view_load_uri(view, (std::string(uri) + fragment).c_str());
    do {
        g_main_context_iteration(nullptr, TRUE);
    } while (webkit_web_view_is_loading(view));
    bool done = direct, taken = direct;
    if (direct) {
        // A port that can read the directory itself gets a single File.
        webkit_web_view_call_async_javascript_function(view, R"JS(
            const input = document.createElement('input');
            input.type = 'file';
            input.onchange = () => {
                const data = new DataTransfer();
                data.items.add(input.files[0]);
                document.body.dispatchEvent(new DragEvent('drop', { bubbles: true, dataTransfer: data }));
            };
            input.click();
        )JS", -1, nullptr, HeldWorld("test"), nullptr, nullptr, nullptr, nullptr);
    } else {
        PageDrops::drop(view, 20, 20, { { folder, (root / "one").string() } }, [&](bool accepted) {
            done = true;
            taken = accepted;
        });
    }
    while (!done || (taken && !webkit_web_view_get_title(view)))
        g_main_context_iteration(nullptr, TRUE);
    const char* title = webkit_web_view_get_title(view);
    std::cout << (ephemeral ? "Private " : "Ordinary ") << fragment << " " << (title ? title : "Drop rejected") << std::endl;
    bool passed = taken && !g_strcmp0(title, "PASS");
    wpe_view_unmap(target);
    return passed;
}
}

int main()
{
    g_timeout_add_seconds(45, [](gpointer) -> gboolean { std::cerr << "Folder drop timed out\n"; std::exit(1); }, nullptr);
    g_autoptr(WPEDisplay) display = wpe_display_headless_new();
    if (!wpe_display_connect(display, nullptr))
        return 1;
    g_autofree char* temp = g_dir_make_tmp("summit-folder-XXXXXX", nullptr);
    if (!temp)
        return 1;
    fs::path root(temp);
    std::ofstream(root / "secret") << "outside";
    std::ofstream(root / "one") << "single";
    std::vector<std::string> files;
    for (int i = 0; i < 300; ++i) {
        std::string name = "photos/album " + std::to_string(i % 4) + "/" + std::to_string(i) + "%.txt";
        fs::create_directories((root / name).parent_path());
        std::ofstream(root / name) << i;
        files.push_back("/" + name + "=" + std::to_string(i));
    }
    fs::create_symlink(root / "secret", root / "photos/link");
    fs::create_directory_symlink(root, root / "photos/loop");
    std::ofstream(root / "photos/.hidden") << "hidden";
    std::sort(files.begin(), files.end());
    std::string expected = "/one=single";
    for (const auto& name : files)
        expected += '\n' + name;
    bool passed = true;
    for (bool ephemeral : { false, true }) {
        passed &= run(display, root, ephemeral, Target::Entries, expected);
        for (auto kind : { Target::Field, Target::Direct })
            passed &= run(display, root, ephemeral, kind, expected.substr(expected.find('\n') + 1));
    }
    fs::remove_all(root);
    return passed ? 0 : 1;
}
