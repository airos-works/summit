// The engine's own parsers of what a website, a Bluetooth device or a
// downloaded extension sends, as fuzz targets (see tests/fuzz).
#include "config.h"
#include "FuzzTargets.h"
#include "../../engine/windows/platform/MDNSAnswer.h"
#include "BluetoothGATTHaiku.h"
#include "DashPlaybackHaiku.h"
#include "HLSPlaylistHaiku.h"
#include "MPEGAudioParserHaiku.h"
#include "MPEGTSParserHaiku.h"
#include "ProtectedSamplesCheck.h"
#include "SimpleHTMLCommentSummit.h"
#include "SummitBrotliStream.h"
#include "VideoSequenceHaiku.h"
#include "WebExtensionCRXHaiku.h"
#include "WebMParserHaiku.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <tuple>

namespace summit::fuzz {
void Broken(const char* promise)
{
    std::fprintf(stderr, "broken promise: %s\n", promise);
    std::fflush(stderr);
    std::abort();
}

namespace {
void Expect(bool kept, const char* promise)
{
    if (!kept)
        Broken(promise);
}

std::vector<uint8_t> Bytes(std::string_view text) { return { text.begin(), text.end() }; }

// What a parser made of the input.
struct Parsed {
    bool ok { true };
    std::vector<SummitMP4::Sample> samples;
    size_t inits { 0 };
};

template<typename Parser> void Append(Parser& parser, Parsed& parsed, std::string_view input, size_t piece)
{
    parser.onInitSegment = [&](SummitMP4::InitSegment&&) { ++parsed.inits; };
    parser.onSample = [&](SummitMP4::Sample&& sample) { parsed.samples.push_back(std::move(sample)); };
    for (size_t at = 0; parsed.ok && at < input.size(); at += piece) {
        const auto part = input.substr(at, piece);
        // A copy of its own, so the sanitizer sees a read past its end.
        const std::vector<uint8_t> bytes = Bytes(part);
        parsed.ok = parser.append(bytes.data(), bytes.size());
    }
    if constexpr (requires { parser.flushPendingSamples(); })
        parser.flushPendingSamples();
}

// A page may append its media in pieces of any size.
void SameInPieces(const Parsed& whole, const Parsed& pieces)
{
    Expect(whole.ok == pieces.ok, "the size of the pieces decides whether media is valid");
    if (!whole.ok)
        return;
    Expect(whole.inits == pieces.inits && whole.samples.size() == pieces.samples.size(), "the size of the pieces changes what is found");
    for (size_t i = 0; i < whole.samples.size(); i++) {
        const auto& a = whole.samples[i];
        const auto& b = pieces.samples[i];
        Expect(a.trackID == b.trackID && a.decodeTime == b.decodeTime && a.presentationTime == b.presentationTime
            && a.duration == b.duration && a.data == b.data, "the size of the pieces changes a sample");
    }
}

void Decrypt(const Parsed& parsed)
{
    const std::array<uint8_t, 16> key { 1, 2, 3 };
    for (const auto& sample : parsed.samples) {
        std::vector<uint8_t> clear;
        if (sample.encryption && SummitMP4::decryptCenc(sample.data, *sample.encryption, key, clear))
            Expect(clear.size() == sample.data.size(), "a decrypted sample has the size of the encrypted one");
    }
}

template<typename Parser, typename... Arguments> void Media(std::string_view input, Arguments... arguments)
{
    Parser one(arguments...), other(arguments...);
    Parsed whole, pieces, again;
    Append(one, whole, input, std::max<size_t>(1, input.size()));
    Append(other, pieces, input, 7);
    SameInPieces(whole, pieces);
    Decrypt(whole);
    one.reset();
    Append(one, again, input, 1021);
}

void Mp4(std::string_view input) { Media<SummitMP4::Parser>(input); }
void WebM(std::string_view input) { Media<SummitWebM::Parser>(input); }
void Adts(std::string_view input) { Media<SummitMPEGAudio::Parser>(input, SummitMPEGAudio::Parser::Format::ADTS); }
void MpegAudio(std::string_view input) { Media<SummitMPEGAudio::Parser>(input, SummitMPEGAudio::Parser::Format::MPEG); }

void MpegTs(std::string_view input)
{
    for (auto mode : { SummitMPEGTS::Parser::Mode::MediaSource, SummitMPEGTS::Parser::Mode::HLS }) {
        Parsed first, again;
        SummitMPEGTS::Parser parser(mode);
        Append(parser, first, input, 4096);
        if (first.ok)
            parser.finish();
        parser.reset();
        Append(parser, again, input, std::max<size_t>(1, input.size()));
    }
}

void Check(const SummitDASH::Resource& resource)
{
    Expect(resource.url.starts_with("https://") || resource.url.starts_with("http://"), "a manifest names only addresses on the web");
    Expect(!resource.range || resource.range->first <= resource.range->last, "a byte range ends after it starts");
}

void Check(const SummitDASH::Manifest& manifest)
{
    Expect(std::isfinite(manifest.duration) && std::isfinite(manifest.liveEdge) && std::isfinite(manifest.updatePeriod)
        && std::isfinite(manifest.timeShiftBufferDepth) && std::isfinite(manifest.liveDelay), "a manifest's times are numbers");
    for (const auto& period : manifest.periods) {
        for (const auto& representation : period.representations) {
            for (const auto& segment : representation.segments) {
                Check(segment.resource);
                Expect(std::isfinite(segment.start) && std::isfinite(segment.duration) && segment.duration >= 0, "a segment's times are numbers");
            }
        }
    }
}

void DashManifest(std::string_view input)
{
    std::string error;
    const auto manifest = SummitDASH::parseManifest(input, "https://example.test/video/manifest.mpd", 1767225700, error);
    if (manifest)
        Check(*manifest);
    else
        Expect(!error.empty(), "a refused manifest has a reason");
}

// The parts of an input that stands for several answers of a server.
constexpr std::string_view kNext = "\n--next--\n";
std::vector<std::string_view> Parts(std::string_view input)
{
    std::vector<std::string_view> parts;
    for (;;) {
        const auto at = input.find(kNext);
        parts.push_back(input.substr(0, at));
        if (at == std::string_view::npos)
            return parts;
        input.remove_prefix(at + kNext.size());
    }
}

void DashIndex(std::string_view input)
{
    const auto parts = Parts(input);
    for (auto container : { SummitDASH::Container::MP4, SummitDASH::Container::WebM }) {
        SummitDASH::Representation representation;
        representation.container = container;
        representation.initialization = { "https://example.test/video.mp4", SummitDASH::ByteRange { 0, 999 }, nullptr };
        representation.index = SummitDASH::Resource { "https://example.test/video.mp4", SummitDASH::ByteRange { 1000, 1999 }, nullptr };
        std::string error;
        if (!SummitDASH::indexSegments(representation, 20, Bytes(parts[0]), Bytes(parts.back()), error))
            continue;
        for (const auto& segment : representation.segments) {
            Check(segment.resource);
            Expect(std::isfinite(segment.start) && std::isfinite(segment.duration), "an indexed segment's times are numbers");
        }
    }
}

void HlsPlaylist(std::string_view input)
{
    const auto parts = Parts(input);
    SummitHLS::isPlaylist(input);
    SummitHLS::Presentation presentation;
    std::string error;
    if (!presentation.start(parts[0], "https://example.test/live/master.m3u8", error))
        return;
    size_t next = 1;
    for (int round = 0; round < 4; round++) {
        for (const auto& [index, url] : presentation.playlistsToLoad()) {
            if (!presentation.update(index, parts[next++ % parts.size()], url, error))
                return;
        }
        if (const auto manifest = presentation.manifest(error))
            Check(*manifest);
    }
}

// The whole player, whose server answers with the parts of the input.
void StreamingPlayer(std::string_view input)
{
    const auto parts = Parts(input);
    std::vector<std::pair<uint64_t, size_t>> requests;
    double position = 0;
    size_t frames = 0;
    SummitDASH::Player player({
        .request = [&](uint64_t id, const SummitDASH::Resource& resource, size_t limit) {
            Check(resource);
            requests.push_back({ id, limit });
        },
        .cancel = [&](uint64_t id) { std::erase_if(requests, [&](const auto& request) { return request.first == id; }); },
        .supports = [](const SummitDASH::Representation&) { return true; },
        .canEnqueue = [](unsigned) { return true; },
        .enqueue = [&](unsigned track, const SummitMP4::TrackInfo& info, SummitMP4::Sample&&, double offset) {
            Expect(track < 2 && info.timescale && std::isfinite(offset), "a sample to show has a track and a time");
            ++frames;
        },
        .endTrack = [](unsigned) { },
        .reset = [&](double time) { position = time; },
        .changed = [] { },
        .error = [](const std::string&, bool) { },
    });
    player.start("https://example.test/video/manifest", 1767225700, 0);
    for (size_t step = 0; step < 48 && !player.isStopped(); step++) {
        if (!requests.empty()) {
            const auto [id, limit] = requests.front();
            requests.erase(requests.begin());
            const auto part = parts[std::min(step, parts.size() - 1)];
            if (step % 16 == 15)
                player.failed(id);
            else
                player.complete(id, Bytes(part.substr(0, limit)), "https://example.test/video/manifest", 0.1);
        }
        position += 0.5;
        player.tick(position, double(step) / 2);
        if (step == 30)
            player.seek(1);
        player.seekableEnd(), player.duration(), player.hasCurrentData(), player.hasEnded();
    }
    player.stop();
}

// A device whose every answer is the next part of the input: one byte of
// length, then the bytes.
struct Device : WebCore::BluetoothHaiku::ATTTransport {
    std::string_view rest;
    size_t sent { 0 };
    WebCore::BluetoothHaiku::ATTResult send(std::span<const uint8_t> packet) override
    {
        Expect(!packet.empty() && packet.size() <= 23, "a packet fits the connection");
        ++sent;
        return { };
    }
    WebCore::BluetoothHaiku::ATTResult receive(std::vector<uint8_t>& packet, unsigned) override
    {
        if (rest.empty())
            return { WebCore::BluetoothHaiku::ATTError::Timeout };
        const size_t size = std::min<size_t>(uint8_t(rest[0]), rest.size() - 1);
        packet = Bytes(rest.substr(1, size));
        rest.remove_prefix(1 + size);
        return { };
    }
};

void Bluetooth(std::string_view input)
{
    using namespace WebCore::BluetoothHaiku;
    Advertisement advertisement;
    const auto bytes = Bytes(input);
    advertisement.append(bytes);

    Device device;
    device.rest = input;
    ATTClient client(device);
    GATTConnection connection(client, { UUID::alias(0x180f), UUID::alias(0x180d), UUID::alias(0x180a) });
    if (!connection.initialize())
        return;
    std::vector<Service> services;
    connection.services({ }, services);
    for (const auto& service : services) {
        std::vector<Service> included;
        connection.includedServices(service.start, { }, included);
        std::vector<GATTCharacteristic> characteristics;
        connection.characteristics(service.start, { }, characteristics);
        for (const auto& characteristic : characteristics) {
            Expect(characteristic.attribute.value > service.start && characteristic.attribute.value <= service.end, "a characteristic is inside its service");
            std::vector<uint8_t> value;
            connection.read(characteristic.attribute.value, false, value);
            Expect(value.size() <= 512, "a value is at most 512 bytes");
            std::vector<GATTDescriptor> descriptors;
            connection.descriptors(characteristic.attribute.value, { }, descriptors);
            connection.write(characteristic.attribute.value, false, std::vector<uint8_t>(40, 1), true);
            connection.notifications(characteristic.attribute.value, true);
        }
    }
    std::vector<Notification> notifications;
    connection.poll(notifications);
}

void Brotli(std::string_view input)
{
    using Stream = WebCore::SummitBrotliStream;
    using Result = Stream::Result;
    const auto bytes = Bytes(input);
    auto decode = [&](size_t width, std::vector<uint8_t>& out) {
        Stream decoder;
        auto append = [&](std::span<const uint8_t> block) {
            if (out.size() + block.size() > 256 * 1024)
                return false;
            out.insert(out.end(), block.begin(), block.end());
            return true;
        };
        for (std::span<const uint8_t> rest = bytes; !rest.empty();) {
            auto chunk = rest.first(std::min(width, rest.size()));
            auto result = decoder.decode(chunk, false, append);
            if (result != Result::Success)
                return false;
            rest = rest.subspan(chunk.size());
        }
        return decoder.decode({ }, true, append) == Result::Success;
    };
    std::vector<uint8_t> whole;
    std::vector<uint8_t> pieces;
    bool ok = decode(bytes.size(), whole);
    Expect(ok == decode(23, pieces), "Brotli validity is independent of stream chunk sizes");
    if (ok)
        Expect(whole == pieces, "Brotli output is independent of stream chunk sizes");
}

void MDNS(std::string_view input)
{
    for (bool legacy : { false, true }) {
        const auto answer = SummitMDNS::answer(Bytes(input), "12345678-1234-4567-8910-123456789abc.local",
            { 192, 0, 2, 17 }, legacy);
        Expect(answer.size <= answer.bytes.size(), "an answer fits its packet");
    }
}

void HTMLComment(std::string_view input)
{
    const auto length = WebCore::simpleHTMLCommentLength(std::span(input));
    // Widen every byte, including embedded nulls, without decoding UTF-8.
    std::u16string wide(input.begin(), input.end());
    Expect(length == WebCore::simpleHTMLCommentLength(std::span<const char16_t>(wide)),
        "comment boundaries agree for narrow and wide input");
    const auto end = input.find("--", 3);
    const bool simple = input.starts_with("!--") && end != std::string_view::npos
        && input.substr(end).starts_with("-->")
        && input.substr(3, end - 3).find_first_of("<>\r\0", 0, 4) == std::string_view::npos;
    Expect(length == (simple ? end + 3 : 0), "only complete simple comments consume input");
}

void ProtectedSamples(std::string_view input)
{
    const auto bytes = Bytes(input);
    checkProtectedSamples(bytes);
}

void VideoSequence(std::string_view input)
{
    const auto bytes = Bytes(input);
    auto check = [](WebCore::VideoSignalHaiku signal) {
        const auto low = signal.conversion(480);
        const auto high = signal.conversion(720);
        Expect(low.luma(0) == high.luma(0), "the matrix does not affect the luma offset");
        Expect(low.luma(signal.fullRange ? 0 : 16) == 0, "black maps to zero");
        Expect((high.luma(signal.fullRange ? 255 : 235) + 32) / 64 == 255, "white maps to 255");
        if (signal.bt709)
            Expect(low.crToR == high.crToR, "an explicit matrix takes precedence over height");
    };
    if (auto info = WebCore::h264SequenceInfo(bytes))
        check(info->signal);
    check(WebCore::hevcVideoSignalHaiku(bytes));
}

void ExtensionCrx(std::string_view input)
{
    const auto bytes = Bytes(input);
    const auto verified = WebKit::verifyWebExtensionCRXHaiku(bytes);
    if (verified) {
        Expect(verified->archiveOffset <= bytes.size(), "the archive is inside the file");
        Expect(verified->identifier.size() == 32, "an extension's identifier has 32 letters");
    }
}
}

const std::vector<Target>& Targets()
{
    static const std::vector<Target> targets {
        { "adts", Adts },
        { "bluetooth", Bluetooth },
        { "brotli", Brotli },
        { "dash-index", DashIndex },
        { "dash-manifest", DashManifest },
        { "extension-crx", ExtensionCrx },
        { "hls-playlist", HlsPlaylist },
        { "html-comment", HTMLComment },
        { "mdns", MDNS },
        { "mp4", Mp4 },
        { "mpeg-audio", MpegAudio },
        { "mpeg-ts", MpegTs },
        { "protected-samples", ProtectedSamples },
        { "streaming-player", StreamingPlayer },
        { "video-sequence", VideoSequence },
        { "webm", WebM },
    };
    return targets;
}
}
