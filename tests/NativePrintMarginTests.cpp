// Run beside the air/OS WebKit helpers. The black square is one CSS inch.
#include <WebKit/WebKitView.h>
#include <Application.h>
#include <Window.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

class MarginTest final : public BApplication {
public:
    MarginTest() : BApplication("application/x-vnd.Summit-PrintMargins") { }
    int Result() const { return failed || index != std::size(cases); }

    void ReadyToRun() override
    {
        if (BWebKitInitialize() != B_OK) {
            PostMessage(B_QUIT_REQUESTED);
            return;
        }
        context = std::make_shared<BWebKitContext>(nullptr, true);
        window = new BWindow(BRect(40, 40, 800, 600), "Print margins", B_TITLED_WINDOW, B_ASYNCHRONOUS_CONTROLS);
        view = new BWebKitView(window->Bounds(), "page", BMessenger(this), B_FOLLOW_ALL, context);
        window->AddChild(view);
        window->Show();
        SetPulseRate(1000000);
        Next();
    }

    void Pulse() override
    {
        if (system_time() > deadline) {
            std::fprintf(stderr, "Print test timed out at case %zu\n", index);
            PostMessage(B_QUIT_REQUESTED);
        }
    }

    void MessageReceived(BMessage* message) override
    {
        if (index < std::size(cases) && message->what == B_WEBKIT_STATE_CHANGED && !printing
            && !message->GetBool("loading", true) && url == message->GetString("url", "")) {
            printing = true;
            view->DrawPagesForPrinting(BMessenger(this), index + 1, 600, 800, BRect(36, 48, 36, 48),
                cases[index].scale, 0, 1, 1, true);
        } else if (message->what == B_WEBKIT_PRINT_PAGES && printing && message->GetUInt64("identifier", 0) == index + 1) {
            if (!Check(*message))
                failed = true;
            ++index;
            Next();
        } else
            BApplication::MessageReceived(message);
    }

private:
    struct Case { const char* margin; float scale; int left, top; };
    static constexpr Case cases[] = {
        { "3cm", 1, 85, 85 }, { "3cm", 1.5f, 85, 85 }, { "3cm", .75f, 85, 85 },
        { "auto", 1.5f, 36, 48 }, { "10%25", 1.5f, 60, 80 }
    };

    void Next()
    {
        if (index == std::size(cases)) {
            if (window->Lock())
                window->Quit();
            context.reset();
            PostMessage(B_QUIT_REQUESTED);
            return;
        }
        printing = false;
        deadline = system_time() + 30000000;
        url = "data:text/html,<style>@media%20print{@page{margin:" + std::string(cases[index].margin)
            + "}}body{margin:0}div{width:1in;height:1in;background:black}</style><div></div><!--" + std::to_string(index) + "-->";
        view->LoadURL(url.c_str());
    }

    bool Check(const BMessage& reply)
    {
        const void* data = nullptr;
        ssize_t size = 0;
        int width = reply.GetInt32("width", 0), height = reply.GetInt32("height", 0);
        std::fprintf(stderr, "Result %zu %dx%d %s\n", index, width, height, reply.GetString("error", ""));
        if (reply.FindData("page", B_RAW_TYPE, &data, &size) != B_OK || width < 600 || width > 601 || height < 800 || height > 801 || size != width * height * 4)
            return false;
        int left = width, top = height, right = -1, bottom = -1;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                if (static_cast<const uint8*>(data)[(y * width + x) * 4] >= 128)
                    continue;
                left = std::min(left, x);
                top = std::min(top, y);
                right = std::max(right, x);
                bottom = std::max(bottom, y);
            }
        }
        const auto& c = cases[index];
        int w = right - left + 1, h = bottom - top + 1;
        std::fprintf(stderr, "%s at %.2f: origin %d,%d size %dx%d\n", c.margin, c.scale, left, top, w, h);
        return std::abs(left - c.left) <= 1 && std::abs(top - c.top) <= 1
            && std::abs(w - 72 * c.scale) <= 1 && std::abs(h - 72 * c.scale) <= 1;
    }

    std::shared_ptr<BWebKitContext> context;
    BWindow* window = nullptr;
    BWebKitView* view = nullptr;
    std::string url;
    bigtime_t deadline = 0;
    size_t index = 0;
    bool printing = false;
    bool failed = false;
};

int main()
{
    MarginTest test;
    test.Run();
    return test.Result();
}
