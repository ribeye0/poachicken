package main

import (
	"crypto/ed25519"
	"crypto/sha256"
	"crypto/x509"
	_ "embed"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"encoding/pem"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"runtime"
	"strconv"
	"strings"
	"time"
)

//go:embed release-public.pem
var publicPEM []byte
var repository = "ribeye0/poachicken" // Can be set at build time for a separate release repository.
var versionPattern = regexp.MustCompile(`^(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})$`)
var digestPattern = regexp.MustCompile(`^[0-9a-f]{64}$`)

const maxPackage = 2 << 30

func newer(a, b string) bool {
	if !versionPattern.MatchString(a) || !versionPattern.MatchString(b) {
		return false
	}
	x, y := strings.Split(a, "."), strings.Split(b, ".")
	for i := range x {
		u, _ := strconv.Atoi(x[i])
		v, _ := strconv.Atoi(y[i])
		if u != v {
			return u > v
		}
	}
	return false
}
func packageBase() string { return "poachicken-" + runtime.GOOS + "-x64" }
func archiveName() string {
	if runtime.GOOS == "windows" {
		return packageBase() + ".zip"
	}
	return packageBase() + ".tar.gz"
}

type manifest struct {
	Version   string `json:"version"`
	Name      string `json:"name"`
	Size      int64  `json:"size"`
	SHA256    string `json:"sha256"`
	Signature string `json:"signature"`
}

func (m manifest) validate(current string) error {
	if !newer(m.Version, current) || m.Name != archiveName() || m.Size <= 0 || m.Size > maxPackage || !digestPattern.MatchString(m.SHA256) {
		return errors.New("invalid update metadata")
	}
	block, _ := pem.Decode(publicPEM)
	if block == nil {
		return errors.New("invalid release key")
	}
	key, err := x509.ParsePKIXPublicKey(block.Bytes)
	if err != nil {
		return err
	}
	pub, ok := key.(ed25519.PublicKey)
	msg := fmt.Sprintf("poachicken-update-v1\n%s\n%s\n%d\n%s\n", m.Version, m.Name, m.Size, m.SHA256)
	sig, err := base64.StdEncoding.DecodeString(m.Signature)
	if !ok || err != nil || !ed25519.Verify(pub, []byte(msg), sig) {
		return errors.New("update signature mismatch")
	}
	return nil
}

type asset struct {
	ID   int64
	Name string
	Size int64
}
type release struct {
	Tag        string `json:"tag_name"`
	Body       string `json:"body"`
	Draft      bool
	Prerelease bool
	Assets     []asset
}
type feed struct {
	base   string
	client *http.Client
}

func officialFeed() feed {
	transport := http.DefaultTransport.(*http.Transport).Clone()
	transport.ResponseHeaderTimeout = 20 * time.Second
	return feed{"https://api.github.com/repos/" + repository, &http.Client{Transport: transport, Timeout: 2 * time.Hour, CheckRedirect: func(req *http.Request, via []*http.Request) error {
		if len(via) > 8 || req.URL.Scheme != "https" {
			return errors.New("invalid redirect")
		}
		if req.URL.Host != via[0].URL.Host {
			req.Header.Del("Authorization")
		}
		return nil
	}}}
}
func (f feed) get(suffix, accept string) (io.ReadCloser, error) {
	req, err := http.NewRequest("GET", f.base+suffix, nil)
	if err != nil {
		return nil, err
	}
	req.Header.Set("Accept", accept)
	req.Header.Set("User-Agent", "Poachicken-Updater")
	if token := os.Getenv("POACHICKEN_GITHUB_TOKEN"); token != "" && req.URL.Host == "api.github.com" {
		req.Header.Set("Authorization", "Bearer "+token)
	}
	resp, err := f.client.Do(req)
	if err != nil {
		return nil, err
	}
	if resp.StatusCode != 200 {
		resp.Body.Close()
		return nil, fmt.Errorf("GitHub HTTP %d", resp.StatusCode)
	}
	return resp.Body, nil
}
func (f feed) latest() (release, error) {
	var r release
	body, err := f.get("/releases/latest", "application/vnd.github+json")
	if err != nil {
		return r, err
	}
	defer body.Close()
	err = json.NewDecoder(io.LimitReader(body, 2<<20)).Decode(&r)
	r.Tag = strings.TrimPrefix(r.Tag, "v")
	if err == nil && (r.Draft || r.Prerelease || !versionPattern.MatchString(r.Tag)) {
		err = errors.New("invalid release version")
	}
	return r, err
}
func (r release) find(name string) (asset, error) {
	for _, a := range r.Assets {
		if a.Name == name && a.ID > 0 {
			return a, nil
		}
	}
	return asset{}, fmt.Errorf("missing release asset: %s", name)
}
func (f feed) openAsset(a asset) (io.ReadCloser, error) {
	return f.get(fmt.Sprintf("/releases/assets/%d", a.ID), "application/octet-stream")
}

const metadataMarker = "<!-- poachicken-update-v1"

func (r release) metadata(current string) (manifest, asset, error) {
	file, err := r.find(archiveName())
	if err != nil {
		return manifest{}, asset{}, err
	}
	_, after, found := strings.Cut(r.Body, metadataMarker)
	if !found || strings.Contains(after, metadataMarker) {
		return manifest{}, file, errors.New("expected one signed update block in release notes")
	}
	payload, _, closed := strings.Cut(after, "-->")
	if !closed || len(payload) > 8192 {
		return manifest{}, file, errors.New("invalid update block in release notes")
	}
	var records []manifest
	if err := json.Unmarshal([]byte(payload), &records); err != nil {
		return manifest{}, file, fmt.Errorf("invalid update block: %w", err)
	}
	var selected manifest
	for _, record := range records {
		if record.Name == file.Name {
			if selected.Name != "" {
				return manifest{}, file, errors.New("duplicate signed update metadata")
			}
			selected = record
		}
	}
	if selected.Version != r.Tag || selected.Size != file.Size {
		return manifest{}, file, errors.New("signed metadata does not match release")
	}
	return selected, file, selected.validate(current)
}
func atomicWrite(file string, data []byte) error {
	t, err := os.CreateTemp(filepath.Dir(file), ".write-*")
	if err != nil {
		return err
	}
	defer os.Remove(t.Name())
	_, err = t.Write(data)
	if err == nil {
		err = t.Sync()
	}
	closeErr := t.Close()
	if err != nil {
		return err
	}
	if closeErr != nil {
		return closeErr
	}
	return os.Rename(t.Name(), file)
}
func loadReady(dir, current string) (manifest, error) {
	var m manifest
	b, err := os.ReadFile(filepath.Join(dir, "ready.json"))
	if err != nil {
		return m, err
	}
	if err = json.Unmarshal(b, &m); err != nil {
		return m, err
	}
	return m, m.validate(current)
}

type progress struct {
	total, received int64
	last            time.Time
}

func (p *progress) Write(b []byte) (int, error) {
	p.received += int64(len(b))
	if time.Since(p.last) > 250*time.Millisecond {
		emit(map[string]any{"event": "progress", "bytes": p.received, "size": p.total})
		p.last = time.Now()
	}
	return len(b), nil
}
func (f feed) download(dir string, m manifest, a asset) error {
	body, err := f.openAsset(a)
	if err != nil {
		return err
	}
	defer body.Close()
	file, err := os.CreateTemp(dir, "download-*.part")
	if err != nil {
		return err
	}
	defer os.Remove(file.Name())
	defer file.Close()
	hash := sha256.New()
	n, err := io.Copy(io.MultiWriter(file, hash, &progress{total: m.Size}), io.LimitReader(body, m.Size+1))
	if err != nil {
		return err
	}
	if n != m.Size || hex.EncodeToString(hash.Sum(nil)) != m.SHA256 {
		return errors.New("download checksum mismatch")
	}
	if err = file.Sync(); err != nil {
		return err
	}
	if err = file.Close(); err != nil {
		return err
	}
	target := filepath.Join(dir, m.SHA256+".package")
	if err = os.Rename(file.Name(), target); err != nil {
		return err
	}
	b, err := json.Marshal(m)
	if err != nil {
		return err
	}
	if err = atomicWrite(filepath.Join(dir, "ready.json"), b); err != nil {
		return err
	}
	packages, _ := filepath.Glob(filepath.Join(dir, "*.package"))
	for _, p := range packages {
		if p != target && digestPattern.MatchString(strings.TrimSuffix(filepath.Base(p), ".package")) {
			os.Remove(p)
		}
	}
	return nil
}
