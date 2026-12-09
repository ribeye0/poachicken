package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"time"
)

func emit(data map[string]any) { json.NewEncoder(os.Stdout).Encode(data) }
func run(args []string) error {
	if len(args) == 1 && args[0] == "recover" {
		exe, err := os.Executable()
		if err != nil {
			return err
		}
		dir := filepath.Dir(exe)
		root := filepath.Dir(filepath.Dir(dir))
		if filepath.Base(dir) != "updates" || filepath.Base(filepath.Dir(dir)) != "cache" {
			return errors.New("invalid recovery location")
		}
		unlock, err := lock(filepath.Join(dir, "transfer.lock"), time.Minute)
		if err != nil {
			return err
		}
		defer unlock()
		app := filepath.Join(root, "app")
		if _, err = os.Stat(app); os.IsNotExist(err) {
			return os.Rename(filepath.Join(dir, "previous-app"), app)
		}
		return err
	}
	if len(args) < 2 {
		return errors.New("expected action and portable root")
	}
	action := args[0]
	root, err := filepath.Abs(args[1])
	if err != nil {
		return err
	}
	app := filepath.Join(root, "app")
	dir := filepath.Join(root, "cache", "updates")
	current, err := readVersion(app)
	if err != nil {
		return err
	}
	if err = os.MkdirAll(dir, 0700); err != nil {
		return err
	}
	if action == "install" {
		// The copied helper runs outside app/ so Windows can replace DLLs and EXEs.
		// Always bring the GUI back, including after a checksum or permissions failure.
		err = func() error {
			unlock, e := lock(filepath.Join(dir, "transfer.lock"), 2*time.Second)
			if e != nil {
				return e
			}
			defer unlock()
			return installAndRestart(root, dir, current)
		}()
		if err == nil {
			return nil
		}
		atomicWrite(filepath.Join(dir, "failure.txt"), []byte(err.Error()))
		cmd := exec.Command(filepath.Join(root, binary("poachicken")))
		cmd.Dir = root
		if e := cmd.Start(); e != nil {
			return e
		}
		return err
	}
	if action != "check" && action != "download" {
		return errors.New("unknown action")
	}
	feed := officialFeed()
	r, err := feed.latest()
	if err != nil {
		return err
	}
	if !newer(r.Tag, current) {
		emit(map[string]any{"event": "current"})
		return nil
	}
	m, a, err := feed.metadata(r, current)
	if err != nil {
		return err
	}
	if action == "check" {
		emit(map[string]any{"event": "available", "version": m.Version, "size": m.Size})
		return nil
	}
	if len(args) != 3 || args[2] != m.Version {
		return errors.New("release changed; check again")
	}
	unlock, err := lock(filepath.Join(dir, "transfer.lock"), 0)
	if err != nil {
		return err
	}
	defer unlock()
	// Remove partial files left by a previous interrupted download after acquiring its lock.
	leftovers, _ := filepath.Glob(filepath.Join(dir, "download-*.part"))
	for _, path := range leftovers {
		os.Remove(path)
	}
	if err = feed.download(dir, m, a); err != nil {
		return err
	}
	emit(map[string]any{"event": "ready", "version": m.Version})
	return nil
}
func main() {
	if err := run(os.Args[1:]); err != nil {
		emit(map[string]any{"event": "error", "detail": fmt.Sprint(err)})
		os.Exit(1)
	}
}
