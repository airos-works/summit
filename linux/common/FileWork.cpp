#include "FileWork.h"

#include <gio/gio.h>

#include <chrono>
#include <cstdlib>
#include <exception>
#include <future>
#include <map>
#include <memory>
#include <thread>
#include <utility>

namespace summit::desktop {

namespace {

// The last work asked for on each path.
std::map<std::string, std::shared_future<void>>& Running()
{
    static auto* running = new std::map<std::string, std::shared_future<void>>;
    return *running;
}

bool Finished(const std::shared_future<void>& work)
{
    return work.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

} // namespace

void WorkOnFile(const std::string& path, std::function<std::string()> work, std::function<void(std::string)> done)
{
    struct Job {
        std::function<std::string()> work;
        std::function<void(std::string)> done;
        std::string answer;
        std::promise<void> finished;
    };
    auto* job = new Job { std::move(work), std::move(done), {}, {} };
    // A link to the same file counts as the file.
    g_autofree char* real = realpath(path.c_str(), nullptr);
    auto& last = Running()[real ? real : path];
    const auto before = std::exchange(last, job->finished.get_future().share());
    std::thread([job, before] {
        if (before.valid())
            before.wait();
        try {
            job->answer = job->work();
        } catch (const std::exception& error) {
            job->answer = error.what();
        }
        job->work = nullptr;
        job->finished.set_value();
        // Not an idle source's own priority: Qt and a busy page would hold the
        // answer back for seconds.
        g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
            std::unique_ptr<Job> job(static_cast<Job*>(data));
            std::erase_if(Running(), [](const auto& entry) { return Finished(entry.second); });
            job->done(std::move(job->answer));
            return G_SOURCE_REMOVE;
        }, job, nullptr);
    }).detach();
}

void FinishFileWork(int milliseconds)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
    for (const auto& [path, work] : Running())
        work.wait_until(end);
}

std::string WriteWholeFile(const std::string& path, std::string_view contents)
{
    g_autoptr(GError) error = nullptr;
    if (g_file_set_contents_full(path.c_str(), contents.data(), static_cast<gssize>(contents.size()), G_FILE_SET_CONTENTS_CONSISTENT, 0666, &error))
        return {};
    return error->message;
}

} // namespace summit::desktop
