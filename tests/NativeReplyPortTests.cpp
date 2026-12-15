// Run on Haiku. A private test port stands in for an unanswered server.
#include "ui/HaikuExit.h"

#include <OS.h>
#include <cstring>
#include <sys/wait.h>
#include <unistd.h>

static int CountReplyPorts()
{
    int count = 0;
    int32 cookie = 0;
    port_info info;
    while (get_next_port_info(getpid(), &cookie, &info) == B_OK) {
        if (std::strncmp(info.name, "tmp_rport", 9) == 0)
            ++count;
    }
    return count;
}

static int32 Send(void* target)
{
    BMessage message('test'), reply;
    return static_cast<BMessenger*>(target)->SendMessage(&message, &reply);
}

static bool Test(bool cleanup)
{
    const team_id owner = getpid();
    const port_id port = create_port(1, "Summit test receiver");
    const sem_id finish = create_sem(0, "Summit test exit");
    if (port < 0 || finish < 0) return false;
    const int before = CountReplyPorts();
    std::fflush(nullptr);
    const pid_t child = fork();
    if (child < 0) return false;
    if (!child) {
        BMessenger target;
        BMessenger::Private(target).SetTo(owner, port, B_PREFERRED_TOKEN);
        if (resume_thread(spawn_thread(Send, "test sender", B_NORMAL_PRIORITY, &target)) != B_OK)
            std::_Exit(2);
        if (acquire_sem_etc(finish, 1, B_RELATIVE_TIMEOUT, 10000000) != B_OK)
            std::_Exit(3);
        if (cleanup) summit::ExitAfterApplication(0);
        std::_Exit(0);
    }

    // The receiver must own the child's reply port before it exits.
    const bool received = port_buffer_size_etc(port, B_RELATIVE_TIMEOUT, 5000000) > 0;
    const int during = CountReplyPorts();
    release_sem(finish);
    int status = 0;
    const bool exited = waitpid(child, &status, 0) == child
        && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    const int after = CountReplyPorts();
    delete_sem(finish);
    delete_port(port);
    std::printf("%s: %d before, %d pending, %d after\n",
        cleanup ? "Summit exit" : "raw exit", before, during, after);
    return received && exited && during == before + 1 && after == before + (cleanup ? 0 : 1);
}

int main()
{
    // This team owns the control's extra port. The kernel reclaims it on exit.
    return Test(true) && Test(false) ? 0 : 1;
}
