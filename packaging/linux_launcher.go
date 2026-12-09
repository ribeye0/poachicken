// The portable entry point is a native executable so file managers can launch
// the GUI directly, including when the portable directory has been moved.
package main

import (
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"syscall"
)

func launch() error {
	self, err := os.Executable()
	if err != nil {
		return err
	}
	root := filepath.Dir(self)
	gui := filepath.Join(root, "app", "poachicken")
	if _, err := exec.LookPath(gui); err != nil {
		helper := filepath.Join(root, "cache", "updates", "install-poachicken-update")
		if _, err := exec.LookPath(helper); err == nil {
			recover := exec.Command(helper, "recover")
			recover.Stdout, recover.Stderr = os.Stdout, os.Stderr
			if err := recover.Run(); err != nil {
				return fmt.Errorf("recover portable app: %w", err)
			}
		}
	}
	return syscall.Exec(gui, append([]string{gui}, os.Args[1:]...), os.Environ())
}

func main() {
	if err := launch(); err != nil {
		fmt.Fprintln(os.Stderr, "Poachicken:", err)
		os.Exit(1)
	}
}
