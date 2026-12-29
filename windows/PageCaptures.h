#pragma once

#include "Browser.h"
#include "core/PageCapture.h"

namespace summit::win {

// Pictures of a page (#711, core's PageCapture.h): the visible page, all of it
// or an area, for the clipboard or a PNG file. One at a time. The bar below
// the toolbar shows the progress with Cancel, then Save and Copy.
class PageCaptures {
public:
    enum class Kind { Visible, Page, Area };
    void start(Tab&, Kind);
    std::optional<TranslationNotice> notice(const Tab&) const;
    // A button of the notice of this tab.
    void command(const Tab&, const std::string&);
    // Escape ends a capture under way; a finished one keeps its notice.
    bool escape(const Tab&);
    // The tab has another page: a capture under way ends. A finished one
    // stays with its tab until it is copied, saved or closed.
    void left(const Tab&);
    // Forgets the pictures of closed tabs.
    void tidy();

private:
    struct Job;
    using JobPointer = std::shared_ptr<Job>;
    using Step = std::function<void(const std::string&)>;
    struct Request;
    static void picture(const uint8_t*, int width, int height, int stride, void*);

    // The tab's page while the job goes on; else null.
    Tab* tabOf(const JobPointer&) const;
    void evaluate(const JobPointer&, const char* script, Step next);
    void later(const JobPointer&, unsigned milliseconds, std::function<void()>);
    void prepare(const JobPointer&);
    void pollArea(const JobPointer&);
    void measure(const JobPointer&);
    void take(const JobPointer&);
    void takeTile(const JobPointer&, size_t index);
    void taken(const JobPointer&, size_t index, const uint8_t* pixels, int width, int height, int stride);
    void encode(const JobPointer&);
    void say(const JobPointer&, std::string text, std::vector<std::pair<std::string, std::string>> buttons);
    void restore(const JobPointer&);
    void end(const JobPointer&, const wchar_t* toast = nullptr);
    void save(const JobPointer&);
    void copy(const JobPointer&);

    JobPointer fJob; // under way
    std::map<int64_t, JobPointer> fDone; // by tab
    JobPointer jobOf(const Tab&) const;
};

}
