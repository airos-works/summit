#include "core/WebAppManifest.h"
#include <cstdlib>
#include <iostream>

int main()
{
    using namespace summit;
    unsigned checks = 0;
    auto check = [&](bool value, const std::string& label) {
        ++checks;
        if (!value) { std::cerr << "FAIL: " << label << '\n'; std::exit(1); }
    };
    check(ResolveURL("https://a.example/app/page.html", "manifest.json") == "https://a.example/app/manifest.json", "relative");
    check(ResolveURL("https://a.example/app/page.html", "/start?x=1") == "https://a.example/start?x=1", "root relative");
    check(ResolveURL("https://a.example/app/sub/page.html", "../icons/a.png") == "https://a.example/app/icons/a.png", "dot dot");
    check(ResolveURL("https://a.example/app/", "./") == "https://a.example/app/", "dot");
    check(ResolveURL("https://a.example/app/", "//cdn.example/i.png") == "https://cdn.example/i.png", "scheme relative");
    check(ResolveURL("https://a.example/app/", "https://b.example/x") == "https://b.example/x", "absolute");
    check(ResolveURL("https://a.example", "icon.png") == "https://a.example/icon.png", "origin base");
    const std::string story = "https://a.example/a/b/post?id=42#intro";
    check(ResolveURL(story, "#comments") == "https://a.example/a/b/post?id=42#comments", "fragment keeps query");
    check(ResolveURL(story, "") == "https://a.example/a/b/post?id=42", "empty link drops fragment");
    check(ResolveURL(story, "?new") == "https://a.example/a/b/post?new", "replace query");
    check(ResolveURL("https://a.example?q=/other/file", "icon") == "https://a.example/icon", "slash in query");
    check(ResolveURL(story, ".") == "https://a.example/a/b/", "current directory");
    check(ResolveURL(story, "..?q=/../#x") == "https://a.example/a/?q=/../#x", "parent keeps slash and suffix");
    check(ResolveURL(story, "/one/%2e%2E/two/.") == "https://a.example/two/", "root and encoded dots");
    check(ResolveURL(story, "%2e./.%2E/../x//%2f") == "https://a.example/x//%2f", "root limit and empty segment");
    check(ResolveURL(story, "//cdn.example/a/../i") == "https://cdn.example/i", "scheme relative path");
    check(ResolveURL(story, "data:text/plain,a/../b") == "data:text/plain,a/../b", "opaque URL");
    check(ResolveURL(story, "café x?q='a'#β") == "https://a.example/a/b/caf%C3%A9%20x?q=%27a%27#%CE%B2", "web escapes");
    check(ResolveURL(story, R"(\\cdn.example\i.png)") == "https://cdn.example/i.png", "web slashes");
    check(ResolveURL(story, "https:next") == "https://a.example/a/b/next", "same scheme relative");
    check(ResolveURL(story, "//CDN.example:443/a") == "https://cdn.example/a", "canonical host and port");
    check(ResolveURL(story, "HTTP://b.example") == "http://b.example/", "absolute host");
    check(ResolveURL(story, "webkit-extension://id/file") == "webkit-extension://id/file", "extension URL");
    check(ResolveURL(story, "///") == "", "no host");
    check(PlanWebApp(R"({"url":"https://a.example/app/nested/home","manifest":{"scope":"/app/?x#y"}})").scope
        == "https://a.example/app/", "scope excludes query and fragment");
    auto root = PlanWebApp(R"({"url":"https://a.example?next=/app"})");
    check(root.scope == "https://a.example/" && root.name == "a.example", "origin with no path");
    check(InWebAppScope(root.scope, root.startURL), "root page belongs to app");
    check(!InWebAppScope(root.scope, "https://b.example/"), "default scope stays on site");
    check(!InWebAppScope("https://a.example", "https://a.example.org/"), "authority boundary");
    auto scoped = PlanWebApp(R"({"url":"https://a.example/app/","manifest":{"start_url":"https://a.example/app/../home","scope":"/app/"}})");
    check(scoped.startURL == "https://a.example/home" && scoped.scope == "https://a.example/", "compare normalized paths");

    // A manifest with a name, start address, scope and icons.
    auto plan = PlanWebApp(R"({"url":"https://ha.example/lovelace/0","manifestURL":"https://ha.example/manifest.json",
        "manifest":{"name":"Home Assistant","short_name":"HA","start_url":"/?homescreen=1","scope":"/","display":"standalone",
        "icons":[{"src":"/static/icons/favicon-192x192.png","sizes":"192x192","type":"image/png"},
                 {"src":"/static/icons/favicon-1024x1024.png","sizes":"1024x1024","type":"image/png"},
                 {"src":"/static/icons/mask.svg","sizes":"any","type":"image/svg+xml"}]},
        "icons":[],"title":"Overview – Home Assistant","appName":""})");
    check(plan.name == "Home Assistant", "manifest name");
    check(plan.startURL == "https://ha.example/?homescreen=1", "start url");
    check(plan.scope == "https://ha.example/", "scope");
    check(plan.iconURL == "https://ha.example/static/icons/favicon-192x192.png", "icon of at least 64 px, smallest");
    check(plan.display == "standalone", "display");
    check(InWebAppScope(plan.scope, "https://ha.example/config"), "in scope");
    check(!InWebAppScope(plan.scope, "https://other.example/"), "out of scope");

    // No manifest: the title, the page, its directory and the page's icon.
    plan = PlanWebApp(R"({"url":"https://mail.example/inbox/today","manifest":null,"manifestURL":"",
        "icons":[{"src":"https://mail.example/favicon.ico","sizes":"","type":""}],"title":"Inbox","appName":"Mail"})");
    check(plan.name == "Mail", "application-name");
    check(plan.startURL == "https://mail.example/inbox/today", "page as start");
    check(plan.scope == "https://mail.example/inbox/", "page directory as scope");
    check(plan.iconURL == "https://mail.example/favicon.ico", "page icon");
    auto vector = PlanWebApp(R"({"url":"https://a.example/app/","manifest":{"icons":[{"src":"icon.svg","sizes":"any"}]}})");
    check(vector.iconURL == "https://a.example/app/icon.svg", "SVG-only manifest");
    vector = PlanWebApp(R"({"url":"https://a.example/","icons":[{"src":"/logo","type":"image/svg+xml","sizes":"any"}]})");
    check(vector.iconURL == "https://a.example/logo", "SVG page fallback");
    vector = PlanWebApp(R"({"url":"https://a.example/","manifest":{"icons":[{"src":"logo.SVG#app","sizes":"64x64"}]},
        "icons":[{"src":"small.png","sizes":"32x32"}]})");
    check(vector.iconURL == "https://a.example/small.png", "prefer page raster before manifest SVG");
    vector = PlanWebApp(R"({"url":"https://a.example/","icons":[{"src":"mask.svg","purpose":"monochrome"}]})");
    check(vector.iconURL.empty(), "monochrome stays excluded");

    // A start address on another site is not accepted.
    plan = PlanWebApp(R"({"url":"https://x.example/","manifestURL":"https://x.example/m.json",
        "manifest":{"short_name":"X","start_url":"https://evil.example/"},"icons":[],"title":""})");
    check(plan.name == "X" && plan.startURL == "https://x.example/", "foreign start ignored");
    check(PlanWebApp(R"({"url":"file:///boot/home/a.html","manifest":null})").name.empty(), "not a web page");
    check(PlanWebApp("not json").name.empty(), "bad json");

    check(LauncherName("A/B: C") == "A-B- C", "launcher name");
    check(LauncherName("   ") == "Web App", "empty launcher name");
    check(LauncherName(std::string(80, 'x')).size() == 64, "long launcher name");
    std::cout << checks << " web app checks passed\n";
}
