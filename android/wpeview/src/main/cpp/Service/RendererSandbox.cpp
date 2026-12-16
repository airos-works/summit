#include "RendererSandbox.h"

#include <cerrno>
#include <cstddef>
#include <iterator>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace RendererSandbox {

#if defined(__aarch64__)
constexpr unsigned architecture = AUDIT_ARCH_AARCH64;
#elif defined(__x86_64__)
constexpr unsigned architecture = AUDIT_ARCH_X86_64;
#else
#error Add a renderer policy for this ABI
#endif

// WebKit speaks to the other processes over local IPC. Android isolates
// the app data and permissions. Also deny network sockets, new programs,
// process tracing and kernel interfaces that web content does not need.
constexpr unsigned denied = SECCOMP_RET_ERRNO | EPERM;
#define DENY_CALL(name) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_##name, 0, 1), BPF_STMT(BPF_RET | BPF_K, denied)
#define ARGUMENT_ZERO BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args[0]))

bool install()
{
    sock_filter policy[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, architecture, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)),
#if defined(__x86_64__)
        // Summit ships only the native x86-64 ABI.
        BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, 0x40000000, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, denied),
        DENY_CALL(fork),
        DENY_CALL(vfork),
#endif
        DENY_CALL(execve),
        DENY_CALL(execveat),
        DENY_CALL(ptrace),
        DENY_CALL(process_vm_readv),
        DENY_CALL(process_vm_writev),
        DENY_CALL(unshare),
        DENY_CALL(setns),
        DENY_CALL(keyctl),
        DENY_CALL(add_key),
        DENY_CALL(request_key),
        DENY_CALL(perf_event_open),
        DENY_CALL(bpf),
        DENY_CALL(userfaultfd),
        DENY_CALL(io_uring_setup),
        DENY_CALL(io_uring_register),
        DENY_CALL(io_uring_enter),

        // pthread_create uses clone with CLONE_THREAD. Ask libc to use
        // that interface so the flags are available to the filter.
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone3, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone, 0, 4),
        ARGUMENT_ZERO,
        BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, CLONE_THREAD, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, denied),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),

        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_socket, 1, 0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_socketpair, 0, 3),
        ARGUMENT_ZERO,
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, denied),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    sock_fprog program { static_cast<unsigned short>(std::size(policy)), policy };
    // ART and binder threads exist before Service.onCreate. Restrict every
    // thread together. A positive return identifies an unsynchronised thread.
    return !prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)
        && !syscall(__NR_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_TSYNC, &program);
}

#undef DENY_CALL
#undef ARGUMENT_ZERO

} // namespace RendererSandbox
