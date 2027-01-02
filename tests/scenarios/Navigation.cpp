#include "Scenario.h"
#include "core/DownloadText.h"
#include "core/LinkRouting.h"
#include "core/LoadError.h"

namespace {
using namespace summit;
using namespace summit::routing;
const std::string url = "https://shop.example.org:8443/Cart?a=2#total";

Rules Shopping()
{
    Rule rule;
    rule.text = "example.org";
    rule.target = Target::Window;
    rule.container = "Shopping";
    Rules rules;
    rules.rules.push_back(rule);
    rules.fallback.target = Target::SmallWindow;
    return rules;
}

SCENARIO(route_named_destination)
{
    auto rules = Shopping();
    rules.rules[0].profile = "Work";
    rules.rules[0].space = "Orders";
    const auto restored = FromJson(ToJson(rules));
    const auto choice = Route(restored, {url});
    REQUIRE(choice.profile == "Work" && choice.container == "Shopping" && choice.space == "Orders");
    const auto text = Explain(restored, {url});
    for (auto name : {"Work", "Shopping", "Orders"}) REQUIRE(text.find(name) != std::string::npos);
}

SCENARIO(route_page_opt_in)
{
    auto rules = Shopping();
    const Link inPage{url, "", false};
    REQUIRE(Route(rules, inPage).target == Target::Default);
    rules.rules[0].pages = true;
    REQUIRE(Route(rules, inPage).target == Target::Window);
}

SCENARIO(route_app_precedence)
{
    auto rules = Shopping();
    Rule mail;
    mail.match = Match::Any;
    mail.source = " Mail.APP ";
    mail.target = Target::PrivateWindow;
    rules.rules.insert(rules.rules.begin(), Cleaned(mail));
    REQUIRE(Route(rules, {url, "Mail.App"}).rule == 0);
    REQUIRE(Route(rules, {url, "Chat.App"}).rule == 1);
    REQUIRE(Explain(rules, {url, "Mail.App"}).find("private window") != std::string::npos);
}

SCENARIO(route_private_destination)
{
    auto rule = Shopping().rules.front();
    rule.space = "Group";
    rule.target = Target::PrivateWindow;
    rule = Cleaned(rule);
    REQUIRE(rule.container.empty() && rule.space.empty());
    REQUIRE(Problem(rule).empty());
}

SCENARIO(route_disabled_fallback)
{
    auto rules = Shopping();
    rules.rules[0].enabled = false;
    const auto restored = FromJson(ToJson(rules));
    REQUIRE(Route(restored, {url}).rule == -1);
    REQUIRE(Explain(restored, {url}).find("small window") != std::string::npos);
    REQUIRE(Route(restored, {"summit:history"}).target == Target::Default);
}

SCENARIO(route_domain_boundary)
{
    auto rules = Shopping();
    REQUIRE(Route(rules, {"https://notexample.org/"}).target == Target::SmallWindow);
    REQUIRE(Route(rules, {"https://a.b.example.org/"}).target == Target::Window);
    REQUIRE(Route(rules, {"https://example.org.net/"}).target == Target::SmallWindow);
}

SCENARIO(route_pattern_case)
{
    Rule rule;
    rule.match = Match::Pattern;
    rule.text = "https://WWW.EXAMPLE.ORG/Cart/*";
    rule = Cleaned(rule);
    REQUIRE(rule.text == "example.org/Cart/*");
    REQUIRE(Matches(rule, {"https://example.org/Cart/items"}));
    REQUIRE(!Matches(rule, {"https://example.org/cart/items"}));
}

SCENARIO(route_editor_empty_match)
{
    Rule rule;
    rule.match = Match::Contains;
    rule.text = "?#/*";
    REQUIRE(!Problem(rule).empty());
    rule.text = "https://EXAMPLE.ORG/sale";
    REQUIRE(Problem(rule).empty() && Cleaned(rule).text == "example.org/sale");
    rule.text = std::string(kMaxText + 1, 'x');
    REQUIRE(!Problem(rule).empty());
}

SCENARIO(rewrite_preserves_navigation)
{
    auto rules = Shopping();
    rules.rewrites = {{true, "shop.example.org", "store.example.net"}};
    const auto changed = Rewrite(rules, url);
    REQUIRE(changed == "https://store.example.net:8443/Cart?a=2#total");
    REQUIRE(Explain(rules, {url}).find(*changed) != std::string::npos);
    REQUIRE(!Rewrite(rules, *changed));
}

SCENARIO(rewrite_chain_disabled)
{
    Rules rules;
    rules.rewrites = {{true, "shop.example.org", "a.org"}, {true, "a.org", "b.org"}};
    REQUIRE(!Rewrite(rules, url));
    rules.rewrites[1].enabled = false;
    REQUIRE(Rewrite(FromJson(ToJson(rules)), url) == "https://a.org:8443/Cart?a=2#total");
}

SCENARIO(rewrite_host_editor)
{
    auto rewrite = Cleaned(HostRewrite{true, " https://SHOP.example.org/shop ", "http://M.example.org/?home"});
    REQUIRE(rewrite.from == "shop.example.org" && rewrite.to == "m.example.org");
    REQUIRE(Problem(rewrite).empty());
    rewrite.to = rewrite.from;
    REQUIRE(!Problem(rewrite).empty());
}

LoadFailureText Error(LoadFailure failure, std::string detail = {})
{
    return DescribeLoadFailure(failure, url, detail);
}

SCENARIO(error_host_display)
{
    REQUIRE(LoadFailureHost("https://reader@example.org:81/news?q=x") == "example.org");
    REQUIRE(LoadFailureHost("https://[2001:db8::1]:443/path") == "2001:db8::1");
    REQUIRE(LoadFailureHost("about:blank") == "about:blank");
}

SCENARIO(error_refused_or_reset)
{
    const auto refused = Error(ClassifyLoadFailure("CurlErrorDomain", 7));
    const auto reset = Error(ClassifyLoadFailure("CurlErrorDomain", 18));
    REQUIRE(refused.title.find("shop.example.org") != std::string::npos);
    REQUIRE(refused.explanation.find("refused") != std::string::npos);
    REQUIRE(reset.explanation.find("broken off") != std::string::npos);
}

SCENARIO(error_timeout_not_offline)
{
    auto slow = Error(ClassifyLoadFailure("CurlErrorDomain", 28));
    REQUIRE(slow.title.find("too long") != std::string::npos);
    auto offline = Error(LoadFailure::Offline);
    REQUIRE(offline.title.find("offline") != std::string::npos);
    REQUIRE(offline.explanation.find("again") != std::string::npos);
}

SCENARIO(error_proxy_resolution)
{
    auto missing = ClassifyLoadFailure("CurlErrorDomain", 6);
    REQUIRE(LoadFailureThrough("socks5://proxy:80", missing) == LoadFailure::HostNotFound);
    auto remote = LoadFailureThrough("socks5h://proxy:80", missing);
    REQUIRE(remote == LoadFailure::Proxy && Error(remote).title.find("proxy") != std::string::npos);
}

SCENARIO(error_proxy_refusal)
{
    auto answered = ClassifyLoadFailure("SummitProxyRefusal", 407);
    REQUIRE(LoadFailureThrough("https://proxy.test", answered) == LoadFailure::ByProxy);
    REQUIRE(Error(answered).explanation.find("proxy") != std::string::npos);
    REQUIRE(!IsConnectionFailure("SummitProxyRefusal", 407) && IsConnectionFailure("SummitProxyRefusal", 503));
}

SCENARIO(error_secure_dns_detail)
{
    auto failure = ClassifyLoadFailure("SummitSecureDNS", 0);
    const auto page = Error(failure, "Secure DNS is unavailable: provider offline");
    REQUIRE(page.explanation.ends_with("(provider offline)"));
    REQUIRE(page.explanation.find(page.title) == std::string::npos);
}

SCENARIO(error_network_paused)
{
    auto failure = ClassifyLoadFailure("SummitNetworkLock", 0);
    REQUIRE(Error(failure, "Waiting for network").explanation == "Waiting for network");
    REQUIRE(!Error(failure).explanation.empty());
    REQUIRE(IsConnectionFailure("SummitNetworkLock", 0));
}

SCENARIO(error_proxy_script)
{
    const auto page = Error(ClassifyLoadFailure("SummitProxyScript", 1));
    REQUIRE(page.title.find("proxy script") != std::string::npos);
    REQUIRE(page.explanation.find("shop.example.org") != std::string::npos);
    REQUIRE(page.explanation.find("/Cart") == std::string::npos);
}

SCENARIO(error_media_handoff)
{
    for (auto domain : {"WebKitMediaError", "WebKitPluginError", "WebKitErrorDomain"}) {
        REQUIRE(IsMediaTakeover(domain, 204));
        REQUIRE(ClassifyLoadFailure(domain, 204) == LoadFailure::None);
    }
    REQUIRE(!IsMediaTakeover("CurlErrorDomain", 204));
}

SCENARIO(error_secure_detail)
{
    auto failure = ClassifyLoadFailure("CurlErrorDomain", 60);
    REQUIRE(Error(failure, "expired").explanation.ends_with("(expired)"));
    REQUIRE(!Error(failure).explanation.ends_with("()"));
    REQUIRE(!IsConnectionFailure("CurlErrorDomain", 60));
}

SCENARIO(error_unknown_backend)
{
    const auto failure = ClassifyLoadFailure("NewBackend", 28);
    REQUIRE(failure == LoadFailure::Other);
    REQUIRE(Error(failure, "File unavailable").explanation == "File unavailable");
    REQUIRE(!Error(failure).explanation.empty());
}

DownloadStatus Transfer()
{
    DownloadStatus status;
    status.expected = 8192;
    status.received = 4096;
    status.rate = 1024;
    return status;
}

SCENARIO(download_unknown_total)
{
    auto status = Transfer();
    status.expected = -1;
    const auto text = DownloadStatusText(status);
    REQUIRE(text.find("/s") != std::string::npos && text.find("left") == std::string::npos);
    REQUIRE(DownloadFraction(status.received, status.expected) < 0);
}

SCENARIO(download_corrected_total)
{
    auto status = Transfer();
    status.expected = 2000;
    REQUIRE(DownloadFraction(status.received, status.expected) == 1);
    REQUIRE(DownloadStatusText(status).starts_with(FormatByteSize(status.received)));
    REQUIRE(DownloadStatusText(status).find("left") == std::string::npos);
}

SCENARIO(download_lost_connection)
{
    auto status = Transfer();
    status.state = DownloadStatus::State::Failed;
    status.reconnecting = true;
    status.error = "timeout";
    REQUIRE(DownloadStatusText(status).find("reconnecting") != std::string::npos);
    status.reconnecting = false;
    REQUIRE(DownloadStatusText(status).starts_with("Failed at ") && DownloadStatusText(status).ends_with("timeout"));
}

SCENARIO(download_resume_unsupported)
{
    auto status = Transfer();
    status.state = DownloadStatus::State::Paused;
    status.interrupted = true;
    status.resumable = false;
    REQUIRE(DownloadStatusText(status).ends_with("will start over"));
    status.received = 0;
    REQUIRE(DownloadStatusText(status) == "Interrupted");
}

SCENARIO(download_restart_progress)
{
    DownloadStatus status;
    status.restarted = true;
    const auto starting = DownloadStatusText(status);
    status.received = 2048;
    const auto progress = DownloadStatusText(status);
    REQUIRE(starting.starts_with("Starting over") && progress.starts_with("Starting over"));
    REQUIRE(progress.ends_with(FormatByteSize(2048)));
}

SCENARIO(download_completed_file_moved)
{
    auto status = Transfer();
    status.state = DownloadStatus::State::Succeeded;
    status.host = "downloads.example.org";
    REQUIRE(DownloadStatusText(status).ends_with(status.host));
    status.missing = true;
    REQUIRE(DownloadStatusText(status).find("missing") != std::string::npos);
    REQUIRE(DownloadStatusText(status).find(status.host) == std::string::npos);
}

SCENARIO(download_retry_budget)
{
    double elapsed = 0;
    for (unsigned i = 0; i < 7; ++i) {
        REQUIRE(DownloadRetryDelay(i) > 0);
        elapsed += DownloadRetryDelay(i);
    }
    REQUIRE(elapsed == 322 && DownloadRetryDelay(7) < 0);
    REQUIRE(IsConnectionFailure("CurlErrorDomain", 95) && IsConnectionFailure("CurlErrorDomain", 96));
}
}
