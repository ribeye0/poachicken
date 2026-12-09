package main

import (
	"archive/tar"
	"bytes"
	"compress/gzip"
	"crypto/ed25519"
	"crypto/rand"
	"crypto/sha256"
	"crypto/x509"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"encoding/pem"
	"fmt"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
	"time"
)

func signedFixture(t *testing.T, archive []byte) manifest {
	t.Helper()
	pub, priv, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	der, err := x509.MarshalPKIXPublicKey(pub)
	if err != nil {
		t.Fatal(err)
	}
	old := publicPEM
	t.Cleanup(func() { publicPEM = old })
	publicPEM = pem.EncodeToMemory(&pem.Block{Type: "PUBLIC KEY", Bytes: der})
	h := sha256.Sum256(archive)
	m := manifest{Version: "1.10.0", Name: archiveName(), Size: int64(len(archive)), SHA256: hex.EncodeToString(h[:])}
	msg := fmt.Sprintf("poachicken-update-v1\n%s\n%s\n%d\n%s\n", m.Version, m.Name, m.Size, m.SHA256)
	m.Signature = base64.StdEncoding.EncodeToString(ed25519.Sign(priv, []byte(msg)))
	return m
}
func TestReleaseDownload(t *testing.T) {
	dir := t.TempDir()
	data := []byte("release payload")
	m := signedFixture(t, data)
	other := manifest{Name: "poachicken-windows-x64.zip"}
	if runtime.GOOS == "windows" {
		other.Name = "poachicken-linux-x64.tar.gz"
	}
	records, err := json.Marshal([]manifest{other, m})
	if err != nil {
		t.Fatal(err)
	}
	r := release{Tag: "v1.10.0", Body: "Notes\r\n" + metadataMarker + "\r\n" + string(records) + "\r\n-->",
		Assets: []asset{{ID: 1, Name: other.Name}, {ID: 2, Name: m.Name, Size: m.Size}}}
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, req *http.Request) {
		switch req.URL.Path {
		case "/releases/latest":
			json.NewEncoder(w).Encode(r)
		case "/releases/assets/2":
			w.Write(data)
		default:
			http.NotFound(w, req)
		}
	}))
	defer server.Close()
	f := feed{server.URL, server.Client()}
	got, err := f.latest()
	if err != nil {
		t.Fatal(err)
	}
	meta, a, err := got.metadata("1.9.9")
	if err != nil {
		t.Fatal(err)
	}
	for name, body := range map[string]string{
		"missing block":      "No metadata",
		"unclosed block":     strings.TrimSuffix(got.Body, "-->"),
		"duplicate blocks":   got.Body + got.Body,
		"duplicate platform": strings.Replace(got.Body, other.Name, m.Name, 1),
		"wrong platform":     strings.Replace(got.Body, m.Name, other.Name, 1),
		"wrong version":      strings.ReplaceAll(got.Body, m.Version, "1.11.0"),
		"altered digest":     strings.ReplaceAll(got.Body, m.SHA256, strings.Repeat("0", 64)),
	} {
		invalid := got
		invalid.Body = body
		if _, _, err := invalid.metadata("1.9.9"); err == nil {
			t.Errorf("accepted %s", name)
		}
	}
	if _, err := os.Stat(filepath.Join(dir, "ready.json")); !os.IsNotExist(err) {
		t.Fatal("check downloaded an update")
	}
	data[0] ^= 1
	if err = f.download(dir, meta, a); err == nil {
		t.Fatal("accepted damaged data")
	}
	if entries, _ := os.ReadDir(dir); len(entries) != 0 {
		t.Fatal("left partial download")
	}
	data[0] ^= 1
	if err = f.download(dir, meta, a); err != nil {
		t.Fatal(err)
	}
	if _, err = loadReady(dir, "1.9.9"); err != nil {
		t.Fatal(err)
	}
	meta.Version = "9.9.9"
	if meta.validate("1.0.0") == nil {
		t.Fatal("accepted altered signature")
	}
	if newer("1.9.9", "1.10.0") || newer("1.10.0", "1.10.0") {
		t.Fatal("version comparison")
	}
}
func testArchive(t *testing.T, brokenAfterSwitch bool) []byte {
	var out bytes.Buffer
	gz := gzip.NewWriter(&out)
	tw := tar.NewWriter(gz)
	entries := map[string]string{"VERSION": "1.10.0\n", "poachicken": "#!/bin/sh\nexit 0\n"}
	if brokenAfterSwitch {
		entries["poachicken"] = "#!/bin/sh\ncase \"$0\" in */stage-*) exit 0;; *) exit 1;; esac\n"
	}
	for _, name := range []string{"poachicken-cli", "poachicken-cli-cpu", "poachicken-update", "ffmpeg", "ffprobe", "opencc"} {
		entries[name] = "fixture"
	}
	for name, s := range entries {
		if err := tw.WriteHeader(&tar.Header{Name: packageBase() + "/app/" + name, Mode: 0755, Size: int64(len(s))}); err != nil {
			t.Fatal(err)
		}
		tw.Write([]byte(s))
	}
	tw.Close()
	gz.Close()
	return out.Bytes()
}
func TestInstallAndRollback(t *testing.T) {
	if runtime.GOOS != "linux" {
		t.Skip("shell fixture")
	}
	for _, broken := range []bool{false, true} {
		t.Run(fmt.Sprint("broken=", broken), func(t *testing.T) {
			root := t.TempDir()
			app := filepath.Join(root, "app")
			dir := filepath.Join(root, "cache", "updates")
			for _, p := range []string{app, dir, filepath.Join(root, "models"), filepath.Join(root, "data")} {
				if err := os.MkdirAll(p, 0755); err != nil {
					t.Fatal(err)
				}
			}
			os.WriteFile(filepath.Join(app, "VERSION"), []byte("0.1.0"), 0644)
			for _, p := range []string{"models/model.bin", "data/settings.ini"} {
				os.WriteFile(filepath.Join(root, p), []byte("keep"), 0644)
			}
			archive := testArchive(t, broken)
			m := signedFixture(t, archive)
			b, _ := json.Marshal(m)
			os.WriteFile(filepath.Join(dir, "ready.json"), b, 0644)
			os.WriteFile(filepath.Join(dir, m.SHA256+".package"), archive, 0644)
			err := install(root, dir, "0.1.0")
			v, e := readVersion(app)
			if e != nil || (broken && (err == nil || v != "0.1.0")) || (!broken && (err != nil || v != m.Version)) {
				t.Fatalf("install %s: %v, %v", v, err, e)
			}
			for _, p := range []string{"models/model.bin", "data/settings.ini"} {
				s, _ := os.ReadFile(filepath.Join(root, p))
				if string(s) != "keep" {
					t.Fatal(p)
				}
			}
		})
	}
}

// The health probe can pass even if normal window initialization subsequently fails.
func TestWindowStartupFailureRestoresPrevious(t *testing.T) {
	if runtime.GOOS != "linux" {
		t.Skip("shell fixture")
	}
	root := t.TempDir()
	dir := filepath.Join(root, "cache", "updates")
	app := filepath.Join(root, "app")
	os.MkdirAll(dir, 0755)
	os.Mkdir(app, 0755)
	os.WriteFile(filepath.Join(app, "VERSION"), []byte("1.0.0"), 0644)
	// The ordinary fixture exits immediately, without writing the ready acknowledgement.
	archive := testArchive(t, false)
	m := signedFixture(t, archive)
	raw, _ := json.Marshal(m)
	os.WriteFile(filepath.Join(dir, "ready.json"), raw, 0644)
	os.WriteFile(filepath.Join(dir, m.SHA256+".package"), archive, 0644)
	if installAndRestart(root, dir, "1.0.0") == nil {
		t.Fatal("accepted GUI that never opened")
	}
	if v, err := readVersion(app); err != nil || v != "1.0.0" {
		t.Fatalf("rollback: %s, %v", v, err)
	}
}
func TestConcurrentInstallLock(t *testing.T) {
	p := filepath.Join(t.TempDir(), "use.lock")
	unlock, err := lock(p, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer unlock()
	if u, e := lock(p, time.Millisecond); e == nil {
		u()
		t.Fatal("concurrent install")
	}
}
