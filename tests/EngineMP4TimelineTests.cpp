// Exercise the same MP4 used by WPT's media-source/mediasource-remove.html.
// Pass the path to media-source/mp4/test.mp4 from the pinned WPT checkout.
#include "FragmentedMP4ParserHaiku.h"
#include <algorithm>
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

using namespace SummitMP4;
using Bytes = std::vector<uint8_t>;

static size_t box(const Bytes& data, const char (&name)[5], size_t from = 0)
{
    auto it = std::search(data.begin() + from, data.end(), name, name + 4);
    assert(it != data.end() && it - data.begin() >= 4);
    return it - data.begin() - 4;
}

static void checkTiming(const Bytes& bytes, int64_t videoTime, int64_t audioTime)
{
    Parser parser;
    unsigned video = 0;
    unsigned audio = 0;
    parser.onInitSegment = [&](InitSegment&& init) {
        assert(init.movieTimescale == 1000);
        assert(init.tracks.size() == 2);
        for (auto& track : init.tracks)
            assert(track.language == 0x15c7); // eng
    };
    parser.onSample = [&](Sample&& sample) {
        switch (sample.trackID) {
        case 1:
            if (!video++) {
                assert(parser.timescaleForTrack(1) == 90000);
                assert(sample.decodeTime == videoTime && sample.presentationTime == videoTime);
            }
            break;
        case 2:
            if (!audio++) {
                assert(parser.timescaleForTrack(2) == 22050);
                assert(sample.decodeTime == audioTime && sample.presentationTime == audioTime);
            }
            break;
        default:
            assert(false);
        }
    };

    // A partial initialization segment is not a partial media segment.
    size_t segment = box(bytes, "styp");
    size_t moof = box(bytes, "moof");
    size_t next = box(bytes, "styp", segment + 8);
    assert(parser.append(bytes.data(), segment - 1));
    assert(!parser.isParsingMediaSegment());
    assert(parser.append(bytes.data() + segment - 1, 1));
    assert(!parser.isParsingMediaSegment());
    assert(parser.append(bytes.data() + segment, moof - segment));
    assert(parser.isParsingMediaSegment());
    parser.reset();
    assert(!parser.isParsingMediaSegment());

    // Even without an optional styp, both an incomplete moof and its
    // incomplete mdat must prevent mode and timestamp changes.
    assert(parser.append(bytes.data() + moof, 8));
    assert(parser.isParsingMediaSegment());
    assert(parser.append(bytes.data() + moof + 8, next - moof - 9));
    assert(parser.isParsingMediaSegment());
    assert(parser.append(bytes.data() + next - 1, 1));
    assert(!parser.isParsingMediaSegment());
    for (size_t i = next; i < bytes.size(); i += 97)
        assert(parser.append(bytes.data() + i, std::min<size_t>(97, bytes.size() - i)));
    assert(!parser.isParsingMediaSegment());
    assert(video == 193 && audio == 141);
}

static void checkWideEdit(Bytes bytes)
{
    // Promote the two video edits in this fixture to version 1. A media
    // start above 32 bits distinguishes a real 64-bit read from truncation.
    size_t video = box(bytes, "elst");
    assert(bytes[video + 8] == 0 && bytes[video + 15] == 2);
    for (size_t offset : { box(bytes, "moov"), box(bytes, "trak"), box(bytes, "edts"), video }) {
        unsigned size = 0;
        for (unsigned i = 0; i < 4; ++i)
            size = size * 256 + bytes[offset + i];
        size += 16;
        for (unsigned i = 0; i < 4; ++i)
            bytes[offset + i] = size >> (24 - 8 * i);
    }
    bytes[video + 8] = 1;
    for (unsigned i = 0; i < 2; ++i) {
        size_t entry = video + 16 + i * 20;
        bytes.insert(bytes.begin() + entry, 4, 0);
        bytes.insert(bytes.begin() + entry + 8, 4, i ? 0 : 0xff);
    }
    bytes[video + 16 + 20 + 11] = 1;
    checkTiming(bytes, 8550 - (int64_t { 1 } << 32), 0);
}

int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;
    std::ifstream stream(argv[1], std::ios::binary);
    Bytes bytes(std::istreambuf_iterator<char>(stream), { });
    assert(!bytes.empty());

    // 95 movie ticks of leading silence in the video edit list.
    checkTiming(bytes, 8550, 0);
    checkWideEdit(bytes);
    size_t video = box(bytes, "elst");
    size_t audio = box(bytes, "elst", video + 8);
    // An edit can also skip the first track ticks. Decode timestamps
    // preceding the media start must remain signed.
    bytes.at(video + 35) = 10;
    bytes.at(audio + 23) = 16;
    checkTiming(bytes, 8540, -16);

    // A truncated second entry cannot be read beyond the edit list.
    bytes.at(audio + 15) = 2;
    Parser parser;
    assert(!parser.append(bytes.data(), bytes.size()));
    std::cout << "PASS MP4 track timing, language and partial appends\n";
}
