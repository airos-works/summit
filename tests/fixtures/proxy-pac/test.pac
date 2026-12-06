// #352 test: example.com, *.example.org and (when every PAC helper answers as
// expected) info.cern.ch go through the logging proxy; everything else direct.
// Serve it and the proxy from the test machine: python3 -m http.server 8928;
// python3 proxy-log.py 8929. PROXY_HOST is replaced by the machine's address.
function FindProxyForURL(url, host) {
    var proxy = "PROXY PROXY_HOST:8929; DIRECT";
    if (dnsDomainIs(host, "example.com") || shExpMatch(host, "*.example.org"))
        return proxy;
    if (host == "info.cern.ch"
        && url.indexOf("/hypertext") < 0
        && !isPlainHostName(host) && dnsDomainLevels(host) == 2
        && localHostOrDomainIs("www", "www.example.net")
        && isValidIpAddress(myIpAddress()) && isResolvable(host)
        && isInNet("10.1.2.3", "10.0.0.0", "255.0.0.0") && !isInNet("11.1.2.3", "10.0.0.0", "255.0.0.0")
        && weekdayRange("SUN", "SAT") && dateRange("JAN", "DEC") && timeRange(0, 0, 0, 23, 59, 59))
        return proxy;
    return "DIRECT";
}
