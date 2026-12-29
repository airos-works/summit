#include "DashManifestHaiku.h"
#include <cassert>
#include <iostream>
#include <fstream>
#include <random>
using namespace SummitDASH;
static std::string wrap(const std::string& address, const std::string& attributes = "")
{
    return "<MPD xmlns='urn:mpeg:dash:schema:mpd:2011' mediaPresentationDuration='PT10S' " + attributes
        + "><BaseURL>media/</BaseURL><Period><AdaptationSet mimeType='video/mp4' codecs='avc1.42c01e'>" + address
        + "<Representation id='low' bandwidth='200000' width='320' height='180'/><Representation id='high' bandwidth='800000' width='640' height='360'/>"
        + "</AdaptationSet></Period></MPD>";
}
// The indexes at the start of a file: sums of the file's own 64-bit numbers.
static std::string bytes(uint64_t value, unsigned size)
{
    std::string result;
    while (size--) result += char(value >> 8 * size);
    return result;
}
static bool indexed(SummitDASH::Representation& representation, SummitDASH::Container container, const std::string& initialization,
    const std::string& index, uint64_t first = 1000, uint64_t initializationFirst = 0)
{
    representation = {};
    representation.container = container;
    representation.initialization = {"https://example.test/v", SummitDASH::ByteRange {initializationFirst, initializationFirst + 999}, nullptr};
    representation.index = SummitDASH::Resource {"https://example.test/v", SummitDASH::ByteRange {first, first + 999}, nullptr};
    std::string error;
    const bool ok = SummitDASH::indexSegments(representation, 20, {initialization.begin(), initialization.end()}, {index.begin(), index.end()}, error);
    assert(ok ? !representation.segments.empty() : representation.segments.empty() && !error.empty());
    return ok;
}
static void indexes()
{
    SummitDASH::Representation rep;
    const auto MP4 = SummitDASH::Container::MP4, WebM = SummitDASH::Container::WebM;
    // Two references of 100 bytes and 10 ticks each; the box has 64 bytes.
    auto sidx = [](uint64_t time, uint64_t offset) {
        return bytes(64, 4) + "sidx" + bytes(1, 1) + bytes(0, 3) + bytes(1, 4) + bytes(10, 4) + bytes(time, 8) + bytes(offset, 8)
            + bytes(0, 2) + bytes(2, 2) + bytes(100, 4) + bytes(10, 4) + bytes(0, 4) + bytes(100, 4) + bytes(10, 4) + bytes(0, 4);
    };
    assert(indexed(rep, MP4, "", sidx(20, 5)) && rep.segments.size() == 2);
    assert(rep.segments[0].resource.range->first == 1069 && rep.segments[0].resource.range->last == 1168 && rep.segments[0].start == 2);
    assert(rep.segments[1].resource.range->first == 1169 && rep.segments[1].resource.range->last == 1268 && rep.segments[1].time == 30);
    assert(indexed(rep, MP4, "", sidx(UINT64_MAX - 20, UINT64_MAX - 1264)) && rep.segments[1].resource.range->last == UINT64_MAX - 1);
    assert(!indexed(rep, MP4, "", sidx(0, UINT64_MAX - 1263))); // the last segment's end
    assert(!indexed(rep, MP4, "", sidx(0, UINT64_MAX - 1163))); // the first segment's end
    assert(!indexed(rep, MP4, "", sidx(0, UINT64_MAX))); // would be bytes 1063 to 1162
    assert(!indexed(rep, MP4, "", sidx(UINT64_MAX - 19, 0)));
    assert(!indexed(rep, MP4, "", sidx(0, 0), UINT64_MAX - 150)); // the manifest's range is near the end
    // A Segment that starts at byte 12, and cues at 1 and 2 ms.
    auto segment = [](uint64_t length) { return bytes(0x18538067, 4) + bytes(uint64_t(1) << 56 | length, 8); };
    auto cues = [](uint64_t one, uint64_t two) {
        std::string points;
        for (auto [time, position] : {std::pair<uint64_t, uint64_t> {1, one}, {2, two}})
            points += bytes(0xbb8f, 2) + bytes(0xb381, 2) + bytes(time, 1) + bytes(0xb78a, 2) + bytes(0xf188, 2) + bytes(position, 8);
        return bytes(0x1c53bb6b, 4) + bytes(0x80 | points.size(), 1) + points;
    };
    const uint64_t unknown = (uint64_t(1) << 56) - 1;
    assert(indexed(rep, WebM, segment(unknown), cues(100, 200)) && rep.segments.size() == 2);
    assert(rep.segments[0].resource.range->first == 112 && rep.segments[0].resource.range->last == 211);
    assert(rep.segments[1].resource.range->first == 212 && rep.segments[1].resource.range->last == 999);
    // An infinite duration in the file: the period's 20 s count.
    const std::string infinite = bytes(0x1549a966, 4) + bytes(0x8b, 1) + bytes(0x4489, 2) + bytes(0x88, 1) + bytes(0x7ff0, 2) + bytes(0, 6);
    assert(indexed(rep, WebM, segment(unknown) + infinite, cues(100, 200)) && rep.segments[1].duration == 20 - 2 / 1e3);
    assert(!indexed(rep, WebM, segment(unknown), cues(UINT64_MAX - 11, UINT64_MAX - 1))); // would be bytes 0 to 9
    assert(!indexed(rep, WebM, segment(unknown), cues(100, UINT64_MAX)));
    assert(!indexed(rep, WebM, segment(unknown), cues(100, 200), 1000, UINT64_MAX - 10)); // the Segment's start
    assert(!indexed(rep, WebM, segment(5000), cues(100, 200), 1000, UINT64_MAX - 1000)); // the Segment's end
}

int main(int argc, char** argv)
{
    indexes();
    std::string error;
    auto parse = [&](const std::string& text) { return parseManifest(text, "https://example.test/video/manifest.mpd", 1767225700, error); };
    if (argc == 2) {
        std::ifstream stream(argv[1]); std::string source {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
        auto actual = parse(source); if (!actual) std::cerr << error << '\n';
        assert(actual && actual->duration == 18 && actual->periods.size() == 1 && actual->periods[0].representations.size() == 3);
        const auto& reps = actual->periods[0].representations;
        assert(reps[0].segments.size() == 9 && reps[1].segments.size() == 9 && reps[2].segments.size() == 10);
        assert(reps[0].width == 320 && reps[1].width == 640 && reps[2].audio && reps[2].codecs == "mp4a.40.2");
    }
    auto fixed = wrap("<SegmentTemplate initialization='$RepresentationID$/init.mp4' media='$RepresentationID$/$Number%05d$.m4s' timescale='1000' duration='2000' startNumber='7'/>");
    auto manifest = parse(fixed); assert(manifest && error.empty());
    auto& first = manifest->periods[0].representations[0];
    assert(manifest->duration == 10 && manifest->periods.size() == 1 && first.segments.size() == 5);
    assert(first.initialization.url == "https://example.test/video/media/low/init.mp4");
    assert(first.segments[0].resource.url == "https://example.test/video/media/low/00007.m4s");
    assert(first.segments.back().number == 11 && first.segments.back().start == 8 && first.segments.back().duration == 2);
    assert(manifest->periods[0].representations[1].segments[0].resource.url == "https://example.test/video/media/high/00007.m4s");
    auto timeline = wrap("<SegmentTemplate initialization='init.mp4' media='$$-$Time$.m4s' timescale='1000' presentationTimeOffset='9000'><SegmentTimeline><S t='9000' d='2000' r='1'/><S d='3000' r='-1'/></SegmentTimeline></SegmentTemplate>");
    manifest = parse(timeline); assert(manifest);
    const auto& timed = manifest->periods[0].representations[0].segments;
    assert(timed.size() == 4 && timed[0].start == 0 && timed[2].time == 13000 && timed.back().start == 7);
    assert(timed[0].resource.url == "https://example.test/video/media/$-9000.m4s");
    auto list = wrap("<SegmentList timescale='1' duration='5'><Initialization sourceURL='one.mp4' range='0-99'/><SegmentURL media='one.mp4' mediaRange='100-499'/><SegmentURL media='one.mp4' mediaRange='500-999'/></SegmentList>");
    manifest = parse(list); assert(manifest);
    const auto& listed = manifest->periods[0].representations[0];
    assert(listed.initialization.range->last == 99 && listed.segments.size() == 2 && listed.segments[1].resource.range->first == 500);
    auto live = fixed;
    live.replace(live.find("mediaPresentationDuration='PT10S'"), std::string("mediaPresentationDuration='PT10S'").size(), "type='dynamic' availabilityStartTime='2026-01-01T00:00:00Z' timeShiftBufferDepth='PT10S' minimumUpdatePeriod='PT2S'");
    manifest = parse(live); if(!manifest) std::cerr << live << "\n" << error << "\n"; assert(manifest && manifest->dynamic);
    assert(manifest->liveEdge == 100 && manifest->updatePeriod == 2);
    assert(manifest->periods[0].representations[0].segments.size() == 5);
    assert(manifest->periods[0].representations[0].segments.front().start == 90);
    assert(manifest->periods[0].representations[0].segments.back().start == 98);
    auto periods = "<MPD mediaPresentationDuration='PT10S'><Period start='PT0S' duration='PT4S'><SegmentTemplate initialization='init.mp4' media='$Number$.m4s' duration='2'/><AdaptationSet contentType='audio' codecs='mp4a.40.2'><Representation id='a' bandwidth='96000'/></AdaptationSet></Period><Period start='PT4S'><AdaptationSet mimeType='video/mp4'><SegmentTemplate initialization='init2.mp4' media='$Number$.m4s' duration='2'/><Representation id='v' bandwidth='300000'><SegmentTemplate startNumber='8'/></Representation></AdaptationSet></Period></MPD>";
    manifest = parse(periods); assert(manifest && manifest->periods.size() == 2);
    assert(manifest->periods[0].representations[0].audio && manifest->periods[1].representations[0].segments[0].number == 8);
    assert(manifest->periods[1].representations[0].segments.back().start == 8);
    for (const char* date : {"2026-02-31T00:00:00Z", "2026-01-01T00:00:nanZ", "2026-01-01T00:00:00+-1:00"}) {
        auto invalid = live; auto at = invalid.find("2026-01-01T00:00:00Z");
        invalid.replace(at, 20, date); assert(!parse(invalid));
    }
    for (const std::string& invalid : {
        "<!DOCTYPE MPD [<!ENTITY test 'unsafe'>]>" + fixed,
        wrap("<SegmentTemplate initialization='file:///etc/passwd' media='$Number$.m4s' duration='2'/>") ,
        wrap("<SegmentTemplate initialization='init' media='https://user:password@example.test/a' duration='2'/>") ,
        wrap("<SegmentTemplate initialization='init' media='$Number%09999d$' duration='2'/>") ,
        wrap("<SegmentTemplate initialization='init' media='$Number$' duration='0'/>") ,
        wrap("<SegmentTemplate initialization='init' media='$Number$' duration='1' timescale='9999999999'/>") ,
        wrap("<SegmentTemplate initialization='init' media='$Number$' duration='1' presentationTimeOffset='18446744073709551615'/>") ,
        wrap("<SegmentTemplate initialization='init' media='$Number$'><SegmentTimeline><S d='1' r='18446744073709551615'/></SegmentTimeline></SegmentTemplate>") ,
        wrap("<SegmentList duration='5'><Initialization sourceURL='one' range='99-0'/><SegmentURL media='one'/></SegmentList>")
    }) { assert(!parse(invalid) && !error.empty()); }
    // Boundary fuzzing supplements semantic cases with malformed XML and
    // integer/token substitutions, under ASan/UBSan in the host test command.
    std::mt19937 random(38);
    for (unsigned i = 0; i < 5000; ++i) {
        auto altered = fixed;
        unsigned count = random() % 8 + 1;
        for (unsigned j = 0; j < count; ++j) altered[random() % altered.size()] = char(random() % 127);
        parse(altered);
    }
    std::cout << "DASH_MANIFEST_PASS fixed timeline ranges live rejection fuzz\n";
}
