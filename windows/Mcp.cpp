// The debugging server for Windows (docs/mcp.md, #738): settings, sessions, the
// question to the person, and what the window shows while a client acts.
#include "Mcp.h"
#include "DialogLook.h"
#include "MainThread.h"
#include "Palette.h"
#include "Preferences.h"
#include "core/SpaceLock.h"
#include <algorithm>
#include <chrono>
#include <commctrl.h>
#include <condition_variable>
#include <mutex>
#include <openssl/rand.h>

namespace summit::win {
using mcp::Approval;
using mcp::Clients;

namespace mcpx {
Json onMainWait(std::function<void(std::function<void(Json)> reply, std::function<void(std::string)> fail)> start, int milliseconds)
{
    struct Call {
        std::mutex lock;
        std::condition_variable done;
        bool finished = false;
        Json result;
        std::string error;
    };
    auto call = std::make_shared<Call>();
    const auto finish = [call](Json result, std::string error) {
        std::lock_guard lock(call->lock);
        if (std::exchange(call->finished, true)) return;
        call->result = std::move(result);
        call->error = std::move(error);
        call->done.notify_all();
    };
    onMain([finish, start = std::move(start), caller = mcp::CurrentCaller()] {
        const auto fail = [finish](std::string error) { finish({}, error.empty() ? "failed" : std::move(error)); };
        if (!Application::shared) return fail("Summit is closing.");
        mcp::SetCurrentCaller(caller);
        try {
            start([finish](Json value) { finish(std::move(value), {}); }, fail);
        } catch (const std::exception& error) {
            fail(error.what());
        }
        mcp::SetCurrentCaller({});
    });
    std::unique_lock lock(call->lock);
    if (!call->done.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] { return call->finished; }))
        throw mcp::ToolError("Summit did not answer within " + std::to_string(milliseconds / 1000) + " s: the page or the browser is busy or hangs.");
    if (!call->error.empty()) throw mcp::ToolError(call->error);
    return std::move(call->result);
}

Json sync(std::function<Json()> work, int milliseconds)
{
    return onMainWait([work = std::move(work)](auto reply, auto) { reply(work()); }, milliseconds);
}

std::string tabName(const Tab& tab) { return std::to_string(tab.window.id) + "." + std::to_string(tab.id); }

bool reachable(const Window& window)
{
    return !window.closing && (!window.privateMode || window.app.profile.mcpPrivateWindows);
}

bool reachable(const Tab& tab) { return !tab.lockedAway() && (!tab.offTheRecord || tab.window.app.profile.mcpPrivateWindows); }

Window* frontWindow()
{
    // Top-level windows from the front to the back.
    for (HWND hwnd = GetTopWindow(nullptr); hwnd; hwnd = GetWindow(hwnd, GW_HWNDNEXT))
        for (const auto& window : Application::shared->windows)
            if (window->hwnd == hwnd && reachable(*window)) return window.get();
    return nullptr;
}

Tab& resolveTab(const std::string& name)
{
    const auto acted = [](Tab& tab) -> Tab& {
        if (const auto& caller = mcp::CurrentCaller(); !caller.session.empty())
            Clients::Shared().Acted(caller.session, tabName(tab), mcp::SteadySeconds());
        return tab;
    };
    if (name.empty()) {
        auto* window = frontWindow();
        if (!window || !window->tab()) throw mcp::ToolError("There is no window with a tab open.");
        if (!reachable(*window->tab())) throw mcp::ToolError("The shown tab is off the record, which the tools do not reach (Settings > Developer).");
        return acted(*window->tab());
    }
    const auto dot = name.find('.');
    const auto number = [&](const std::string& text) {
        if (text.empty() || text.size() > 18 || text.find_first_not_of("0123456789") != text.npos)
            throw mcp::ToolError("A tab is \"WINDOW.TAB\" as tabs lists them (or TAB alone), not \"" + name + "\".");
        return int64_t(std::stoll(text));
    };
    const auto id = number(dot == name.npos ? name : name.substr(dot + 1));
    const auto windowID = dot == name.npos ? 0 : number(name.substr(0, dot));
    for (const auto& window : Application::shared->windows) {
        if (window->closing || (windowID && window->id != windowID)) continue;
        auto* tab = window->findTab(id);
        // A pin without a tab gets it (Pins.cpp).
        if (!tab && reachable(*window))
            if (const auto* place = window->app.placeOfPin(window->pinAt(id)); place && spacelock::MayShow(window->app.profile, *place)) tab = window->usePin(place->id);
        if (tab) {
            if (!reachable(*window)) throw mcp::ToolError("That tab is in a private window, which the tools do not reach (Settings > Developer).");
            if (tab->lockedAway()) throw mcp::ToolError("That tab is in a locked space.");
            if (!reachable(*tab)) throw mcp::ToolError("That tab is off the record, which the tools do not reach (Settings > Developer).");
            return acted(*tab);
        }
    }
    throw mcp::ToolError("There is no tab " + name + " (tabs lists them).");
}
}

namespace {
std::string clientName(const std::string& name) { return name.empty() ? "An MCP client" : DisplayText(name, 60); }

constexpr int kDeny = 1100, kOnce = 1101, kMinutes = 1102, kAlways = 1103;

Approval question(HWND parent, const mcp::Caller& caller)
{
    const auto client = wide(clientName(caller.client));
    const auto title = L"Allow " + client + L" to control Summit?";
    const auto content = L"“" + client + L"” connected to Summit’s debugging server from "
        + (mcp::LocalAddress(caller.address) ? std::wstring(L"this computer") : wide(DisplayText(caller.address, 60)))
        + L". It wants to read pages and act in them: open tabs, click, type and run scripts.";
    const TASKDIALOG_BUTTON buttons[] {
        { kDeny, L"&Deny" }, { kOnce, L"Allow &once" }, { kMinutes, L"Allow for &30 minutes" }, { kAlways, L"&Always allow" },
    };
    TASKDIALOGCONFIG config { sizeof(config) };
    config.hwndParent = parent;
    config.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_CALLBACK_TIMER;
    config.pszWindowTitle = L"Summit";
    config.pszMainIcon = TD_WARNING_ICON;
    config.pszMainInstruction = title.c_str();
    config.pszContent = content.c_str();
    config.cButtons = UINT(std::size(buttons));
    config.pButtons = buttons;
    config.nDefaultButton = kDeny;
    // The question goes when its client does (#838), and before the request
    // gives up after two minutes. That is no answer: nobody refused.
    struct Asked {
        const mcp::Caller& caller;
        bool unanswered = false;
        bool gone() const { return caller.gone && caller.gone(); }
    } asked { caller };
    config.lpCallbackData = reinterpret_cast<LONG_PTR>(&asked);
    config.pfCallback = [](HWND dialog, UINT message, WPARAM elapsed, LPARAM, LONG_PTR data) -> HRESULT {
        auto& asked = *reinterpret_cast<Asked*>(data);
        if (message == TDN_TIMER && !asked.unanswered && (elapsed > 115000 || asked.gone())) {
            asked.unanswered = true;
            SendMessageW(dialog, TDM_CLICK_BUTTON, kDeny, 0);
        }
        return S_OK;
    };
    if (asked.gone()) return Approval::None; // while another question was open
    int button = 0;
    if (FAILED(showTaskDialog(&config, &button, nullptr, nullptr))) return Approval::Denied;
    // An answer that comes too late for the client.
    if (asked.unanswered || asked.gone()) return Approval::None;
    return button == kOnce ? Approval::Once : button == kMinutes ? Approval::ThirtyMinutes : button == kAlways ? Approval::Always : Approval::Denied;
}
}

McpService::McpService(Application& app)
    : m_app(app)
{
    // Told on any thread.
    Clients::Shared().SetListeners([] {
        onMain([] {
            if (Application::shared && Application::shared->mcp) Application::shared->mcp->controlChanged();
        });
    }, [](const std::vector<std::string>& ended) {
        onMain([ended] {
            if (!Application::shared) return;
            std::vector<int64_t> closing;
            for (const auto& window : Application::shared->windows)
                for (const auto& tab : window->tabs)
                    if (std::ranges::find(ended, mcpx::tabName(*tab)) != ended.end()) closing.push_back(tab->id);
            for (const auto id : closing)
                for (const auto& window : Application::shared->windows)
                    if (auto* tab = window->findTab(id); tab && !window->closing) {
                        window->close(tab);
                        break;
                    }
        });
    });
}

McpService::~McpService()
{
    if (m_timer) KillTimer(nullptr, m_timer);
    if (m_http) m_http->Stop();
    Clients::Shared().SetListeners({}, {});
}

uint16_t McpService::port() const
{
    const int port = m_app.profile.mcpPort;
    return port > 0 && port < 65536 ? uint16_t(port) : 7790;
}

void McpService::newToken()
{
    unsigned char bytes[32];
    if (RAND_bytes(bytes, sizeof(bytes)) != 1) return;
    std::string token;
    for (const auto byte : bytes) {
        token += "0123456789abcdef"[byte >> 4];
        token += "0123456789abcdef"[byte & 15];
    }
    m_app.profile.mcpToken = token;
    m_app.schedule();
    if (running()) apply();
}

// On a server thread, for a new client: whether it may go on.
bool McpService::ask(const mcp::Caller& caller)
{
    try {
        const auto answer = mcpx::onMainWait([caller](auto reply, auto fail) {
            if (caller.gone && caller.gone()) return fail("The client is gone.");
            auto* window = mcpx::frontWindow();
            if (!window) return fail("There is no window to ask in.");
            if (IsIconic(window->hwnd)) ShowWindow(window->hwnd, SW_RESTORE);
            SetForegroundWindow(window->hwnd);
            const auto approval = question(window->hwnd, caller);
            Clients::Shared().Approve(caller.session, approval, mcp::SteadySeconds());
            if (auto* app = Application::shared; app && approval == Approval::Always) {
                app->profile.mcpApprovedClients.insert(Clients::ClientKey(caller));
                app->schedule();
                refreshPreferences();
            }
            reply(approval != Approval::Denied && approval != Approval::None);
        }, 120000);
        return answer.is_boolean() && answer.get<bool>();
    } catch (const std::exception&) {
        return false;
    }
}

// The server's error, which ends with Windows' own words: in the system's code
// page, not UTF-8.
static std::wstring systemText(const std::string& text)
{
    std::wstring result(text.size(), L'\0');
    result.resize(size_t(std::max(0, MultiByteToWideChar(CP_ACP, 0, text.data(), int(text.size()), result.data(), int(result.size())))));
    return result;
}

void McpService::apply()
{
    auto& profile = m_app.profile;
    if (m_http) {
        m_http->Stop();
        m_http.reset();
    }
    m_error.clear();
    if (profile.mcpEnabled) {
        if (profile.mcpToken.empty()) {
            // The first time. A profile from before there was a question has
            // it turned off, for servers that ran then: none did here.
            profile.mcpAskClients = true;
            newToken();
        }
        if (!m_server) {
            m_server = std::make_shared<mcp::Server>("summit-windows", utf8(SUMMIT_WVERSION),
                "Summit (Windows) from the inside: tabs lists windows and tabs (\"WINDOW.TAB\" names them for the other tools); "
                "snapshot lists a page's links, buttons and fields with refs for click, type_text and select_option; evaluate "
                "runs JavaScript; screenshot shows a page; processes, threads, cpu and memory cover Summit and its engine.");
            addTools(*m_server);
        }
        mcp::HttpOptions options;
        options.address = profile.mcpLocalOnly ? "127.0.0.1" : "0.0.0.0";
        options.port = port();
        options.token = profile.mcpToken;
        Clients::Shared().SetAlwaysApproved(profile.mcpApprovedClients);
        options.askLocalClients = true;
        if (profile.mcpAskClients) options.approve = [](const mcp::Caller& caller) { return ask(caller); };
        m_http = std::make_unique<mcp::HttpServer>(m_server, options);
        m_error = m_http->Start();
        if (!m_error.empty()) m_http.reset();
    }
    controlChanged();
    refreshPreferences();
}

std::wstring McpService::status() const
{
    if (!m_app.profile.mcpEnabled) return L"Off.";
    if (!running()) return m_error.empty() ? L"Not running." : L"Could not start: " + systemText(m_error) + L".";
    auto text = std::wstring(m_app.profile.mcpLocalOnly ? L"Listening on 127.0.0.1, port " : L"Listening on every network, port ")
        + std::to_wstring(m_http->BoundPort()) + L". " + std::to_wstring(m_server->ToolCount()) + L" tools, " + std::to_wstring(m_http->RequestCount()) + L" requests";
    if (const auto peer = m_http->LastPeer(); !peer.empty()) text += L", the last from " + wide(peer);
    return text + L".";
}

std::wstring McpService::clientConfiguration() const
{
    wchar_t name[256] {};
    DWORD size = DWORD(std::size(name));
    std::string host = "127.0.0.1";
    if (!m_app.profile.mcpLocalOnly && GetComputerNameExW(ComputerNameDnsHostname, name, &size)) host = utf8(name);
    const auto url = "http://" + host + ":" + std::to_string(port()) + "/mcp";
    const auto bearer = "Bearer " + m_app.profile.mcpToken;
    const mcp::Json entry { { "mcpServers", { { "summit", { { "type", "http" }, { "url", url }, { "headers", { { "Authorization", bearer } } } } } } } };
    return wide(entry.dump(2) + "\n\nclaude mcp add --transport http summit " + url + " --header \"Authorization: " + bearer + "\"\n");
}

std::wstring McpService::description(const Window& window) const
{
    if (!running() || !mcpx::reachable(window)) return {};
    const auto activity = Clients::Shared().Active(mcp::SteadySeconds());
    if (!activity) return {};
    return wide(clientName(activity.client)) + L" is using Summit through its debugging server. Click for its settings.";
}

std::optional<McpService::Control> McpService::control(const Tab& tab) const
{
    if (!m_http) return {};
    auto& clients = Clients::Shared();
    const auto name = mcpx::tabName(tab);
    Control control;
    if (clients.AgentTab(name, &control.session)) {
        control.agentTab = true;
        if (const auto caller = clients.Find(control.session)) control.client = caller->client;
    }
    for (const auto& driven : clients.DrivenTabs(mcp::SteadySeconds()))
        if (driven.tab == name) {
            control.session = driven.session;
            control.client = driven.client;
        }
    if (control.session.empty()) return {};
    control.client = clientName(control.client);
    return control;
}

void McpService::stop(const Tab& tab)
{
    if (const auto held = control(tab)) Clients::Shared().End(held->session, true);
}

void McpService::controlChanged()
{
    bool later = false;
    for (const auto& window : m_app.windows) later |= !window->remoteChanged();
    // The pages a client acts in stay awake, and drawn under other windows
    // such as its terminal (Freezing.cpp).
    if (running() || m_kept) {
        m_kept = running();
        m_app.updateFreezing();
        for (const auto& window : m_app.windows)
            if (window->covered && !window->closing) m_app.updateCoverage(*window);
    }
    // What a client did counts for a while: look again when that is over.
    const auto now = mcp::SteadySeconds();
    auto lapse = Clients::Shared().Active(now).seconds;
    for (const auto& driven : Clients::Shared().DrivenTabs(now)) {
        const auto left = std::max<int64_t>(1, driven.when + Clients::kDrivingSeconds - now);
        lapse = lapse ? std::min(lapse, left) : left;
    }
    if (m_timer) KillTimer(nullptr, std::exchange(m_timer, 0));
    if (!later && lapse <= 0) return;
    m_timer = SetTimer(nullptr, 0, later ? 500 : UINT(lapse * 1000), [](HWND, UINT, UINT_PTR timer, DWORD) {
        KillTimer(nullptr, timer);
        auto* app = Application::shared;
        if (!app || !app->mcp || app->mcp->m_timer != timer) return;
        app->mcp->m_timer = 0;
        app->mcp->controlChanged();
    });
}

// ---- The window ----

// The texts for the robot and the Stop button; layout() keeps them.
std::pair<std::wstring, std::wstring> Window::remoteTexts() const
{
    if (!app.mcp || closing) return {};
    std::wstring stop;
    if (const auto control = tab() ? app.mcp->control(*tab()) : std::nullopt)
        stop = L"Stop " + wide(control->client) + (control->agentTab ? L", which opened this tab. Its tabs close" : L", which acts in this tab");
    return { app.mcp->description(*this), std::move(stop) };
}

// False when the toolbar has to wait: moving the address field would close the
// list of suggestions under it.
bool Window::remoteChanged()
{
    if (closing || !hwnd || !app.mcp) return true;
    std::vector<int64_t> marked;
    for (const auto& item : tabs)
        if (app.mcp->control(*item)) marked.push_back(item->id);
    if (marked != remoteTabs) {
        remoteTabs = std::move(marked);
        invalidate();
    }
    const auto [tip, stop] = remoteTexts();
    if (tip == remoteTip && stop == agentTip) return true;
    if (palette && palette->visible()) return false;
    const bool starts = remoteTip.empty() && !tip.empty();
    layout();
    invalidate();
    if (starts) announce(tip);
    return true;
}
}
