// The proxy and the secure DNS that Summit gives with "open".
package main

import (
	"bytes"
	"context"
	"crypto/tls"
	"encoding/binary"
	"errors"
	"io"
	"net"
	"net/http"
	"net/netip"
	"net/url"
	"os"
	"strings"
	"time"
)

var badNetwork = errors.New("network settings cannot be used")

// Without it the helper uses its environment's proxy and the system's DNS.
type network struct {
	// "http://", "https://" or "socks5://" with host and port, nothing else;
	// empty for none. A SOCKS proxy gets names, not addresses.
	Proxy         string
	ProxyUser     string
	ProxyPassword string
	// Hosts that go without the proxy, and what is under them.
	Direct []string
	// A DNS over HTTPS address, for the names that no proxy looks up, and the
	// server's own IP addresses. Empty for the system's DNS.
	DNS          string
	DNSAddresses []string
}

// Tests trust their own certificate.
var dnsTLS *tls.Config

// Every transport of rclone asks http.ProxyFromEnvironment, which reads the
// environment once, at the first request: this comes before it. The variables
// stay in this process.
func (n *network) apply() error {
	proxy, err := n.proxyURL()
	if err != nil {
		return err
	}
	for _, host := range n.Direct {
		if !plainHost(host) {
			return badNetwork
		}
	}
	if n.DNS != "" {
		resolver, err := n.resolver()
		if err != nil {
			return err
		}
		net.DefaultResolver = resolver
	} else if len(n.DNSAddresses) != 0 {
		return badNetwork
	}
	for _, name := range []string{"HTTP_PROXY", "HTTPS_PROXY", "NO_PROXY", "ALL_PROXY", "REQUEST_METHOD"} {
		os.Unsetenv(name)
		os.Unsetenv(strings.ToLower(name))
	}
	if proxy == "" {
		return nil
	}
	for name, value := range map[string]string{"HTTP_PROXY": proxy, "HTTPS_PROXY": proxy, "NO_PROXY": strings.Join(n.Direct, ",")} {
		if os.Setenv(name, value) != nil {
			return badNetwork
		}
	}
	return nil
}

func (n *network) proxyURL() (string, error) {
	if n.Proxy == "" {
		if n.ProxyUser != "" || n.ProxyPassword != "" || len(n.Direct) != 0 {
			return "", badNetwork
		}
		return "", nil
	}
	u, err := url.Parse(n.Proxy)
	if err != nil || u.Hostname() == "" || u.Port() == "" || u.User != nil || u.RawQuery != "" || u.Fragment != "" ||
		u.Path != "" && u.Path != "/" || u.Scheme != "http" && u.Scheme != "https" && u.Scheme != "socks5" {
		return "", badNetwork
	}
	if n.ProxyUser != "" || n.ProxyPassword != "" {
		// SOCKS has a byte for each length.
		if n.ProxyUser == "" || u.Scheme == "socks5" && (len(n.ProxyUser) > 255 || len(n.ProxyPassword) > 255) {
			return "", badNetwork
		}
		u.User = url.UserPassword(n.ProxyUser, n.ProxyPassword)
	}
	return u.String(), nil
}

func plainHost(host string) bool {
	if _, err := netip.ParseAddr(host); err == nil {
		return true
	}
	return host != "" && !strings.HasPrefix(host, ".") && !strings.ContainsAny(host, "*/:,;[]@ \t\r\n")
}

func (n *network) resolver() (*net.Resolver, error) {
	u, err := url.Parse(n.DNS)
	if err != nil || u.Scheme != "https" || u.Hostname() == "" || u.User != nil || u.Fragment != "" {
		return nil, badNetwork
	}
	for _, address := range n.DNSAddresses {
		if _, err := netip.ParseAddr(address); err != nil {
			return nil, badNetwork
		}
	}
	port := u.Port()
	if port == "" {
		port = "443"
	}
	// The server's own name is the only one the system may look up, when its
	// addresses are not known.
	dialer := &net.Dialer{Timeout: 5 * time.Second, Resolver: new(net.Resolver)}
	client := &http.Client{
		Timeout:       15 * time.Second,
		CheckRedirect: func(*http.Request, []*http.Request) error { return badNetwork },
		Transport: &http.Transport{
			ForceAttemptHTTP2:   true,
			TLSClientConfig:     dnsTLS,
			TLSHandshakeTimeout: 5 * time.Second,
			DialContext: func(ctx context.Context, network, address string) (net.Conn, error) {
				if len(n.DNSAddresses) == 0 {
					return dialer.DialContext(ctx, network, address)
				}
				var failed error
				for _, known := range n.DNSAddresses {
					c, err := dialer.DialContext(ctx, network, net.JoinHostPort(known, port))
					if err == nil {
						return c, nil
					}
					failed = err
				}
				return nil, failed
			},
		},
	}
	return &net.Resolver{PreferGo: true, Dial: func(ctx context.Context, _, _ string) (net.Conn, error) {
		return &dnsConn{ctx: ctx, client: client, server: n.DNS}, nil
	}}, nil
}

// One connection of Go's resolver: a question written as over TCP, two bytes
// of length first, goes out as a POST (RFC 8484), and its answer is read back
// in the same form.
type dnsConn struct {
	ctx      context.Context
	client   *http.Client
	server   string
	question bytes.Buffer
	answer   bytes.Buffer
}

func (c *dnsConn) Write(b []byte) (int, error) { return c.question.Write(b) }

func (c *dnsConn) Read(b []byte) (int, error) {
	if c.answer.Len() == 0 {
		if err := c.ask(); err != nil {
			return 0, err
		}
	}
	return c.answer.Read(b)
}

func (c *dnsConn) ask() error {
	q := c.question.Bytes()
	if len(q) < 2 || len(q) != 2+int(binary.BigEndian.Uint16(q)) {
		return io.ErrUnexpectedEOF
	}
	r, err := http.NewRequestWithContext(c.ctx, http.MethodPost, c.server, bytes.NewReader(q[2:]))
	if err != nil {
		return err
	}
	r.Header.Set("Content-Type", "application/dns-message")
	r.Header.Set("Accept", "application/dns-message")
	r.Header.Set("User-Agent", "")
	reply, err := c.client.Do(r)
	if err != nil {
		return err
	}
	defer reply.Body.Close()
	body, err := io.ReadAll(io.LimitReader(reply.Body, 65536))
	if err != nil {
		return err
	}
	if reply.StatusCode != http.StatusOK || len(body) == 0 || len(body) > 65535 {
		return io.ErrUnexpectedEOF
	}
	c.question.Reset()
	c.answer.Write(binary.BigEndian.AppendUint16(nil, uint16(len(body))))
	c.answer.Write(body)
	return nil
}

func (c *dnsConn) Close() error                     { return nil }
func (c *dnsConn) LocalAddr() net.Addr              { return &net.TCPAddr{} }
func (c *dnsConn) RemoteAddr() net.Addr             { return &net.TCPAddr{} }
func (c *dnsConn) SetDeadline(time.Time) error      { return nil }
func (c *dnsConn) SetReadDeadline(time.Time) error  { return nil }
func (c *dnsConn) SetWriteDeadline(time.Time) error { return nil }
