#include "StartGuard.h"

#include "core/LogText.h"

#include <epoxy/egl.h>
#include <epoxy/gl.h>
#include <glib.h>
#include <wpe/webkit.h>

#include <atomic>
#include <barrier>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <execinfo.h>
#include <fcntl.h>
#include <filesystem>
#include <iterator>
#include <linux/close_range.h>
#include <pthread.h>
#include <string>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <thread>
#include <ucontext.h>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace summit::desktop {

namespace {

constexpr const char* kSecondStart = "SUMMIT_SECOND_START";
constexpr const char* kMesaVendor = "/usr/share/glvnd/egl_vendor.d/50_mesa.json";
constexpr unsigned kGuardedSeconds = 10;
constexpr int kFiles = 8192;
rlimit sFilesBefore { };

constexpr int kCrashes[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGSYS };

std::atomic<bool> sGuarded { false };
// Made before anything can crash: the handler must not allocate.
std::vector<std::string> sStrings;
std::vector<char*> sArguments, sEnvironment;
char sProgram[4096];

// Until the kernel writes the core dump of this process's parent: its other threads stand still from then on.
void WaitForCoreDumpOf(pid_t parent)
{
    // Without the C library's printf(), which a crashed process may hold locked.
    char path[32] = "/proc/", digits[12];
    size_t length = 6, count = 0;
    for (auto number = parent; number; number /= 10)
        digits[count++] = '0' + number % 10;
    while (count)
        path[length++] = digits[--count];
    memcpy(path + length, "/status", 8);
    for (int i = 0; i < 400 && getppid() == parent; ++i) {
        char status[4096];
        ssize_t size = -1;
        if (int file = open(path, O_RDONLY | O_CLOEXEC); file >= 0) {
            size = read(file, status, sizeof(status));
            close(file);
        }
        if (size > 0 && memmem(status, size, "CoreDumping:\t1", 14))
            return;
        timespec pause { 0, 5'000'000 };
        nanosleep(&pause, nullptr);
    }
}

// The note of a crash (core/CrashReport.h), which the next start asks about: made here, in a copy of the crashed process,
// with nothing that allocates or locks. An unwinder that stands still after all ends with the alarm.
char sNotePath[4096]; // "…/crash-", completed below; empty: no notes
size_t sNoteLength = 0;
char sNoteVersion[96];

struct NoteWriter {
    int file;
    char buffer[4096];
    size_t used = 0;
    void flush()
    {
        for (size_t written = 0; written < used;) {
            const auto count = write(file, buffer + written, used - written);
            if (count <= 0)
                break;
            written += count;
        }
        used = 0;
    }
    void add(const char* text, size_t length)
    {
        for (size_t i = 0; i < length; ++i) {
            if (used == sizeof(buffer))
                flush();
            buffer[used++] = text[i];
        }
    }
    void add(const char* text) { add(text, strlen(text)); }
    void number(uint64_t value, unsigned base)
    {
        char digits[24];
        size_t count = 0;
        do
            digits[count++] = "0123456789abcdef"[value % base];
        while (value /= base);
        while (count)
            add(&digits[--count], 1);
    }
};

void WriteCrashNote(int signal, siginfo_t* info, void* context, pid_t crashed)
{
    // Its handlers are this process's too: a second fault here just ends the copy.
    for (int each : kCrashes)
        ::signal(each, SIG_DFL);
    prctl(PR_SET_DUMPABLE, 0);
    ::signal(SIGALRM, SIG_DFL);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, nullptr);
    alarm(5);

    char path[sizeof(sNotePath) + 32];
    memcpy(path, sNotePath, sNoteLength);
    size_t length = sNoteLength, count = 0;
    char digits[12];
    for (auto number = crashed; number; number /= 10)
        digits[count++] = '0' + number % 10;
    while (count)
        path[length++] = digits[--count];
    memcpy(path + length, ".note", 6);
    const int file = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (file < 0)
        return;
    NoteWriter note { file, { } };
    note.add("summit-crash 1\nversion ");
    note.add(sNoteVersion);
    note.add("\nsignal ");
    note.number(signal, 10);
    if (info && info->si_code > 0 && (signal == SIGSEGV || signal == SIGBUS)) {
        note.add("\naddress ");
        note.number(reinterpret_cast<uintptr_t>(info->si_addr), 16);
    }
    note.add("\n");
    uintptr_t at = 0;
    if (auto* state = static_cast<ucontext_t*>(context)) {
#if defined(__x86_64__)
        at = state->uc_mcontext.gregs[REG_RIP];
#elif defined(__aarch64__)
        at = state->uc_mcontext.pc;
#endif
    }
    // The list of files first: without it the frames say nothing.
    if (const int maps = open("/proc/self/maps", O_RDONLY | O_CLOEXEC); maps >= 0) {
        char part[4096];
        bool lineStart = true;
        for (ssize_t size; (size = read(maps, part, sizeof(part))) > 0;) {
            for (ssize_t i = 0; i < size; ++i) {
                if (lineStart)
                    note.add("map ");
                lineStart = part[i] == '\n';
                note.add(&part[i], 1);
            }
        }
        close(maps);
    }
    void* frames[80];
    const int found = backtrace(frames, std::size(frames));
    // The crashed function, then its callers: what comes before it is this handler.
    int first = 0;
    while (first < found && reinterpret_cast<uintptr_t>(frames[first]) != at)
        ++first;
    if (at) {
        note.add("frame ");
        note.number(at, 16);
        note.add("\n");
    }
    for (int i = first == found ? 0 : first + 1; i < found; ++i) {
        note.add("frame ");
        note.number(reinterpret_cast<uintptr_t>(frames[i]), 16);
        note.add("\n");
    }
    note.add("end\n");
    note.flush();
    close(file);
}

void PrepareCrashNotes()
{
    const auto folder = CrashNoteFolder();
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error)
        return;
    const auto beginning = (folder / "crash-").string();
    if (beginning.size() >= sizeof(sNotePath))
        return;
    memcpy(sNotePath, beginning.data(), beginning.size());
    sNoteLength = beginning.size();
    snprintf(sNoteVersion, sizeof(sNoteVersion), "%s, WebKit %u.%u.%u", SUMMIT_VERSION, webkit_get_major_version(), webkit_get_minor_version(), webkit_get_micro_version());
    // Its first call loads the unwinder, which a crashed process should not.
    void* frame[1];
    backtrace(frame, 1);
    // The main thread's stack may be what ran out.
    static char stack[64 * 1024];
    stack_t alternate { };
    alternate.ss_sp = stack;
    alternate.ss_size = sizeof(stack);
    sigaltstack(&alternate, nullptr);
}

// The kernel closes a crashed process's connections when its core dump is written, which takes systemd-coredump seconds:
// the window stood still for as long (#845). A copy of this process ends them as soon as the dump has begun. Not
// earlier: Qt's and GTK's threads end a process without the dump when the desktop closes its connection.
void Crash(int signal, siginfo_t* info, void* context)
{
    auto parent = getpid();
    if (sNoteLength && !_Fork()) {
        WriteCrashNote(signal, info, context, parent);
        _exit(0);
    }
    if (!_Fork()) {
        WaitForCoreDumpOf(parent);
        for (int descriptor = STDERR_FILENO + 1; descriptor < kFiles; ++descriptor)
            shutdown(descriptor, SHUT_RDWR);
        _exit(0);
    }
    ::signal(signal, SIG_DFL);
    // A fault happens again on return, with its address for the report. Others (abort(), a trap, kill) are sent again.
    if (!info || info->si_code <= 0 || signal == SIGTRAP || signal == SIGSYS)
        raise(signal);
}

void StartAgain(int signal, siginfo_t* info, void* context)
{
    if (!sGuarded.exchange(false)) {
        Crash(signal, info, context);
        return;
    }
    static const char message[] = "Summit: crashed while starting; starting once more, with a check of the graphics driver\n";
    [[maybe_unused]] auto written = write(STDERR_FILENO, message, sizeof(message) - 1);
    // The new program would inherit the blocked signal.
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, nullptr);
    // A copy of this process crashes as this one would have, so that the system records the crash. It is not this
    // process's child: nothing would wait for it. Its files are closed first: while the crash is written, the session
    // bus would take it for a running Summit, and the new one would hand it its pages and end.
    if (auto child = _Fork(); !child) {
        syscall(SYS_close_range, 3u, ~0u, 0);
        if (!_Fork()) {
            ::signal(signal, SIG_DFL);
            raise(signal);
        }
        _exit(0);
    } else if (child > 0)
        waitpid(child, nullptr, 0);
    syscall(SYS_close_range, 3u, ~0u, CLOSE_RANGE_CLOEXEC);
    // By its path: the process is called "exe" otherwise.
    execve(sProgram, sArguments.data(), sEnvironment.data());
    execve("/proc/self/exe", sArguments.data(), sEnvironment.data());
    ::signal(signal, SIG_DFL);
}

// In a process of its own, which the driver may crash.
bool ContextsWork(bool testing)
{
    // Testing switches only count with --testing (#411); GateSandboxSwitches() comes later.
    if (testing && getenv("SUMMIT_TEST_START_BROKEN"))
        raise(SIGSEGV);
    auto display = eglGetPlatformDisplayEXT(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (!display || !eglInitialize(display, nullptr, nullptr))
        return true; // Not this problem.
    // As many as a window with its first page takes (three channels for each thread), all at the same time: the crash
    // gave back what this process had, so that one alone still finds room.
    constexpr unsigned kContexts = 6;
    std::atomic<bool> works { true };
    std::barrier allMade(kContexts);
    std::vector<std::thread> threads;
    for (unsigned i = 0; i < kContexts; ++i) {
        threads.emplace_back([&] {
            eglBindAPI(EGL_OPENGL_ES_API);
            const EGLint attributes[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
            auto context = eglCreateContext(display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attributes);
            if (!context || !eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context))
                works = false;
            else {
                // The driver gives a context it has no channel for without an error, but no memory in it, and draws
                // nothing with it (GLContext::currentContextDrawsSummit() in the engine is the same test).
                const unsigned char data[16] = { };
                GLuint buffer = 0, texture = 0, framebuffer = 0;
                glGenBuffers(1, &buffer);
                glBindBuffer(GL_ARRAY_BUFFER, buffer);
                glBufferData(GL_ARRAY_BUFFER, sizeof(data), data, GL_STATIC_DRAW);
                if (glGetError() == GL_OUT_OF_MEMORY)
                    works = false;
                glGenTextures(1, &texture);
                glBindTexture(GL_TEXTURE_2D, texture);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glGenFramebuffers(1, &framebuffer);
                glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
                glClearColor(1, 0, 1, 1);
                glClear(GL_COLOR_BUFFER_BIT);
                unsigned char pixel[4] = { };
                glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
                if (pixel[0] != 255 || pixel[1] || pixel[2] != 255)
                    works = false;
            }
            allMade.arrive_and_wait();
        });
    }
    for (auto& thread : threads)
        thread.join();
    return works;
}

bool DriverWorks(bool testing)
{
    auto child = fork();
    if (child < 0)
        return true;
    if (!child) {
        for (int signal : kCrashes)
            ::signal(signal, SIG_DFL);
        // The driver's crash here is an answer, not one to report.
        prctl(PR_SET_DUMPABLE, 0);
        alarm(10);
        _exit(ContextsWork(testing) ? 0 : 1);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) { }
    return WIFEXITED(status) && !WEXITSTATUS(status);
}

} // namespace

void AllowManyFiles()
{
    rlimit limit { };
    if (getrlimit(RLIMIT_NOFILE, &limit) || limit.rlim_cur == RLIM_INFINITY || limit.rlim_cur >= kFiles)
        return;
    sFilesBefore = limit;
    limit.rlim_cur = limit.rlim_max == RLIM_INFINITY || limit.rlim_max > kFiles ? kFiles : limit.rlim_max;
    if (setrlimit(RLIMIT_NOFILE, &limit)) {
        fprintf(stderr, "Summit: the limit of open files stays as it is: %s\n", log::Plain(strerror(errno)));
        return;
    }
    // GLib forks for other programs. The engine's processes and tor come from posix_spawn(), which leaves this out.
    pthread_atfork(nullptr, nullptr, [] { setrlimit(RLIMIT_NOFILE, &sFilesBefore); });
}

std::filesystem::path CrashNoteFolder()
{
    return std::filesystem::path(g_get_user_data_dir()) / "summit" / "crashes";
}

void GuardStart(int argc, char** argv)
{
    // Before the engine's handlers, which pass on what is not theirs.
    struct sigaction crash { };
    crash.sa_sigaction = Crash;
    crash.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigfillset(&crash.sa_mask);
    for (int signal : kCrashes)
        sigaction(signal, &crash, nullptr);
    PrepareCrashNotes();

    if (getenv(kSecondStart)) {
        // The only second start: a crash of this one ends it.
        unsetenv(kSecondStart);
        bool testing = false;
        for (int i = 1; i < argc; ++i)
            testing |= !strcmp(argv[i], "--testing");
        if (DriverWorks(testing)) {
            fprintf(stderr, "Summit: the graphics driver works; drawing with it as before\n");
            return;
        }
        if (access(kMesaVendor, R_OK))
            fprintf(stderr, "Summit: the graphics driver makes no context that works, and Mesa's EGL is not installed\n");
        else {
            fprintf(stderr, "Summit: the graphics driver makes no context that works (too many programs or tabs draw with this card?); "
                "drawing in software until Summit is started again\n");
            setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
            setenv("__EGL_VENDOR_LIBRARY_FILENAMES", kMesaVendor, 1);
            setenv("GDK_DISABLE", "vulkan", 0);
        }
        return;
    }
    if (access("/proc/driver/nvidia/version", F_OK))
        return;

    for (int i = 0; i < argc; ++i)
        sStrings.push_back(argv[i]);
    for (char** variable = environ; *variable; ++variable)
        sStrings.push_back(*variable);
    sStrings.push_back(std::string(kSecondStart) + "=1");
    for (size_t i = 0; i < sStrings.size(); ++i)
        (i < static_cast<size_t>(argc) ? sArguments : sEnvironment).push_back(sStrings[i].data());
    sArguments.push_back(nullptr);
    sEnvironment.push_back(nullptr);

    [[maybe_unused]] auto length = readlink("/proc/self/exe", sProgram, sizeof(sProgram) - 1);

    sGuarded = true;
    struct sigaction action { };
    action.sa_sigaction = StartAgain;
    action.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &action, nullptr);
    sigaction(SIGBUS, &action, nullptr);
    // The handler stays (the engine may have put its own before it) and lets later crashes through.
    g_timeout_add_seconds(kGuardedSeconds, +[](gpointer) -> gboolean {
        sGuarded = false;
        return G_SOURCE_REMOVE;
    }, nullptr);
}

} // namespace summit::desktop
