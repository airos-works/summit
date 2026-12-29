package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/base64"
	"encoding/json"
	"errors"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"strings"
	"testing"
	"time"

	"github.com/rclone/rclone/fs"
	"github.com/rclone/rclone/fs/config/configmap"
	"github.com/rclone/rclone/fs/rc"
	"github.com/rclone/rclone/lib/oauthutil"
)

func exchange(t *testing.T, requests ...request) []response {
	t.Helper()
	var in, out bytes.Buffer
	for _, req := range requests {
		if err := json.NewEncoder(&in).Encode(req); err != nil {
			t.Fatal(err)
		}
	}
	serve(t.Context(), &in, &out)
	results := make([]response, len(requests))
	decoder := json.NewDecoder(&out)
	for i := range results {
		if err := decoder.Decode(&results[i]); err != nil {
			t.Fatal(err)
		}
	}
	return results
}

// Only List uses the access token, so the first refresh happens after
// NewFs returns, as it can during a real upload.
type delayedDrive struct {
	fs.Fs
	source *oauthutil.TokenSource
}

func (d delayedDrive) List(context.Context, string) (fs.DirEntries, error) {
	_, err := d.source.Token()
	return nil, err
}

func TestDriveRefreshAfterOpen(t *testing.T) {
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.FormValue("grant_type") != "refresh_token" || r.FormValue("refresh_token") != "fixture" {
			t.Error("unexpected token request")
		}
		w.Header().Set("Content-Type", "application/json")
		json.NewEncoder(w).Encode(map[string]any{"access_token": "renewed", "token_type": "Bearer", "expires_in": 3600})
	}))
	defer server.Close()
	registry := fs.MustFind("drive")
	original := registry.NewFs
	defer func() { registry.NewFs = original }()
	registry.NewFs = func(ctx context.Context, name, root string, m configmap.Mapper) (fs.Fs, error) {
		config := &oauthutil.Config{ClientID: "fixture", TokenURL: server.URL}
		_, source, err := oauthutil.NewClientWithBaseClient(ctx, name, m, config, server.Client())
		return delayedDrive{source: source}, err
	}
	open := request{Op: "open", Provider: "drive", Vault: strings.Repeat("d", 64),
		Session: map[string]string{"token": `{"access_token":"initial","refresh_token":"fixture","expiry":"2000-01-01T00:00:00Z"}`}}
	replies := exchange(t, open, request{Op: "list"})
	if replies[0].Error != "" || replies[1].Error != "" || !strings.Contains(replies[1].Session["token"], "renewed") {
		t.Error("could not renew a token during transfer")
	}
}

func TestProtonRefreshBeforeListingError(t *testing.T) {
	registry := fs.MustFind("protondrive")
	original := registry.NewFs
	defer func() { registry.NewFs = original }()
	open := request{Op: "open", Provider: "protondrive", Vault: strings.Repeat("b", 64),
		Session: map[string]string{"username": "fixture", "client_uid": "test", "client_access_token": "initial",
			"client_refresh_token": "initial", "client_salted_key_pass": "fixture"}}
	for _, value := range []string{"renewed", ""} {
		registry.NewFs = func(ctx context.Context, name, root string, m configmap.Mapper) (fs.Fs, error) {
			m.Set("client_access_token", value)
			m.Set("client_refresh_token", value)
			return nil, io.ErrUnexpectedEOF
		}
		reply := exchange(t, open)[0]
		if reply.Error == "" || reply.Session["client_refresh_token"] != value || (value == "" && reply.Session != nil) {
			t.Fatal("failed open should return a complete renewal or no session")
		}
	}
}

func TestProtonSettings(t *testing.T) {
	r := request{Provider: "protondrive", Vault: strings.Repeat("b", 64), User: "user", Password: "only-for-test", Mailbox: "secret", Code: "123456"}
	_, s, err := r.config()
	if err != nil {
		t.Fatal(err)
	}
	for _, k := range []string{"password", "mailbox_password", "2fa"} {
		if s.values[k] == "" || s.session()[k] != "" {
			t.Errorf("incorrect retention of %s", k)
		}
	}
	for _, k := range s.keep {
		s.Set(k, "example")
	}
	r.Session = s.session()
	_, s, err = r.config()
	if err != nil || s.values["2fa"] != "" || s.values["password"] != "" || s.values["client_used_2fa"] == "" {
		t.Fatal("Proton would reuse the login")
	}
	delete(r.Session, "client_refresh_token")
	if _, _, err = r.config(); err != signIn {
		t.Fatal("incomplete session accepted")
	}
}

// Exercise rclone's real loopback listener, without following its redirect
// to Google. Only the test config can override the token endpoint.
func TestConsent(t *testing.T) {
	t.Run("Busy", func(t *testing.T) {
		busy, err := net.Listen("tcp4", "127.0.0.1:53682")
		if err != nil {
			t.Fatal(err)
		}
		defer busy.Close()
		r := request{Provider: "drive", Vault: strings.Repeat("a", 64), ClientID: "fixture.apps.googleusercontent.com", ClientSecret: "fixture-secret"}
		ri, s, err := r.config()
		if err != nil {
			t.Fatal(err)
		}
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		err = authorize(ctx, ri, s, func(response) error {
			t.Error("opened a second sign-in on the same port")
			return badRequest
		})
		if errorCode(err) != "oauthbusy" {
			t.Fatalf("unexpected code %q for a busy sign-in port", errorCode(err))
		}
	})
	t.Run("Cancel", func(t *testing.T) { consent(t, false) })
	t.Run("Approve", func(t *testing.T) { consent(t, true) })
}

func consent(t *testing.T, approve bool) {
	const callback = "http://127.0.0.1:53682/"
	challenge := make(chan string, 1)
	token := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, req *http.Request) {
		digest := sha256.Sum256([]byte(req.FormValue("code_verifier")))
		select {
		case expected := <-challenge:
			if !approve || req.Method != "POST" || req.FormValue("code") != "test-only" ||
				req.FormValue("redirect_uri") != callback || base64.RawURLEncoding.EncodeToString(digest[:]) != expected {
				t.Error("bad code exchange")
			}
		default:
			t.Error("unexpected token request")
		}
		w.Header().Set("Content-Type", "application/json")
		json.NewEncoder(w).Encode(map[string]any{"access_token": "test-access", "refresh_token": "test-refresh", "token_type": "Bearer", "expires_in": 3600})
	}))
	defer token.Close()
	r := request{Provider: "drive", Vault: strings.Repeat("b", 64), ClientID: "fixture.apps.googleusercontent.com", ClientSecret: "fixture-secret"}
	ri, s, err := r.config()
	if err != nil {
		t.Fatal(err)
	}
	s.Set("token_url", token.URL)
	ctx, cancel := context.WithTimeout(context.Background(), 8*time.Second)
	defer cancel()
	sent := false
	err = authorize(ctx, ri, s, func(reply response) error {
		sent = true
		if !strings.HasPrefix(reply.Authorize, "http://127.0.0.1:53682/auth?state=") {
			t.Fatal("bad consent URL")
		}
		client := http.Client{Timeout: 4 * time.Second, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
		res, err := client.Get(reply.Authorize)
		if err != nil {
			t.Fatal(err)
		}
		defer res.Body.Close()
		dest, err := url.Parse(res.Header.Get("Location"))
		if err != nil || dest.Host != "accounts.google.com" || dest.Scheme != "https" {
			t.Fatal("bad provider redirect")
		}
		q := dest.Query()
		if q.Get("scope") != "https://www.googleapis.com/auth/drive.file" || q.Get("client_id") != r.ClientID ||
			q.Get("code_challenge_method") != "S256" || q.Get("code_challenge") == "" ||
			q.Get("redirect_uri") != callback || q.Get("state") == "" || strings.Contains(dest.String(), r.ClientSecret) {
			t.Error("unexpected OAuth parameters")
		}
		if approve {
			challenge <- q.Get("code_challenge")
			// With the code in hand rclone ends its server at once, which can cut
			// off this answer: whether authorize() gets the token is what counts.
			res, err := client.Get(callback + "?code=test-only&state=" + url.QueryEscape(q.Get("state")))
			if err != nil {
				t.Logf("the answer to the code was cut off: %v", err)
				return nil
			}
			res.Body.Close()
			if res.StatusCode != http.StatusOK {
				t.Error("could not complete consent")
			}
			return nil
		}
		_, err = rc.Calls.Get("config/oauthstop").Fn(ctx, nil)
		return err
	})
	if approve {
		if !sent || err != nil || len(challenge) != 0 {
			t.Fatalf("did not complete the token exchange (sent %t, err %v)", sent, err)
		}
		r.Session = s.session()
		_, restored, err := r.config()
		if err != nil || len(r.Session) != 3 || r.Session["client_id"] != r.ClientID || r.Session["client_secret"] != r.ClientSecret ||
			!strings.Contains(r.Session["token"], "test-refresh") || restored.session()["token"] != r.Session["token"] {
			t.Fatal("could not restore the Google session")
		}
	} else if !sent || err == nil || s.values["token"] != "" {
		t.Fatalf("unexpected result for cancelled sign-in (sent %t, err %v)", sent, err)
	}
}

func TestIsolation(t *testing.T) {
	for _, address := range []string{"http://example.org/", "file:///tmp", "https://alice:pw@host", "https://server/?token=unsafe", "http://localhost.example.org", "not a url"} {
		if validURL(address) {
			t.Error("unsafe WebDAV URL")
		}
	}
	for _, name := range []string{"../vault", "vault.json", "vault/other", "/vault", "", ".", "vault\n"} {
		if objectName.MatchString(name) {
			t.Error("bad name accepted")
		}
	}
	for _, provider := range []string{"local", "sftp", "alias", "crypt", "drive:", "http", "memory"} {
		r := request{Provider: provider, Vault: strings.Repeat("0", 64)}
		if _, _, err := r.config(); err == nil {
			t.Errorf("accepted %s", provider)
		}
	}
	t.Setenv("RCLONE_CONFIG_SUMMIT_URL", "https://unrelated.invalid")
	r := request{Provider: "webdav", Vault: strings.Repeat("1", 64), URL: "https://example.org/dav/"}
	_, s, err := r.config()
	if err != nil {
		t.Fatal(err)
	}
	if value, _ := s.Get("url"); value != r.URL {
		t.Error("read unrelated configuration")
	}
	if s.session()["pass"] == "" {
		t.Error("empty password was not obscured")
	}
}

// Only what the storage said counts, not the digits and words of its address.
func TestErrorCode(t *testing.T) {
	for text, want := range map[string]string{
		`Propfind "https://dav.test:54013/dav/a401bc": dial tcp 127.0.0.1:54013: connect: connection refused`: "unavailable",
		`Propfind "https://dav.test/dav/0a4293": dial tcp: lookup login.test: no such host`:                   "unavailable",
		`Get "https://login.test/403/": dial tcp [::1]:40301: i/o timeout`:                                    "unavailable",
		`write tcp 10.0.0.2:401->10.0.0.3:443: broken pipe`:                                                   "unavailable",
		`Get "https://authentication.test/": tls: failed to verify certificate`:                               "certificate",
		`read metadata failed: 401 Unauthorized`:                                                              "signin",
		`googleapi: Error 403: The user has no access, forbidden`:                                             "signin",
		`HTTP error 403 (403 Forbidden) returned body: ""`:                                                    "signin",
		`401 POST https://mail.test/api: Invalid access token (Code=401, Status=401)`:                         "signin",
		`oauth2: "invalid_grant" "Token has been expired or revoked."`:                                        "signin",
		`couldn't initialize a new proton drive instance: incorrect login credentials`:                        "signin",
		`googleapi: Error 429: Quota exceeded, rateLimitExceeded`:                                             "busy",
		`HTTP error 429 (429 Too Many Requests)`:                                                              "busy",
		`please open https://drive.proton.me once`:                                                            "activate",
		`Propfind "https://dav.test/": proxyconnect tcp: dial tcp 127.0.0.1:4010: connection refused`:         "proxy",
	} {
		if got := errorCode(errors.New(text)); got != want {
			t.Errorf("%q: %q, expected %q", text, got, want)
		}
	}
}
