package main

import (
	"errors"
	"os"
	"syscall"
	"time"
)

func lock(path string, timeout time.Duration) (func(), error) {
	f, err := os.OpenFile(path, os.O_CREATE|os.O_RDWR, 0600)
	if err != nil {
		return nil, err
	}
	until := time.Now().Add(timeout)
	for {
		err = syscall.Flock(int(f.Fd()), syscall.LOCK_EX|syscall.LOCK_NB)
		if err == nil {
			return func() { f.Close() }, nil
		}
		if !errors.Is(err, syscall.EWOULDBLOCK) || !time.Now().Before(until) {
			f.Close()
			return nil, errors.New("another Poachicken process is using this installation")
		}
		time.Sleep(100 * time.Millisecond)
	}
}
