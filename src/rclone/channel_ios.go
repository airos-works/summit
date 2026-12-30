//go:build ios

// iOS apps cannot spawn a helper. Keep the same per-transfer protocol
// over a socket pair and use a cancellable Go context for its lifetime.
package main

import "C"
import (
	"context"
	"os"
	"runtime/cgo"
	"sync"
)

var initialize sync.Once

//export SummitSyncStart
func SummitSyncStart(fd C.int) C.ulonglong {
	initialize.Do(configure)
	file := os.NewFile(uintptr(fd), "summit-sync")
	ctx, cancel := context.WithCancel(context.Background())
	handle := cgo.NewHandle(cancel)
	go func() {
		defer file.Close()
		defer cancel()
		serve(ctx, file, file)
	}()
	return C.ulonglong(handle)
}

//export SummitSyncStop
func SummitSyncStop(token C.ulonglong) {
	handle := cgo.Handle(token)
	defer handle.Delete()
	handle.Value().(context.CancelFunc)()
}
