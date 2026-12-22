#!/usr/bin/env python3
"""Make the first inputs of the engine's fuzz targets, with FFmpeg:

    python3 tools/ci/engine-corpus.py OUT [CRX]

CRX is a folder tools/test-engine-extension-crx-fixtures.py filled.

The results are in tests/engine/corpus already; run this for a new format.
Small files on purpose: a fuzzer changes them a byte at a time.
"""
import pathlib
import subprocess
import sys
import tempfile

NEXT = b'\n--next--\n'
VIDEO = ['-f', 'lavfi', '-i', 'testsrc=size=64x36:rate=10:duration=0.6']
AUDIO = ['-f', 'lavfi', '-i', 'sine=frequency=440:sample_rate=48000:duration=0.3']


def main():
    out = pathlib.Path(sys.argv[1]).resolve()
    scratch = pathlib.Path(tempfile.mkdtemp(prefix='engine-corpus-'))

    def media(name, *arguments):
        path = scratch / name
        subprocess.run(['ffmpeg', '-v', 'error', '-y', *arguments, str(path)], check=True)
        return path.read_bytes()

    def save(target, name, data):
        (out / target).mkdir(parents=True, exist_ok=True)
        (out / target / name).write_bytes(data)
        print(target, name, len(data))

    h264 = ['-c:v', 'libx264', '-preset', 'ultrafast', '-g', '3', '-pix_fmt', 'yuv420p', '-x264-params', 'sei=0']
    aac = ['-c:a', 'aac', '-b:a', '16k']
    fragments = ['-movflags', '+frag_keyframe+empty_moov+default_base_moof+global_sidx']
    clear = media('v.mp4', *VIDEO, *h264, *fragments)
    save('mp4', 'video.mp4', clear)
    save('mp4', 'audio.mp4', media('a.mp4', *AUDIO, *aac, '-frag_duration', '100000', *fragments))
    save('mp4', 'encrypted.mp4', media('e.mp4', *VIDEO, *h264, *fragments, '-encryption_scheme', 'cenc-aes-ctr',
         '-encryption_key', '000102030405060708090a0b0c0d0e0f', '-encryption_kid', '00112233445566778899aabbccddeeff'))
    webm = media('v.webm', *VIDEO, *AUDIO, '-c:v', 'libvpx-vp9', '-b:v', '20k', '-g', '3', '-c:a', 'libopus', '-b:a', '8k')
    save('webm', 'vp9-opus.webm', webm)
    save('webm', 'vorbis.webm', media('b.webm', *AUDIO, '-ac', '2', '-c:a', 'libvorbis', '-cluster_time_limit', '100'))
    save('adts', 'tone.aac', media('t.aac', *AUDIO, *aac))
    save('mpeg-audio', 'tone.mp3', media('t.mp3', *AUDIO, '-c:a', 'libmp3lame', '-b:a', '32k'))
    save('mpeg-audio', 'tone.mp2', media('t.mp2', *AUDIO, '-c:a', 'mp2', '-b:a', '32k', '-t', '0.1'))

    save('mpeg-ts', 'h264-aac.ts', media('v.ts', *VIDEO, *AUDIO, *h264, *aac))
    save('mpeg-ts', 'mp3.ts', media('a.ts', *AUDIO, '-c:a', 'libmp3lame', '-b:a', '32k'))
    if len(sys.argv) > 2:
        for name in ('ecdsa.crx', 'multiple-proofs.crx', 'unknown-fields.crx', 'deep-group.crx'):
            save('extension-crx', name, (pathlib.Path(sys.argv[2]) / name).read_bytes())

    moof = clear.index(b'moof') - 4
    sidx = clear.index(b'sidx') - 4
    save('dash-index', 'sidx', clear[:sidx] + NEXT + clear[sidx:moof])
    cues = webm.rindex(bytes.fromhex('1c53bb6b'))
    save('dash-index', 'cues', webm[:cues] + NEXT + webm[cues:])

    mpd = (b"<MPD xmlns='urn:mpeg:dash:schema:mpd:2011' mediaPresentationDuration='PT1S'><Period>"
           b"<AdaptationSet mimeType='video/mp4' codecs='avc1.42c01e'>")
    template = mpd + (b"<SegmentTemplate initialization='$RepresentationID$/init.mp4' media='$Number%05d$.m4s' timescale='10' duration='3'"
                      b" startNumber='7'/><Representation id='low' bandwidth='200000' width='64' height='36'/></AdaptationSet></Period></MPD>")
    timeline = mpd.replace(b"mediaPresentationDuration='PT1S'", b"type='dynamic' availabilityStartTime='2026-01-01T00:00:00Z'"
                           b" timeShiftBufferDepth='PT10S' minimumUpdatePeriod='PT2S'") + (
        b"<SegmentTemplate initialization='i' media='$Time$' timescale='1000' presentationTimeOffset='9000'>"
        b"<SegmentTimeline><S t='9000' d='2000' r='1'/><S d='3000' r='-1'/></SegmentTimeline></SegmentTemplate>"
        b"<Representation id='a' bandwidth='1'/></AdaptationSet></Period></MPD>")
    base = mpd + (b"<Representation id='a' bandwidth='1'><BaseURL>v.mp4</BaseURL><SegmentBase indexRange='100-199'>"
                  b"<Initialization range='0-99'/></SegmentBase></Representation></AdaptationSet></Period></MPD>")
    listed = mpd + (b"<SegmentList timescale='1' duration='1'><Initialization sourceURL='one.mp4' range='0-99'/>"
                    b"<SegmentURL media='one.mp4' mediaRange='100-499'/></SegmentList><Representation id='a' bandwidth='1'/>"
                    b"</AdaptationSet></Period></MPD>")
    for name, text in [('template', template), ('live-timeline', timeline), ('base', base), ('list', listed)]:
        save('dash-manifest', name + '.mpd', text)

    master = (b'#EXTM3U\n#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="a",NAME="en",LANGUAGE="en",DEFAULT=YES,URI="a.m3u8"\n'
              b'#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=64x36,CODECS="avc1.42c01e,mp4a.40.2",AUDIO="a"\nv.m3u8\n')
    vod = (b'#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-MAP:URI="i.mp4"\n'
           b'#EXTINF:0.6,\ns0.m4s\n#EXT-X-DISCONTINUITY\n#EXTINF:0.6,\n#EXT-X-BYTERANGE:500@100\ns1.m4s\n#EXT-X-ENDLIST\n')
    live = (b'#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:12\n#EXT-X-DISCONTINUITY-SEQUENCE:2\n'
            b'#EXT-X-KEY:METHOD=AES-128,URI="k.bin",IV=0x000102030405060708090a0b0c0d0e0f\n'
            b'#EXT-X-PROGRAM-DATE-TIME:2026-01-01T00:00:00.000Z\n#EXTINF:4,\n12.ts\n#EXTINF:4,\n13.ts\n')
    later = live.replace(b':12\n', b':13\n').replace(b'12.ts\n#EXTINF:4,\n13.ts', b'13.ts\n#EXTINF:4,\n14.ts')
    save('hls-playlist', 'master.m3u8', NEXT.join([master, vod, vod]))
    save('hls-playlist', 'live.m3u8', NEXT.join([live, later]))

    initialization, media_bytes = clear[:sidx], clear[moof:]
    save('streaming-player', 'dash', NEXT.join([template, initialization, media_bytes]))
    save('streaming-player', 'dash-base', NEXT.join([base, initialization, clear[sidx:moof], media_bytes]))
    save('streaming-player', 'hls', NEXT.join([vod, initialization, media_bytes]))
    save('streaming-player', 'hls-live', NEXT.join([live, bytes(16), media_bytes]))

    # A heart rate monitor's answers, each after its length.
    def answers(*packets):
        return b''.join(bytes([len(packet)]) + packet for packet in map(bytes.fromhex, packets))
    save('bluetooth', 'battery', answers('110601000a000f18', '01100b000a', '09070200120300192a', '0108040a0a', '050104000229',
                                         '010405000a', '0b64', '13', '13', '1b030032'))
    save('bluetooth', 'advertisement', bytes.fromhex('020106030f180a0709') + b'Summit' + bytes.fromhex('05ff4c000102'))


if __name__ == '__main__':
    main()
