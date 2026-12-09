package main

import (
	"archive/tar"
	"archive/zip"
	"compress/gzip"
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path"
	"path/filepath"
	"runtime"
	"strings"
	"time"
)

func binary(name string) string {
	if runtime.GOOS == "windows" {
		return name + ".exe"
	}
	return name
}
func readVersion(app string) (string, error) {
	b, err := os.ReadFile(filepath.Join(app, "VERSION"))
	if err != nil {
		return "", err
	}
	v := strings.TrimSpace(string(b))
	if !versionPattern.MatchString(v) {
		return "", errors.New("invalid application version")
	}
	return v, nil
}

// Only regular files below the release's app/ directory belong to the update.
// The root launcher, models and user data never enter the replacement tree.
type unpacker struct {
	dir   string
	bytes int64
	files int
}

func (u *unpacker) target(name string) (string, error) {
	prefix := packageBase() + "/app/"
	if !strings.HasPrefix(name, prefix) {
		return "", nil
	}
	rel := strings.TrimPrefix(name, prefix)
	if rel == "" {
		return "", nil
	}
	if strings.ContainsAny(rel, "\\:\x00") || path.Clean(rel) != rel || !filepath.IsLocal(filepath.FromSlash(rel)) {
		return "", errors.New("invalid archive path")
	}
	u.files++
	if u.files > 50000 {
		return "", errors.New("too many archive entries")
	}
	return filepath.Join(u.dir, filepath.FromSlash(rel)), nil
}
func (u *unpacker) write(dst string, r io.Reader, size int64, mode os.FileMode) error {
	if size < 0 || size > maxPackage || u.bytes+size > 4<<30 {
		return errors.New("oversize archive")
	}
	u.bytes += size
	if err := os.MkdirAll(filepath.Dir(dst), 0755); err != nil {
		return err
	}
	perm := os.FileMode(0644)
	if mode&0111 != 0 {
		perm = 0755
	}
	f, err := os.OpenFile(dst, os.O_CREATE|os.O_EXCL|os.O_WRONLY, perm)
	if err != nil {
		return err
	}
	n, err := io.Copy(f, io.LimitReader(r, size+1))
	ce := f.Close()
	if err != nil {
		return err
	}
	if n != size {
		return io.ErrUnexpectedEOF
	}
	return ce
}
func extract(file *os.File, m manifest, dir string) error {
	hash := sha256.New()
	n, err := io.Copy(hash, io.LimitReader(file, m.Size+1))
	if err != nil {
		return err
	}
	if n != m.Size || hex.EncodeToString(hash.Sum(nil)) != m.SHA256 {
		return errors.New("cached package checksum mismatch")
	}
	if _, err = file.Seek(0, 0); err != nil {
		return err
	}
	u := unpacker{dir: dir}
	if strings.HasSuffix(m.Name, ".zip") {
		z, err := zip.NewReader(file, m.Size)
		if err != nil {
			return err
		}
		for _, entry := range z.File {
			dst, err := u.target(strings.TrimSuffix(entry.Name, "/"))
			if err != nil {
				return err
			}
			if dst == "" || entry.FileInfo().IsDir() {
				continue
			}
			if !entry.Mode().IsRegular() {
				return errors.New("unexpected ZIP entry")
			}
			r, err := entry.Open()
			if err != nil {
				return err
			}
			err = u.write(dst, r, int64(entry.UncompressedSize64), entry.Mode())
			r.Close()
			if err != nil {
				return err
			}
		}
	} else {
		gz, err := gzip.NewReader(file)
		if err != nil {
			return err
		}
		defer gz.Close()
		tr := tar.NewReader(gz)
		for {
			h, err := tr.Next()
			if err == io.EOF {
				break
			}
			if err != nil {
				return err
			}
			dst, err := u.target(strings.TrimSuffix(h.Name, "/"))
			if err != nil {
				return err
			}
			if dst == "" || h.Typeflag == tar.TypeDir {
				continue
			}
			if h.Typeflag != tar.TypeReg {
				return errors.New("unexpected TAR entry")
			}
			if err = u.write(dst, tr, h.Size, h.FileInfo().Mode()); err != nil {
				return err
			}
		}
	}
	v, err := readVersion(dir)
	if err != nil || v != m.Version {
		return errors.New("unexpected packaged version")
	}
	for _, name := range []string{"poachicken", "poachicken-cli", "poachicken-cli-cpu", "poachicken-update", "ffmpeg", "ffprobe", "opencc"} {
		s, err := os.Stat(filepath.Join(dir, binary(name)))
		if err != nil || !s.Mode().IsRegular() || s.Size() == 0 {
			return fmt.Errorf("missing component: %s", name)
		}
	}
	return nil
}

func install(root, dir, current string) error {
	m, err := loadReady(dir, current)
	if err != nil {
		return err
	}
	stage, err := os.MkdirTemp(dir, "stage-*")
	if err != nil {
		return err
	}
	defer os.RemoveAll(stage)
	file, err := os.Open(filepath.Join(dir, m.SHA256+".package"))
	if err != nil {
		return err
	}
	err = extract(file, m, stage)
	file.Close()
	if err != nil {
		return err
	}
	// Every GUI and CLI (including independent batch workers) holds a shared lease.
	release, err := lock(filepath.Join(root, "cache", "runtime.lock"), 12*time.Second)
	if err != nil {
		return err
	}
	defer release()
	app := filepath.Join(root, "app")
	v, err := readVersion(app)
	if err != nil || v != current {
		return errors.New("installed version has changed")
	}
	// Test the staged GUI and plugins before making the old installation unavailable.
	if err = health(stage, m.Version); err != nil {
		return fmt.Errorf("new version failed startup check: %w", err)
	}
	backup := filepath.Join(dir, "previous-app")
	if err = os.RemoveAll(backup); err != nil {
		return err
	}
	if err = os.Rename(app, backup); err != nil {
		return err
	}
	if err = os.Rename(stage, app); err != nil {
		if recovery := os.Rename(backup, app); recovery != nil {
			return fmt.Errorf("%v; previous version in %s: %w", err, backup, recovery)
		}
		return err
	}
	if err = health(app, m.Version); err != nil {
		if undo := os.Rename(app, stage); undo != nil {
			return undo
		}
		if undo := os.Rename(backup, app); undo != nil {
			return undo
		}
		return err
	}
	return nil
}
func health(app, version string) error {
	cmd := exec.Command(filepath.Join(app, binary("poachicken")), "--update-health", version)
	cmd.Dir = app
	if err := cmd.Start(); err != nil {
		return err
	}
	done := make(chan error, 1)
	go func() { done <- cmd.Wait() }()
	select {
	case err := <-done:
		return err
	case <-time.After(25 * time.Second):
		cmd.Process.Kill()
		<-done
		return errors.New("startup timeout")
	}
}

// Confirm that the real main window opened before consuming the downloaded update.
// Launch the GUI directly so a failed startup can be stopped without leaving a child behind.
func startUpdatedGUI(root, dir string) error {
	token := make([]byte, 16)
	if _, err := rand.Read(token); err != nil {
		return err
	}
	nonce := hex.EncodeToString(token)
	marker := filepath.Join(dir, "start-"+nonce+".ok")
	defer os.Remove(marker)
	cmd := exec.Command(filepath.Join(root, "app", binary("poachicken")))
	cmd.Dir = root
	cmd.Env = append(os.Environ(), "POACHICKEN_UPDATE_STARTUP="+nonce)
	if err := cmd.Start(); err != nil {
		return err
	}
	done := make(chan error, 1)
	go func() { done <- cmd.Wait() }()
	tick := time.NewTicker(100 * time.Millisecond)
	defer tick.Stop()
	limit := time.NewTimer(45 * time.Second)
	defer limit.Stop()
	for {
		select {
		case <-tick.C:
			if _, err := os.Stat(marker); err == nil {
				return nil
			}
		case <-done:
			if _, err := os.Stat(marker); err == nil {
				return nil
			}
			return errors.New("updated GUI closed before opening its window")
		case <-limit.C:
			cmd.Process.Kill()
			<-done
			return errors.New("updated GUI startup timeout")
		}
	}
}

func installAndRestart(root, dir, current string) error {
	m, err := loadReady(dir, current)
	if err != nil {
		return err
	}
	if err = install(root, dir, current); err != nil {
		return err
	}
	if err = startUpdatedGUI(root, dir); err != nil {
		unlock, lockErr := lock(filepath.Join(root, "cache", "runtime.lock"), 12*time.Second)
		if lockErr != nil {
			return fmt.Errorf("startup failed; previous version in %s: %w", filepath.Join(dir, "previous-app"), lockErr)
		}
		defer unlock()
		failed, e := os.MkdirTemp(dir, "failed-*")
		if e != nil {
			return e
		}
		os.Remove(failed)
		app := filepath.Join(root, "app")
		if e = os.Rename(app, failed); e != nil {
			return e
		}
		if e = os.Rename(filepath.Join(dir, "previous-app"), app); e != nil {
			return e
		}
		os.RemoveAll(failed)
		return err
	}
	os.Remove(filepath.Join(dir, "ready.json"))
	os.Remove(filepath.Join(dir, m.SHA256+".package"))
	return nil
}
