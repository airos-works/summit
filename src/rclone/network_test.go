package main

import (
	"bufio"
	"bytes"
	"context"
	"crypto/tls"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"os"
	"os/exec"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/rclone/rclone/fs"
)

// The helper as Summit starts it: the environment's proxy is read once in a
// process, so each case has one of its own.
func TestMain(m *testing.M) {
	if os.Getenv("SUMMIT_TEST_HELPER") == "1" {
		fs.GetConfig(context.Background()).InsecureSkipVerify = true
		fs.GetConfig(context.Background()).LowLevelRetries = 1
		dnsTLS = &tls.Config{InsecureSkipVerify: true}
		serve(context.Background(), os.Stdin, os.Stdout)
		return
	}
	os.Exit(m.Run())
}

func runHelper(t *testing.T, env []string, requests ...request) ([]response, string) {
	t.Helper()
	var in, out, problems bytes.Buffer
	for _, r := range requests {
		if err := json.NewEncoder(&in).Encode(r); err != nil {
			t.Fatal(err)
		}
	}
	ctx, cancel := context.WithTimeout(t.Context(), 60*time.Second)
	defer cancel()
	c := exec.CommandContext(ctx, os.Args[0])
	c.Env = append(append(os.Environ(), "SUMMIT_TEST_HELPER=1"), env...)
	c.Stdin, c.Stdout, c.Stderr = &in, &out, &problems
	if err := c.Run(); err != nil {
		t.Fatal(err, problems.String())
	}
	text := out.String() + problems.String()
	var replies []response
	for d := json.NewDecoder(&out); ; {
		var r response
		if d.Decode(&r) != nil {
			return replies, text
		}
		replies = append(replies, r)
	}
}

type record struct {
	sync.Mutex
	lines []string
}

func (r *record) add(line string) { r.Lock(); r.lines = append(r.lines, line); r.Unlock() }
func (r *record) String() string  { r.Lock(); defer r.Unlock(); return strings.Join(r.lines, " ") }

func listen(t *testing.T, each func(net.Conn)) string {
	l, err := net.Listen("tcp4", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { l.Close() })
	go func() {
		for {
			c, err := l.Accept()
			if err != nil {
				return
			}
			go func() { defer c.Close(); each(c) }()
		}
	}()
	return l.Addr().String()
}

func join(a io.ReadWriter, address string) {
	b, err := net.Dial("tcp", address)
	if err != nil {
		return
	}
	defer b.Close()
	go io.Copy(b, a)
	io.Copy(a, b)
}

// Sends every tunnel to target, whatever its name.
func httpProxy(t *testing.T, seen *record, target, user string) string {
	return listen(t, func(c net.Conn) {
		in := bufio.NewReader(c)
		r, err := http.ReadRequest(in)
		if err != nil {
			return
		}
		seen.add(r.Method + ":" + r.Host)
		if user != "" && r.Header.Get("Proxy-Authorization") != "Basic "+base64.StdEncoding.EncodeToString([]byte(user)) {
			io.WriteString(c, "HTTP/1.1 407 Proxy Authentication Required\r\nProxy-Authenticate: Basic realm=\"test\"\r\nContent-Length: 0\r\n\r\n")
			return
		}
		io.WriteString(c, "HTTP/1.1 200 OK\r\n\r\n")
		join(struct {
			io.Reader
			io.Writer
		}{in, c}, target)
	})
}

func socksProxy(t *testing.T, seen *record, target, user string) string {
	return listen(t, func(c net.Conn) {
		b := make([]byte, 512)
		read := func(n int) []byte { io.ReadFull(c, b[:n]); return b[:n] }
		read(int(read(2)[1]))
		if user == "" {
			c.Write([]byte{5, 0})
		} else {
			c.Write([]byte{5, 2})
			name := string(read(int(read(2)[1])))
			password := string(read(int(read(1)[0])))
			if name+":"+password != user {
				seen.add("refused")
				c.Write([]byte{1, 1})
				return
			}
			c.Write([]byte{1, 0})
		}
		kind := read(4)[3]
		host := ""
		if kind == 3 {
			host = "name:" + string(read(int(read(1)[0])))
		} else {
			host = "address:" + net.IP(read(map[byte]int{1: 4, 4: 16}[kind])).String()
		}
		read(2)
		seen.add(host)
		c.Write([]byte{5, 0, 0, 1, 0, 0, 0, 0, 0, 0})
		join(c, target)
	})
}

// An empty folder; /moved/ is on another host.
func storage(t *testing.T, seen *record) string {
	s := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		seen.add(r.Host + ":" + r.Method)
		if strings.HasPrefix(r.URL.Path, "/moved/") {
			http.Redirect(w, r, "https://other.test"+strings.TrimPrefix(r.URL.Path, "/moved"), http.StatusTemporaryRedirect)
			return
		}
		if r.Method != "PROPFIND" {
			w.WriteHeader(http.StatusCreated)
			return
		}
		w.Header().Set("Content-Type", "application/xml")
		w.WriteHeader(http.StatusMultiStatus)
		fmt.Fprintf(w, `<?xml version="1.0"?><d:multistatus xmlns:d="DAV:"><d:response><d:href>%s</d:href><d:propstat><d:prop><d:resourcetype><d:collection/></d:resourcetype></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response></d:multistatus>`, r.URL.Path)
	}))
	t.Cleanup(s.Close)
	return s.Listener.Addr().String()
}

// Only storage.test exists. A runner may retry missing.test with a DNS search suffix.
func dnsServer(t *testing.T, seen *record, status int) string {
	s := httptest.NewUnstartedServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		body, _ := io.ReadAll(r.Body)
		name, end := "", 12
		for end < len(body) && body[end] != 0 && end+int(body[end]) < len(body) {
			name += string(body[end+1:end+1+int(body[end])]) + "."
			end += 1 + int(body[end])
		}
		if end += 5; r.Method != "POST" || r.Header.Get("Content-Type") != "application/dns-message" || end > len(body) {
			t.Error("not a DNS question")
			return
		}
		name = strings.TrimSuffix(name, ".")
		seen.add(name)
		if status != http.StatusOK {
			w.WriteHeader(status)
			return
		}
		// The same question back, with one address or none.
		reply := append([]byte{body[0], body[1], 0x81, 0x80, 0, 1, 0, 0, 0, 0, 0, 0}, body[12:end]...)
		if name != "storage.test" {
			reply[3] |= 3
		} else if body[end-3] == 1 {
			reply[7] = 1
			reply = append(reply, 0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 127, 0, 0, 1)
		}
		w.Header().Set("Content-Type", "application/dns-message")
		w.Write(reply)
	}))
	s.EnableHTTP2 = true
	s.StartTLS()
	t.Cleanup(s.Close)
	return s.Listener.Addr().String()
}

func dav(address string, n *network) []request {
	return []request{{Op: "open", Provider: "webdav", Vault: strings.Repeat("c", 64), URL: address, User: "someone", Password: "for-the-storage", Network: n}, {Op: "list"}}
}

func dead(t *testing.T) string {
	l, err := net.Listen("tcp4", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer l.Close()
	return l.Addr().String()
}

func TestNetwork(t *testing.T) {
	const password = "p@ss/w:rd%41"
	for _, c := range []struct {
		name string
		url  string // PORT is the storage's
		// HTTP, SOCKS, DNS and DEAD are the servers' addresses.
		network *network
		env     []string
		fails   string
		// What the proxies, the DNS server and the storage must have seen, in
		// part; nothing at all when empty.
		http, socks, dns, storage string
	}{
		{name: "HTTP", url: "https://storage.test/dav", network: &network{Proxy: "http://HTTP"}, http: "CONNECT:storage.test:443", storage: "storage.test:PROPFIND"},
		{name: "HTTP password", url: "https://storage.test/dav", network: &network{Proxy: "http://AUTH", ProxyUser: "me", ProxyPassword: password}, http: "CONNECT:storage.test:443", storage: "storage.test:PROPFIND"},
		{name: "HTTP wrong password", url: "https://storage.test/dav", network: &network{Proxy: "http://AUTH", ProxyUser: "me", ProxyPassword: "wrong"}, fails: "proxy", http: "CONNECT:storage.test:443"},
		{name: "HTTP no password", url: "https://storage.test/dav", network: &network{Proxy: "http://AUTH"}, fails: "proxy", http: "CONNECT:storage.test:443"},
		{name: "HTTP dead", url: "https://storage.test/dav", network: &network{Proxy: "http://DEAD", DNS: "https://DNS/dns-query"}, fails: "proxy"},
		{name: "SOCKS", url: "https://storage.test/dav", network: &network{Proxy: "socks5://SOCKS", DNS: "https://DNS/dns-query"}, socks: "name:storage.test", storage: "storage.test:PROPFIND"},
		{name: "SOCKS password", url: "https://storage.test/dav", network: &network{Proxy: "socks5://SAUTH", ProxyUser: "me", ProxyPassword: password}, socks: "name:storage.test", storage: "storage.test:PROPFIND"},
		{name: "SOCKS wrong password", url: "https://storage.test/dav", network: &network{Proxy: "socks5://SAUTH", ProxyUser: "me", ProxyPassword: "wrong"}, fails: "proxy", socks: "refused"},
		{name: "SOCKS dead", url: "https://storage.test/dav", network: &network{Proxy: "socks5://DEAD"}, fails: "proxy"},
		{name: "redirect", url: "https://storage.test/moved/dav", network: &network{Proxy: "http://HTTP"}, http: "CONNECT:other.test:443", storage: "other.test:PROPFIND"},
		{name: "redirect from an exception", url: "https://storage.test:PORT/moved/dav", network: &network{Proxy: "http://HTTP", Direct: []string{"storage.test"}, DNS: "https://DNS/dns-query"},
			http: "CONNECT:other.test:443", dns: "storage.test", storage: "other.test:PROPFIND"},
		{name: "exception", url: "https://storage.test:PORT/dav", network: &network{Proxy: "http://DEAD", Direct: []string{"storage.test"}, DNS: "https://DNS/dns-query"}, dns: "storage.test", storage: "storage.test"},
		{name: "secure DNS", url: "https://storage.test:PORT/dav", network: &network{DNS: "https://DNS/dns-query"}, dns: "storage.test", storage: "storage.test"},
		{name: "secure DNS with its addresses", url: "https://storage.test:PORT/dav", network: &network{DNS: "https://nowhere.invalid:DNSPORT/dns-query", DNSAddresses: []string{"127.0.0.1"}}, dns: "storage.test", storage: "storage.test"},
		{name: "secure DNS, no such name", url: "https://missing.test:PORT/dav", network: &network{DNS: "https://DNS/dns-query"}, fails: "unavailable", dns: "missing.test"},
		// The system knows localhost.localdomain or not: it must not be asked.
		{name: "secure DNS fails", url: "https://storage.test:PORT/dav", network: &network{DNS: "https://BADDNS/dns-query"}, fails: "unavailable", dns: "storage.test"},
		{name: "secure DNS dead", url: "https://storage.test:PORT/dav", network: &network{DNS: "https://DEAD/dns-query"}, fails: "unavailable"},
		{name: "environment ignored", url: "https://storage.test:PORT/dav", network: &network{DNS: "https://DNS/dns-query"},
			env: []string{"HTTPS_PROXY=http://HTTP", "https_proxy=http://HTTP", "ALL_PROXY=http://HTTP", "all_proxy=http://HTTP"}, dns: "storage.test", storage: "storage.test"},
		{name: "environment's exceptions ignored", url: "https://storage.test/dav", network: &network{Proxy: "http://HTTP"},
			env: []string{"NO_PROXY=*", "no_proxy=*"}, http: "CONNECT:storage.test:443", storage: "storage.test"},
		{name: "as before without settings", url: "https://storage.test/dav", env: []string{"HTTPS_PROXY=http://HTTP"}, http: "CONNECT:storage.test:443", storage: "storage.test:PROPFIND"},
	} {
		t.Run(c.name, func(t *testing.T) {
			var httpSeen, socksSeen, dnsSeen, storageSeen record
			target := storage(t, &storageSeen)
			_, storagePort, _ := net.SplitHostPort(target)
			dns := dnsServer(t, &dnsSeen, http.StatusOK)
			_, dnsPort, _ := net.SplitHostPort(dns)
			fill := strings.NewReplacer("PORT", storagePort, "HTTP", httpProxy(t, &httpSeen, target, ""), "SAUTH", socksProxy(t, &socksSeen, target, "me:"+password),
				"AUTH", httpProxy(t, &httpSeen, target, "me:"+password), "SOCKS", socksProxy(t, &socksSeen, target, ""),
				"BADDNS", dnsServer(t, &dnsSeen, http.StatusInternalServerError), "DNSPORT", dnsPort, "DNS", dns, "DEAD", dead(t)).Replace
			n := c.network
			if n != nil {
				copied := *n
				copied.Proxy, copied.DNS = fill(n.Proxy), fill(n.DNS)
				n = &copied
			}
			var env []string
			for _, v := range c.env {
				name, value, _ := strings.Cut(v, "=")
				env = append(env, name+"="+fill(value))
			}
			replies, text := runHelper(t, env, dav(fill(c.url), n)...)
			if len(replies) == 0 {
				t.Fatal("no answer")
			}
			last := replies[len(replies)-1]
			if last.Error != c.fails || c.fails == "" && len(replies) != 2 {
				t.Errorf("answer %q, expected %q", last.Error, c.fails)
			}
			if c.network != nil && c.network.ProxyPassword != "" && (strings.Contains(text, c.network.ProxyPassword) || strings.Contains(text, "p%40ss")) {
				t.Error("the proxy's password is in an answer")
			}
			for _, w := range []struct {
				what, want string
				seen       *record
			}{{"HTTP proxy", c.http, &httpSeen}, {"SOCKS proxy", c.socks, &socksSeen}, {"DNS", c.dns, &dnsSeen}, {"storage", c.storage, &storageSeen}} {
				if got := w.seen.String(); w.want == "" && got != "" || !strings.Contains(got, w.want) {
					t.Errorf("%s saw %q, expected %q", w.what, got, w.want)
				}
			}
			if c.name == "redirect from an exception" && strings.Contains(httpSeen.String(), "storage.test") {
				t.Error("the exception went through the proxy")
			}
		})
	}
}

// Nothing is sent with a value that cannot be used.
func TestBadNetwork(t *testing.T) {
	for _, n := range []network{
		{Proxy: "socks4://127.0.0.1:1"}, {Proxy: "127.0.0.1:8080"}, {Proxy: "http://127.0.0.1"}, {Proxy: "http://me:secret@127.0.0.1:1"},
		{Proxy: "http://127.0.0.1:1/path"}, {Proxy: "http://127.0.0.1:1?x"}, {Proxy: "ftp://127.0.0.1:1"}, {Proxy: "http://:1"},
		{ProxyUser: "me"}, {ProxyPassword: "secret"}, {Direct: []string{"storage.test"}},
		{Proxy: "socks5://127.0.0.1:1", ProxyPassword: "secret"}, {Proxy: "socks5://127.0.0.1:1", ProxyUser: strings.Repeat("a", 256)},
		{Proxy: "http://127.0.0.1:1", Direct: []string{"*"}}, {Proxy: "http://127.0.0.1:1", Direct: []string{".test"}},
		{Proxy: "http://127.0.0.1:1", Direct: []string{"10.0.0.0/8"}}, {Proxy: "http://127.0.0.1:1", Direct: []string{"a,b"}}, {Proxy: "http://127.0.0.1:1", Direct: []string{""}},
		{DNS: "http://127.0.0.1/dns-query"}, {DNS: "dns.test"}, {DNS: "https://dns.test/", DNSAddresses: []string{"dns.test"}}, {DNSAddresses: []string{"127.0.0.1"}},
	} {
		var seen record
		target := storage(t, &seen)
		replies, text := runHelper(t, nil, dav("https://"+target+"/dav", &n)...)
		if len(replies) != 1 || replies[0].Error != "network" || seen.String() != "" {
			t.Errorf("%+v: %v, storage saw %q", n, replies, seen.String())
		}
		if strings.Contains(text, "secret") {
			t.Error("a password is in an answer")
		}
	}
}
