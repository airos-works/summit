// Summit for GNOME: MCP clients in the window (#648, docs/mcp.md "Agent
// browsing"): the robot's tooltip names the client in control of the
// selected tab, with Stop; tabs a client controls have an orange dot
// (updateTabPage); a new client is asked about before it acts.
#include "BrowserWindow.h"

#include <string>

using summit::desktop::Browser;

namespace summit::gnome {

namespace {
Browser& browser()
{
    return Browser::shared();
}
}

void BrowserWindow::remoteControlChanged()
{
    auto& mcp = browser().mcp();
    const auto description = mcp.remoteControlDescription(*fModel);
    // The tabs whose dot changes.
    std::map<uint64_t, std::string> controlled;
    for (const auto& tab : fModel->tabs())
        if (const auto control = mcp.control(*fModel, *tab))
            controlled[tab->id()] = control->session + "\n" + control->client;
    if (controlled != fControlledTabs) {
        std::swap(controlled, fControlledTabs);
        for (const auto& tab : fModel->tabs())
            if (controlled.contains(tab->id()) != fControlledTabs.contains(tab->id()))
                updateTabPage(*tab);
    }
    auto* tab = selectedTab();
    const auto control = tab ? mcp.control(*fModel, *tab) : std::nullopt;
    fAgentSession = control ? control->session : std::string();
    gtk_widget_set_visible(fStopAgent, control.has_value());
    std::string tip = description;
    if (control)
        tip = control->client + " is acting in this tab through Summit's MCP server. Stop ends its session"
            + (control->agentTab ? " and closes its tabs." : ".");
    // Not for a client's own tab while the client is idle: only Stop then.
    const bool visible = !description.empty();
    auto* field = fAppTitle ? fAppTitle : fAddress;
    if (visible)
        gtk_widget_add_css_class(field, "remote-control");
    else
        gtk_widget_remove_css_class(field, "remote-control");
    gtk_widget_set_visible(fRemoteControl, visible);
    gtk_widget_set_tooltip_text(fRemoteControl, tip.c_str());
    gtk_accessible_update_property(GTK_ACCESSIBLE(fRemoteControl), GTK_ACCESSIBLE_PROPERTY_LABEL, tip.c_str(), -1);
    gtk_widget_set_tooltip_text(fStopAgent, tip.c_str());
}

void BrowserWindow::askMcpClient(const std::string& client, const std::string& address,
    std::function<void(summit::mcp::Approval)> answer)
{
    const bool local = summit::mcp::LocalAddress(address);
    const std::string body = "“" + client + "” connected to Summit's MCP server " + (local ? "from this computer" : "from " + address)
        + " and wants to read pages and act in them: open tabs, click, type and run scripts.";
    auto* dialog = adw_alert_dialog_new(("Allow " + client + " to Control Summit?").c_str(), body.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "deny", "_Deny", "once", "Allow _Once", "minutes", "Allow for _30 Minutes",
        "always", "_Always Allow", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "deny", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "deny");
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "deny");
    auto* callback = new std::function<void(summit::mcp::Approval)>(std::move(answer));
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
        auto& answer = *static_cast<std::function<void(summit::mcp::Approval)>*>(data);
        if (!answer)
            return;
        auto once = std::move(answer);
        answer = nullptr;
        const std::string chosen = response ? response : "";
        once(chosen == "once" ? summit::mcp::Approval::Once
                : chosen == "minutes" ? summit::mcp::Approval::ThirtyMinutes
                : chosen == "always" ? summit::mcp::Approval::Always
                                     : summit::mcp::Approval::Denied);
    }), callback, [](gpointer data, GClosure*) {
        // Closed without an answer: denied.
        auto* answer = static_cast<std::function<void(summit::mcp::Approval)>*>(data);
        if (*answer)
            (*answer)(summit::mcp::Approval::Denied);
        delete answer;
    }, GConnectFlags(0));
    present();
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
    // The request gives up after two minutes (Mcp.cpp): the question goes
    // with it, so a late answer cannot allow a client that was denied.
    auto* weak = g_new0(GWeakRef, 1);
    g_weak_ref_init(weak, dialog);
    g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, 115, [](gpointer data) -> gboolean {
        if (auto* dialog = g_weak_ref_get(static_cast<GWeakRef*>(data))) {
            adw_dialog_force_close(ADW_DIALOG(dialog));
            g_object_unref(dialog);
        }
        return G_SOURCE_REMOVE;
    }, weak, [](gpointer data) {
        g_weak_ref_clear(static_cast<GWeakRef*>(data));
        g_free(data);
    });
}

void BrowserWindow::showFirstRun(bool first)
{
    present();
    ShowFirstRun(GTK_WINDOW(fWindow), fModel, first);
}

} // namespace summit::gnome
