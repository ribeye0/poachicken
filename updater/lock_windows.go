package main

import (
	"errors"
	"os"
	"syscall"
	"time"
	"unsafe"
)

var lockFileEx = syscall.NewLazyDLL("kernel32.dll").NewProc("LockFileEx")

func lock(path string, timeout time.Duration) (func(), error) {
	f, err := os.OpenFile(path, os.O_CREATE|os.O_RDWR, 0600)
	if err != nil {
		return nil, err
	}
	until := time.Now().Add(timeout)
	var ov syscall.Overlapped
	for {
		ok, _, err := lockFileEx.Call(f.Fd(), 3, 0, 1, 0, uintptr(unsafe.Pointer(&ov)))
		if ok != 0 {
			return func() { f.Close() }, nil
		}
		if err != syscall.Errno(33) || !time.Now().Before(until) {
			f.Close()
			return nil, errors.New("another Poachicken process is using this installation")
		}
		time.Sleep(100 * time.Millisecond)
	}
}
