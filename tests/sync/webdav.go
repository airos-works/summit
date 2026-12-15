// A disposable, loopback-only drive for the cross-process integration test.
package main

import (
	"crypto/sha1"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"strings"

	"golang.org/x/net/webdav"
)

func main() {
	server, err := net.Listen("tcp4", "127.0.0.1:0")
	if err != nil {
		panic(err)
	}
	dav := &webdav.Handler{FileSystem: webdav.Dir(os.Args[1]), LockSystem: webdav.NewMemLS()}
	fmt.Println("http://" + server.Addr().String() + "/")
	err = http.Serve(server, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		user, password, ok := r.BasicAuth()
		if !ok || user != "fixture" || password != "test-only" {
			w.Header().Set("WWW-Authenticate", "Basic realm=\"test\"")
			w.WriteHeader(401)
			return
		}
		// Nextcloud's extension for files without a stored OC-Checksum.
		// This vendor checksum covers the ciphertext. Summit independently
		// reads back every upload and authenticates vault data with GCM.
		if r.Method == "PATCH" && strings.HasPrefix(r.URL.Path, "/remote.php/dav/files/fixture/") &&
			r.Header.Get("X-Recalculate-Hash") == "sha1" {
			f, err := dav.FileSystem.OpenFile(r.Context(), r.URL.Path, os.O_RDONLY, 0)
			if err != nil {
				w.WriteHeader(http.StatusNotFound)
				return
			}
			defer f.Close()
			sum := sha1.New()
			if _, err := io.Copy(sum, f); err != nil {
				w.WriteHeader(http.StatusInternalServerError)
				return
			}
			w.Header().Set("OC-Checksum", fmt.Sprintf("SHA1:%x", sum.Sum(nil)))
			w.WriteHeader(http.StatusNoContent)
			return
		}
		dav.ServeHTTP(w, r)
	}))
	if err != nil {
		panic(err)
	}
}
