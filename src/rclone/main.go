// summit-rclone is a per-sync child process. Its only client is Summit,
// over inherited pipes. No rcd listener, command line credentials, config
// files or arbitrary remote paths. The browser encrypts objects first.
package main

import (
	"bufio"
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"io"
	"log"
	"net"
	"net/url"
	"os"
	"regexp"
	"sort"
	"strings"
	"sync"
	"time"

	_ "github.com/rclone/rclone/backend/drive"
	_ "github.com/rclone/rclone/backend/protondrive"
	_ "github.com/rclone/rclone/backend/webdav"
	"github.com/rclone/rclone/fs"
	"github.com/rclone/rclone/fs/config/configmap"
	"github.com/rclone/rclone/fs/config/obscure"
	"github.com/rclone/rclone/fs/object"
	"github.com/rclone/rclone/fs/rc"
	"github.com/rclone/rclone/lib/oauthutil"
)

const maxObject = 32 << 20
const maxFiles = 512

var (
	vaultID    = regexp.MustCompile("^[a-f0-9]{64}$")
	objectName = regexp.MustCompile("^(vault|[a-f0-9]{32}-[a-f0-9]{16})$")
	// The addresses in an error's text: a vault's name or a port can hold any
	// digits, and a host any word.
	addresses  = regexp.MustCompile(`https?://[^\s"]+|\blookup \S+`)
	refused    = regexp.MustCompile(`(^|[^\w.:-])(401|403)\b`)
	tooMany    = regexp.MustCompile(`(^|[^\w.:-])429\b`)
	badRequest = errors.New("invalid input")
	badListing = errors.New("invalid vault listing")
	exists     = errors.New("already exists")
	signIn     = errors.New("sign in again")
	oauthBusy  = errors.New("sign-in port unavailable")
)

type request struct {
	Op           string
	Provider     string
	Vault        string
	URL          string
	User         string
	Password     string
	Mailbox      string
	Code         string
	ClientID     string
	ClientSecret string
	Session      map[string]string
	Name         string
	Blob         []byte
	Network      *network
}

type response struct {
	Error     string            `json:"error,omitempty"`
	Authorize string            `json:"authorize,omitempty"`
	Session   map[string]string `json:"session,omitempty"`
	Files     []string          `json:"files,omitempty"`
	Blob      []byte            `json:"blob,omitempty"`
}

// Do not use fs.ConfigMap: in a browser the user's rclone config file,
// flags and remote-specific environment are unrelated to this account.
type settings struct {
	sync.Mutex
	values  configmap.Simple
	options fs.Options
	keep    []string
}

func (s *settings) Get(key string) (string, bool) {
	s.Lock()
	defer s.Unlock()
	if value, ok := s.values[key]; ok {
		return value, true
	}
	if opt := s.options.Get(key); opt != nil {
		return opt.String(), true
	}
	return "", false
}

func (s *settings) Set(key, value string) {
	s.Lock()
	defer s.Unlock()
	s.values[key] = value
}

func (s *settings) session() map[string]string {
	s.Lock()
	defer s.Unlock()
	result := map[string]string{}
	for _, k := range s.keep {
		if s.values[k] != "" {
			result[k] = s.values[k]
		}
	}
	return result
}

func validURL(raw string) bool {
	u, err := url.Parse(raw)
	if err != nil || u.Hostname() == "" || u.User != nil || u.RawQuery != "" || u.Fragment != "" {
		return false
	}
	// The loopback exception permits an isolated local WebDAV server.
	return u.Scheme == "https" || u.Scheme == "http" && net.ParseIP(u.Hostname()).IsLoopback()
}

func (r *request) config() (*fs.RegInfo, *settings, error) {
	if !vaultID.MatchString(r.Vault) {
		return nil, nil, badRequest
	}
	kind := r.Provider
	if kind == "nextcloud" {
		kind = "webdav"
	}
	ri, err := fs.Find(kind)
	if err != nil {
		return nil, nil, badRequest
	}
	m := configmap.Simple{}
	s := &settings{values: m, options: ri.Options}
	switch kind {
	case "drive":
		s.keep = []string{"client_id", "client_secret", "token"}
		m["scope"], m["config_auth_no_browser"] = "drive.file", "true"
		if r.Session == nil {
			if (r.ClientID == "") != (r.ClientSecret == "") {
				return nil, nil, badRequest
			}
			m["client_id"], m["client_secret"] = r.ClientID, r.ClientSecret
		} else if r.Session["token"] == "" {
			return nil, nil, signIn
		}
	case "protondrive":
		s.keep = []string{"username", "client_uid", "client_access_token", "client_refresh_token", "client_salted_key_pass"}
		if r.Session == nil {
			if r.User == "" || r.Password == "" {
				return nil, nil, badRequest
			}
			m["username"], m["2fa"] = r.User, r.Code
			if m["password"], err = obscure.Obscure(r.Password); err != nil {
				return nil, nil, err
			}
			if r.Mailbox != "" {
				if m["mailbox_password"], err = obscure.Obscure(r.Mailbox); err != nil {
					return nil, nil, err
				}
			}
		} else {
			for _, k := range s.keep {
				if r.Session[k] == "" {
					return nil, nil, signIn
				}
			}
			// Suppress fallback to a fresh login on an expired session.
			// No original password, mailbox password or OTP is retained.
			m["client_used_2fa"] = "used"
		}
	case "webdav":
		s.keep = []string{"url", "user", "pass"}
		m["vendor"] = "other"
		if r.Provider == "nextcloud" {
			m["vendor"] = "nextcloud"
		}
		if r.Session == nil {
			m["url"], m["user"] = r.URL, r.User
			if m["pass"], err = obscure.Obscure(r.Password); err != nil {
				return nil, nil, err
			}
		}
	default:
		return nil, nil, badRequest
	}
	if r.Session != nil {
		for _, k := range s.keep {
			m[k] = r.Session[k]
		}
	}
	if kind == "webdav" && !validURL(m["url"]) {
		return nil, nil, badRequest
	}
	return ri, s, nil
}

// Drive's backend supplies the OAuth client and the redirect server. Send
// rclone's state-bearing local URL only to the initiating Summit instance.
func authorize(ctx context.Context, reg *fs.RegInfo, s *settings, send func(response) error) error {
	ctx, cancel := context.WithTimeout(fs.ConfigOAuthOnly(ctx), 5*time.Minute)
	defer cancel()
	ri := *reg
	ri.Config = func(ctx context.Context, name string, m configmap.Mapper, in fs.ConfigIn) (*fs.ConfigOut, error) {
		out, err := reg.Config(ctx, name, m, in)
		if out != nil {
			if options, ok := out.OAuth.(*oauthutil.Options); ok {
				config := *options.OAuth2Config
				config.UsePKCE = true
				options.OAuth2Config = &config
			}
		}
		return out, err
	}
	done := make(chan error, 1)
	go func() {
		choices := configmap.Simple{"config_is_local": "true", "config_shared_client_id": "true"}
		out, err := fs.BackendConfig(ctx, "summit", s, &ri, choices, fs.ConfigIn{})
		if err == nil && out != nil && (out.Error != "" || out.Option != nil) {
			err = signIn
		}
		done <- err
	}()
	tick := time.NewTicker(100 * time.Millisecond)
	defer tick.Stop()
	for {
		select {
		case err := <-done:
			if err != nil {
				var op *net.OpError
				if errors.As(err, &op) && op.Op == "listen" {
					return oauthBusy
				}
				return signIn
			}
			if token, _ := s.Get("token"); token == "" {
				return signIn
			}
			return nil
		case <-ctx.Done():
			return ctx.Err()
		case <-tick.C:
			status, err := rc.Calls.Get("config/oauthstatus").Fn(ctx, nil)
			if err != nil {
				return err
			}
			if address, _ := status["authUrl"].(string); address != "" {
				if !strings.HasPrefix(address, "http://127.0.0.1:53682/auth?state=") {
					return badRequest
				}
				if err := send(response{Authorize: address}); err != nil {
					return err
				}
				tick.Stop()
			}
		}
	}
}

type drive struct {
	store  fs.Fs
	config *settings
}

func (d *drive) run(ctx context.Context, r *request, send func(response) error) (response, error) {
	var out response
	if r.Op == "open" && d.store == nil {
		if r.Network != nil {
			if err := r.Network.apply(); err != nil {
				return out, err
			}
		}
		ri, s, err := r.config()
		if err != nil {
			return out, err
		}
		if ri.Name == "drive" && r.Session == nil {
			if err := authorize(ctx, ri, s, send); err != nil {
				return out, err
			}
		}
		store, err := ri.NewFs(ctx, "summit", "Summit Sync/v1/"+r.Vault, s)
		if err != nil {
			// A restored session can rotate its tokens successfully, then
			// fail to list the root. Preserve a complete renewal even on
			// that error. Never replace a session with cleared credentials.
			if r.Session != nil {
				renewed := s.session()
				for k := range r.Session {
					if renewed[k] == "" {
						return out, err
					}
				}
				out.Session = renewed
			}
			return out, err
		}
		d.store, d.config = store, s
		return out, nil
	}
	if d.store == nil {
		return out, badRequest
	}
	if r.Op == "list" {
		entries, err := d.store.List(ctx, "")
		if errors.Is(err, fs.ErrorDirNotFound) {
			return out, nil
		}
		if err != nil {
			return out, err
		}
		seen := map[string]bool{}
		for _, e := range entries {
			name := e.Remote()
			if !objectName.MatchString(name) {
				continue
			}
			if _, file := e.(fs.Object); !file || seen[name] || len(seen) >= maxFiles {
				return out, badListing
			}
			seen[name] = true
			out.Files = append(out.Files, name)
		}
		sort.Strings(out.Files)
		return out, nil
	}
	if !objectName.MatchString(r.Name) {
		return out, badRequest
	}
	switch r.Op {
	case "read":
		file, err := d.store.NewObject(ctx, r.Name)
		if err != nil {
			return out, err
		}
		if file.Size() > maxObject {
			return out, badListing
		}
		reader, err := file.Open(ctx)
		if err != nil {
			return out, err
		}
		data, err := io.ReadAll(io.LimitReader(reader, maxObject+1))
		closed := reader.Close()
		if err != nil {
			return out, err
		}
		if closed != nil {
			return out, closed
		}
		if len(data) == 0 || len(data) > maxObject {
			return out, badListing
		}
		out.Blob = data
	case "write":
		if len(r.Blob) == 0 || len(r.Blob) > maxObject {
			return out, badRequest
		}
		if r.Name == "vault" {
			if err := d.store.Mkdir(ctx, ""); err != nil {
				return out, err
			}
		}
		if _, err := d.store.NewObject(ctx, r.Name); err == nil {
			return out, exists
		} else if !errors.Is(err, fs.ErrorObjectNotFound) {
			return out, err
		}
		info := object.NewStaticObjectInfo(r.Name, time.Now(), int64(len(r.Blob)), true, nil, d.store)
		_, err := d.store.Put(ctx, bytes.NewReader(r.Blob), info)
		if err != nil {
			return out, err
		}
	case "retire":
		if r.Name == "vault" {
			return out, badRequest
		}
		file, err := d.store.NewObject(ctx, r.Name)
		if err != nil {
			return out, err
		}
		if err = file.Remove(ctx); err != nil {
			return out, err
		}
	default:
		return out, badRequest
	}
	return out, nil
}

// Provider error strings can contain request paths and account details.
func errorCode(err error) string {
	switch {
	case err == nil:
		return ""
	case errors.Is(err, badRequest):
		return "input"
	case errors.Is(err, badNetwork):
		return "network"
	case errors.Is(err, signIn):
		return "signin"
	case errors.Is(err, oauthBusy):
		return "oauthbusy"
	case errors.Is(err, badListing):
		return "invalid"
	case errors.Is(err, exists):
		return "exists"
	case errors.Is(err, fs.ErrorObjectNotFound):
		return "missing"
	}
	text := strings.ToLower(err.Error())
	s := addresses.ReplaceAllString(text, "")
	switch {
	// Before the storage's own refusals: a proxy's "Proxy Authentication
	// Required" and SOCKS's "authentication failed" are not about the account.
	case strings.Contains(s, "proxyconnect") || strings.Contains(s, "proxy authentication required") || strings.Contains(s, "socks connect"):
		return "proxy"
	case tooMany.MatchString(s) || strings.Contains(s, "rate limit"):
		return "busy"
	case strings.Contains(text, "drive.proton.me"):
		return "activate"
	case refused.MatchString(s) || strings.Contains(s, "unauthorized") ||
		strings.Contains(s, "invalid_grant") || strings.Contains(s, "login") || strings.Contains(s, "authentication"):
		return "signin"
	case strings.Contains(s, "certificate"):
		return "certificate"
	}
	return "unavailable"
}

func configure() {
	log.SetOutput(io.Discard)
	ctx := context.Background()
	cfg := fs.GetConfig(ctx)
	cfg.LogLevel = fs.LogLevelEmergency
	cfg.LowLevelRetries = 2
	cfg.ConnectTimeout = fs.Duration(15 * time.Second)
	cfg.Timeout = fs.Duration(60 * time.Second)
}

func main() {
	configure()
	serve(context.Background(), os.Stdin, os.Stdout)
}

func serve(ctx context.Context, input io.Reader, output io.Writer) {
	ctx, cancel := context.WithCancel(ctx)
	defer cancel()
	var d drive
	in := bufio.NewScanner(input)
	in.Buffer(make([]byte, 64<<10), 48<<20)
	writer := json.NewEncoder(output)
	send := func(out response) error { return writer.Encode(out) }
	for in.Scan() {
		var r request
		if err := json.Unmarshal(in.Bytes(), &r); err != nil {
			return
		}
		work := ctx
		var stop context.CancelFunc
		if r.Op == "open" {
			// Drive retains this context in its OAuth token source. Keep
			// it alive for later reads and writes, including a mid-sync
			// token renewal. Disarm just the connection timer on return.
			timer := time.AfterFunc(6*time.Minute, cancel)
			stop = func() { timer.Stop() }
		} else {
			work, stop = context.WithTimeout(ctx, 2*time.Minute)
		}
		out, err := d.run(work, &r, send)
		stop()
		if d.config != nil {
			out.Session = d.config.session()
		}
		out.Error = errorCode(err)
		if send(out) != nil || err != nil {
			return
		}
	}
}
