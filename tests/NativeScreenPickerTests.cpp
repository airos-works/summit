// Exercise the native screen permission windows with fixture device names.
#include "ui/SitePermissions.h"
#include <WebKit/WebKitContext.h>
#include <WebKit/WebKitView.h>
#include <Application.h>
#include <ListItem.h>
#include <ListView.h>
#include <Window.h>
#include <cstdio>

class ScreenPickerTest final : public BApplication {
public:
    explicit ScreenPickerTest(const char* profile)
        : BApplication("application/x-vnd.Summit-ScreenPickerTest"), fProfile(profile) { }

    int Result() const { return fResult; }

    void ReadyToRun() override
    {
        if (BWebKitInitialize() != B_OK) return Finish("WebKit initialization failed");
        fContext = std::make_shared<BWebKitContext>(nullptr, true);
        if (fContext->InitCheck() != B_OK) return Finish("Private context initialization failed");
        fService = std::make_unique<summit::SitePermissionService>(fContext, true, fProfile,
            [](const std::string&, const std::string&, std::optional<bool>, int64) { });
        AddHandler(fService.get());
        Ask(101, "Fixture A");
        Ask(102, "Fixture B");
        SetPulseRate(100000);
    }

    void Pulse() override
    {
        if (++fTicks > 50) return Finish("Timed out waiting for independent screen pickers");
        auto offered = OfferedDevices();
        switch (fStage) {
        case 0:
            if (offered != std::set<std::string>{"Fixture A", "Fixture B"}) return;
            Cancel(101);
            ++fStage;
            break;
        case 1:
            if (offered != std::set<std::string>{"Fixture B"}) return;
            Ask(103, "Fixture C");
            ++fStage;
            break;
        case 2:
            if (offered != std::set<std::string>{"Fixture B", "Fixture C"}) return;
            // Complete the later request first and deliver an old cancellation.
            Answer(103, "Fixture C");
            Cancel(101);
            ++fStage;
            break;
        case 3:
            if (offered != std::set<std::string>{"Fixture B"}) return;
            Answer(102, "Fixture B");
            ++fStage;
            break;
        case 4:
            if (!offered.empty()) return;
            if (fService->AnswerOpenPrompt(1, 0)) return Finish("A completed request is still pending");
            Finish(nullptr);
        }
    }

private:
    void Ask(uint64 id, const char* device)
    {
        BMessage request(B_WEBKIT_PERMISSION_REQUESTED);
        request.AddUInt64("identifier", id);
        request.AddString("permission", "screen");
        request.AddString("origin", "https://screen-fixture.invalid");
        request.AddString("device_id", device);
        request.AddString("device_label", device);
        fService->MessageReceived(&request);
    }

    void Cancel(uint64 id)
    {
        BMessage message(B_WEBKIT_PERMISSION_CANCELLED);
        message.AddUInt64("identifier", id);
        fService->MessageReceived(&message);
    }

    void Answer(uint64 id, const char* device)
    {
        BMessage answer('sppa');
        answer.AddUInt64("identifier", id);
        answer.AddString("permission", "screen");
        answer.AddString("origin", "https://screen-fixture.invalid");
        answer.AddInt32("which", 2);
        answer.AddString("device_id", device);
        fService->MessageReceived(&answer);
    }

    std::set<std::string> OfferedDevices()
    {
        std::set<std::string> offered;
        for (int32 i = 0; i < CountWindows(); ++i) {
            BWindow* window = WindowAt(i);
            if (!window || !window->Lock()) continue;
            auto* list = dynamic_cast<BListView*>(window->FindView("choices"));
            if (list && list->CountItems() == 1) {
                if (auto* item = dynamic_cast<BStringItem*>(list->ItemAt(0)))
                    offered.insert(item->Text());
            }
            window->Unlock();
        }
        return offered;
    }

    void Finish(const char* error)
    {
        fResult = error ? 1 : 0;
        std::fprintf(stderr, "%s\n", error ? error : "Independent screen picks, cancellation and out-of-order answers passed");
        PostMessage(B_QUIT_REQUESTED);
    }

    bool QuitRequested() override
    {
        if (fService) RemoveHandler(fService.get());
        fService.reset();
        fContext.reset();
        return true;
    }

    std::string fProfile;
    std::shared_ptr<BWebKitContext> fContext;
    std::unique_ptr<summit::SitePermissionService> fService;
    unsigned fStage = 0;
    unsigned fTicks = 0;
    int fResult = 1;
};

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    ScreenPickerTest app(argv[1]);
    app.Run();
    return app.Result();
}
