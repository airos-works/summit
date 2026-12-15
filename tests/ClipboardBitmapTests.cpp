// Native check for tests/fixtures/clipboard.html's write(image) and Copy Image.
// Run in a test session immediately after copying. Leaves the clipboard alone.
#include <Application.h>
#include <Bitmap.h>
#include <ByteOrder.h>
#include <Clipboard.h>
#include <DataIO.h>
#include <Message.h>
#include <TranslationUtils.h>
#include <TranslatorFormats.h>
#include <TranslatorRoster.h>
#include <cstdio>
#include <cstring>
#include <memory>

static bool Check(const char* name, const BBitmap& bitmap)
{
    if (bitmap.InitCheck() != B_OK) return false;
    const auto bounds = bitmap.Bounds();
    std::printf("%s %ld x %ld, %ld bytes per row\n", name, long(bounds.IntegerWidth() + 1),
        long(bounds.IntegerHeight() + 1), long(bitmap.BytesPerRow()));
    if (bounds != BRect(0, 0, 63, 47)) return false;
    BBitmap pixels(bounds, B_RGBA32);
    if (pixels.InitCheck() != B_OK || pixels.ImportBits(&bitmap) != B_OK) return false;
    // White rectangle on green. Check every row so cropping or stretching a
    // square icon to match the PNG header cannot pass.
    for (int y = 0; y < 48; ++y) {
        auto* row = static_cast<const uint8*>(pixels.Bits()) + y * pixels.BytesPerRow();
        for (int x = 0; x < 64; ++x) {
            const bool white = x >= 16 && x < 48 && y >= 12 && y < 36;
            const uint8* p = row + 4 * x;
            if (p[0] != (white ? 255 : 0x77) || p[1] != (white ? 255 : 0xaa)
                || p[2] != (white ? 255 : 0x22) || p[3] != 255) {
                std::fprintf(stderr, "%s pixel mismatch at %d,%d\n", name, x, y);
                return false;
            }
        }
    }
    return true;
}

int main()
{
    BApplication app("application/x-vnd.Summit-ClipboardBitmapTests");
    if (!be_clipboard || !be_clipboard->Lock()) return 1;
    BMessage data;
    if (auto* clipboard = be_clipboard->Data()) data = *clipboard;
    be_clipboard->Unlock();
    const void* png = nullptr;
    ssize_t size = 0;
    BMessage archive;
    if (data.FindData("image/png", B_MIME_TYPE, &png, &size) != B_OK || size < 24
        || std::memcmp(png, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16)
        || data.FindMessage("image/bitmap", &archive) != B_OK) {
        std::fprintf(stderr, "Copy the image from tests/fixtures/clipboard.html first.\n");
        return 1;
    }
    uint32 dimensions[2];
    std::memcpy(dimensions, static_cast<const uint8*>(png) + 16, sizeof(dimensions));
    const auto width = B_BENDIAN_TO_HOST_INT32(dimensions[0]);
    const auto height = B_BENDIAN_TO_HOST_INT32(dimensions[1]);
    std::printf("PNG %lu x %lu (%ld bytes)\n", (unsigned long)width, (unsigned long)height, long(size));
    BMemoryIO input(png, size);
    translator_info info {};
    BTranslatorRoster* roster = BTranslatorRoster::Default();
    // Diagnostic only. On older systems the default translator gets this
    // wrong, but Summit must still supply the correct archive.
    if (roster && roster->Identify(&input, nullptr, &info, 0, nullptr, B_TRANSLATOR_BITMAP) == B_OK) {
        std::printf("Default translator identified %s (%s)\n", info.name, info.MIME);
        input.Seek(0, SEEK_SET);
        std::unique_ptr<BBitmap> decoded(BTranslationUtils::GetBitmap(&input));
        if (!decoded || !Check("GetBitmap", *decoded))
            std::printf("The default translation differs from the test image.\n");
    }
    return width == 64 && height == 48 && Check("image/bitmap", BBitmap(&archive)) ? 0 : 1;
}
