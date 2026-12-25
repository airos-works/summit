// Build on the host with the engine's platform/graphics/gstreamer/eme include path.
#include "WidevineCencAndroid.h"

#include <cassert>
#include <iterator>

using namespace WebCore::WidevineCenc;
using Bytes = std::vector<uint8_t>;

static void checkPSSH()
{
    Bytes box { 0, 0, 0, 34, 'p', 's', 's', 'h', 0, 0, 0, 0 };
    box.insert(box.end(), std::begin(uuid), std::end(uuid));
    box.insert(box.end(), { 0, 0, 0, 2, 1, 2 });
    assert(std::ranges::equal(pssh(box), box));
    for (size_t length = 0; length < box.size(); ++length)
        assert(pssh(std::span(box).first(length)).empty());
    auto list = box;
    list[12] = 0;
    assert(pssh(list).empty());
    list.insert(list.end(), box.begin(), box.end());
    assert(std::ranges::equal(pssh(list), box));
    list.push_back(0);
    assert(pssh(list).empty());
    box[8] = 1;
    box[3] = 54;
    box.insert(box.begin() + 28, 20, 0);
    box[31] = 1;
    assert(std::ranges::equal(pssh(box), box));
    box[28] = 255;
    assert(pssh(box).empty());
    box[28] = 0;
    box[51] = 3;
    assert(pssh(box).empty());
}

static void checkSubsamples()
{
    Bytes pairs { 0, 5, 0, 0, 0, 2, 0, 5, 0, 0, 0, 1 };
    Bytes sample { 0, 0, 0, 3, 0x65, 0xab, 0xcd, 0, 0, 0, 2, 0x06, 0xef };
    Subsamples layout;
    assert(layout.parse(pairs, 2, sample.size()));
    assert(layout.convertNALs(sample));
    assert((sample == Bytes { 0, 0, 0, 1, 0x65, 0xab, 0xcd, 0, 0, 0, 1, 0x06, 0xef }));
    assert(!Subsamples().parse(pairs, 3, sample.size()));
    assert(!Subsamples().parse(pairs, 2, sample.size() + 1));
    assert(!Subsamples().parse(pairs, 2, sample.size() - 1));
    assert(!Subsamples().parse(pairs, SIZE_MAX, sample.size()));
    sample[3] = 2; // The next length would overlap ciphertext.
    assert(!layout.convertNALs(sample));
    sample[3] = 255;
    assert(!layout.convertNALs(sample));
    sample[3] = 0;
    assert(!layout.convertNALs(sample));
}

static void checkAAC()
{
    Subsamples whole;
    assert(whole.parse({ }, 0, 483));
    assert(whole.clear == std::vector<size_t> { 0 });
    assert(whole.encrypted == std::vector<size_t> { 483 });
    assert(!Subsamples().parse({ }, 0, 0));
    assert(!Subsamples().parse({ }, 0, SIZE_MAX));
    assert(!Subsamples().parse({ }, 1, 483));
    assert(!Subsamples().parse(Bytes { 0, 0, 0, 0, 1, 227 }, 0, 483));
    Bytes nal { 0, 0, 0, 1, 0x65 };
    assert(!whole.convertNALs(nal));

    assert(validAAC(Bytes { 0x11, 0x90, 0x56, 0xe5, 0x00 })); // AAC-LC
    assert(validAAC(Bytes { 0x11, 0xb0 })); // 5.1
    assert(validAAC(Bytes { 0x29, 0x90 })); // HE-AAC
    assert(validAAC(Bytes { 0xe9, 0x90 })); // HE-AAC v2
    assert(!validAAC(Bytes { 0x11 }));
    assert(!validAAC(Bytes { 0x09, 0x90 })); // AAC Main
    assert(!validAAC(Bytes(65, 0x11)));
}

static void checkHEVC()
{
    Bytes config(23, 0);
    config[0] = 1;
    config[21] = 0xff;
    config[22] = 2;
    Bytes arrays { 0xa0, 0, 1, 0, 2, 0x40, 1, 0xa1, 0, 2, 0, 1, 0x42, 0, 2, 0x44, 7 };
    config.insert(config.end(), arrays.begin(), arrays.end());
    Bytes sets;
    assert(parameterSetsHEVC(config, sets));
    assert((sets == Bytes { 0, 0, 0, 1, 0x40, 1, 0, 0, 0, 1, 0x42, 0, 0, 0, 1, 0x44, 7 }));
    for (size_t length = 0; length < config.size(); ++length) {
        Bytes partial;
        assert(!parameterSetsHEVC(std::span(config).first(length), partial));
    }
    config[21] = 0xfd; // two-byte lengths
    assert(!parameterSetsHEVC(config, sets));
}

static void checkAVC()
{
    Bytes config { 1, 66, 0, 30, 255, 225, 0, 2, 0x67, 42, 1, 0, 1, 0x68 };
    std::array<Bytes, 2> sets;
    assert(parameterSets(config, sets));
    assert((sets[0] == Bytes { 0, 0, 0, 1, 0x67, 42 }));
    assert((sets[1] == Bytes { 0, 0, 0, 1, 0x68 }));
    for (size_t length = 0; length < config.size(); ++length) {
        std::array<Bytes, 2> partial;
        assert(!parameterSets(std::span(config).first(length), partial));
    }
    config[4] = 254;
    assert(!parameterSets(config, sets));
}

int main()
{
    checkPSSH();
    checkSubsamples();
    checkAAC();
    checkAVC();
    checkHEVC();
}
