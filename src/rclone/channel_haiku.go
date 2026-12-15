// Haiku's load_image inherits the open end of a private socket. Match the
// stdio layout used by the other ports before reading any provider data.
package main

import (
	"os"
	"strconv"
	"syscall"
)

func init() {
	if len(os.Args) != 2 {
		os.Exit(2)
	}
	fd, err := strconv.Atoi(os.Args[1])
	if err != nil || fd < 3 || syscall.Dup2(fd, 0) != nil || syscall.Dup2(fd, 1) != nil {
		os.Exit(2)
	}
	null, err := syscall.Open(os.DevNull, syscall.O_WRONLY, 0)
	if err != nil || syscall.Dup2(null, 2) != nil {
		os.Exit(2)
	}
	if null != 2 {
		syscall.Close(null)
	}
	// WebKit and sync may start processes concurrently. Don't keep
	// another child's connection alive. Leave Go's own CLOEXEC files alone.
	var limit syscall.Rlimit
	if syscall.Getrlimit(syscall.RLIMIT_NOFILE, &limit) != nil || limit.Cur == syscall.RLIM_INFINITY {
		limit.Cur = 4096
	}
	for n := 3; uint64(n) < limit.Cur; n++ {
		if flags, err := syscall.Fcntl(n, syscall.F_GETFD, 0); err == nil && flags&syscall.FD_CLOEXEC == 0 {
			syscall.Close(n)
		}
	}
}
