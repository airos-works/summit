#include "common/DesktopProxy.h"
#include <iostream>

using namespace summit::desktop;

static int gFailures;
static void Expect(bool right, const std::string& what)
{
    if (!right) { ++gFailures; std::cerr << "FAILED: " << what << '\n'; }
}

int main()
{
    const auto environment = [](const std::string& name) { return name == "HTTPS_PROXY" ? std::string("http://10.0.0.1:3128/") : std::string(); };
    const auto read = [&](const std::string& lines) { return KdeProxy({ "[Other]\nProxyType=0\n[Proxy Settings]\n" + lines + "[Next]\nProxyType=3\n" }, environment); };
    // SOCKS alone, with and without the empty lines of the others.
    for (const char* lines : { "ProxyType=1\nsocksProxy=socks://127.0.0.1 9101\n", "ProxyType=1\nhttpProxy=\nhttpsProxy=\nftpProxy=\nsocksProxy=socks://127.0.0.1:9101\n" }) {
        const auto proxy = read(lines);
        Expect(proxy && !proxy->unusable && proxy->http.empty() && proxy->https.empty() && proxy->socks == "socks5://127.0.0.1:9101", lines);
    }
    auto proxy = read("ProxyType=1\nhttpProxy[$e]=http://Proxy.example 8080\nhttpsProxy=proxy.example:8443\nNoProxyFor=.local, 10.0.0.0/8;a.example\nReversedException=false\n");
    Expect(proxy && proxy->http == "http://Proxy.example:8080" && proxy->https == "http://proxy.example:8443" && proxy->socks.empty(), "http and https");
    Expect(proxy && proxy->ignore == std::vector<std::string> { ".local", "10.0.0.0/8", "a.example" }, "exceptions");
    proxy = read("ProxyType=1\nhttpProxy=http://u:p@w@[::1]:81\nhttpsProxy=https://::1 82\nsocksProxy=socks4://a.example\n");
    Expect(proxy && proxy->http == "http://u:p@w@[::1]:81" && proxy->https == "https://[::1]:82" && proxy->socks == "socks4a://a.example:1080", "addresses, a password, a port of its own");
    // None, a script, found automatically: the system answers.
    for (const char* lines : { "", "ProxyType=0\nsocksProxy=socks://127.0.0.1 1\n", "ProxyType=2\nProxy Config Script=http://a.example/p.pac\n", "ProxyType=3\n", "ProxyType=1\nhttpProxy=\n", "ProxyType=4\nhttpProxy=NOT_SET\n" })
        Expect(!read(lines), std::string("the system's: ") + lines);
    proxy = read("ProxyType=4\nhttpProxy=HTTP_PROXY\nhttpsProxy=https_proxy,HTTPS_PROXY\n");
    Expect(proxy && proxy->http.empty() && proxy->https == "http://10.0.0.1:3128", "from the environment");
    // What cannot be read never counts as no proxy.
    for (const char* lines : { "ProxyType=1\nhttpProxy=http://\n", "ProxyType=1\nhttpsProxy=quic://a.example 1\n", "ProxyType=1\nsocksProxy=socks://a.example 99999\n", "ProxyType=1\nsocksProxy=socks://a b c\n",
             "ProxyType=1\nsocksProxy=socks://a.example 1\nNoProxyFor=b.example\nReversedException=true\n" }) {
        proxy = read(lines);
        Expect(proxy && proxy->unusable, std::string("unusable: ") + lines);
    }
    Expect(!read("ProxyType=1\nhttpProxy=http://a.example 1\nhttpsProxy=http://a.example 1\nNoProxyFor=b.example\nReversedException=true\n"), "only for the listed sites: libproxy's");
    proxy = KdeProxy({ "[Proxy Settings]\nProxyType=1\nsocksProxy=a.example 1\n", "[Proxy Settings][$i]\nsocksProxy=b.example 2\n" }, environment);
    Expect(proxy && proxy->socks == "socks5://b.example:2", "the person's own file goes before the system's");
    using Kind = DesktopProxySetting::Kind;
    const auto whole = [&](const char* lines) { return KdeProxySetting({ std::string("[Proxy Settings]\n") + lines }, environment); };
    Expect(whole("").kind == Kind::None && whole("ProxyType=0\n").kind == Kind::None && whole("ProxyType=1\nhttpProxy=\n").kind == Kind::None, "no proxy");
    Expect(whole("ProxyType=2\nProxy Config Script=http://a.example/p.pac\n").script == "http://a.example/p.pac", "a script");
    Expect(whole("ProxyType=2\n").kind == Kind::Script && !whole("ProxyType=2\n").script.empty(), "a script without an address is not no proxy");
    Expect(whole("ProxyType=3\n").kind == Kind::Find, "a script is looked for");
    Expect(whole("ProxyType=1\nsocksProxy=socks://a.example 1\n").kind == Kind::Servers, "servers");
    Expect(whole("ProxyType=1\nhttpProxy=http://a.example 1\nhttpsProxy=http://a.example 1\nNoProxyFor=b.example\nReversedException=true\n").kind == Kind::Unknown, "only for the listed sites");
    if (!gFailures) std::cout << "passed\n";
    return gFailures;
}
