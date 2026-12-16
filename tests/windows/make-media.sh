#!/bin/bash
# Synthetic clips for the browser test page and the console benchmark.
set -eu
mkdir -p "$1"
cd "$1"
ffmpeg=${FFMPEG:-ffmpeg}
encode() {
    size=$1 rate=$2 seconds=$3
    shift 3
    "$ffmpeg" -hide_banner -loglevel error -nostdin -y \
        -f lavfi -i "testsrc2=size=$size:rate=$rate" \
        -f lavfi -i sine=frequency=440:sample_rate=48000 \
        -t "$seconds" -pix_fmt yuv420p -threads 6 -g "$rate" "$@"
}
fragmented=+empty_moov+default_base_moof+frag_keyframe
encode 1280x720 30 6 -c:v libx264 -preset veryfast -profile:v main -level 3.1 -c:a aac -movflags "$fragmented" mse.mp4
# Offset the 312 samples of Opus encoder delay at 48 kHz. With FFmpeg
# 9.1 the first audio packet otherwise starts below zero. Rounding to
# WebM milliseconds can put the 101 ms audio block before 100 ms video.
encode 1280x720 30 6 -c:v libvpx-vp9 -speed 5 -row-mt 1 -deadline realtime \
    -c:a libopus -af asetpts=PTS+312 -cluster_time_limit 1000 mse.webm
encode 1920x1080 60 6 -c:v libx264 -preset veryfast -c:a aac -movflags +faststart h264.mp4
encode 1920x1080 30 5 -c:v libx265 -preset ultrafast -x265-params pools=4:log-level=error -tag:v hvc1 -c:a aac -movflags "$fragmented" hevc.mp4
# libaom can supply the sequence header with the first packet. Writing
# moov earlier left av1C empty with FFmpeg 9.1 and Edge rejected the clip.
encode 640x360 30 3 -c:v libaom-av1 -cpu-used 8 -row-mt 1 -c:a aac \
    -movflags +delay_moov+default_base_moof+frag_keyframe av1.mp4
"$ffmpeg" -hide_banner -loglevel error -nostdin -y -i mse.mp4 -c copy -hls_time 1 -hls_list_size 0 -f hls sample.m3u8
"$ffmpeg" -hide_banner -loglevel error -nostdin -y -i mse.mp4 -c copy -seg_duration 1 -f dash sample.mpd
"$ffmpeg" -hide_banner -loglevel error -nostdin -y -i mse.mp4 -vn -c:a pcm_s16le tone.wav

# Optional higher-resolution tests need a 10-bit-capable x265 build.
if [[ ${SUMMIT_UHD:-0} == 1 ]]; then
    "$ffmpeg" -hide_banner -loglevel error -nostdin -y -f lavfi -i testsrc2=size=3840x2160:rate=60 \
        -t 3 -c:v libx264 -pix_fmt yuv420p -threads 8 -g 60 -preset veryfast -crf 25 -movflags +faststart high-4k.mp4
    "$ffmpeg" -hide_banner -loglevel error -nostdin -y -f lavfi -i testsrc2=size=3840x2160:rate=30 \
        -t 3 -c:v libx265 -pix_fmt yuv420p10le -threads 6 -x265-params pools=4:log-level=error \
        -g 30 -preset ultrafast -crf 28 -tag:v hvc1 -movflags +faststart main10-4k.mp4
    if [[ ${SUMMIT_LONG:-0} == 1 ]]; then
        for clip in high-4k main10-4k; do
            "$ffmpeg" -hide_banner -loglevel error -nostdin -y -stream_loop 3 -i "$clip.mp4" \
                -c copy -movflags +faststart "$clip-long.mp4"
        done
    fi
fi

# Exercise the 30-second memory monitor while hardware decoding is active.
if [[ ${SUMMIT_LONG:-0} == 1 ]]; then
    "$ffmpeg" -hide_banner -loglevel error -nostdin -y -stream_loop 6 -i h264.mp4 \
        -c copy -movflags +faststart sustained.mp4
fi

# The same high-detail picture at every timestamp, including after seeks.
if [[ ${SUMMIT_CAPTURE:-0} == 1 ]]; then
    "$ffmpeg" -hide_banner -loglevel error -nostdin -y -f lavfi \
        -i 'testsrc2=size=1728x972:rate=24,drawgrid=w=29:h=37:t=1:c=white' -frames:v 1 \
        -c:v libx264 -preset medium -profile:v high -crf 18 -pix_fmt yuv420p -threads 1 \
        -bf 0 -g 1 -x264-params keyint=1:scenecut=0 -movflags +faststart grid-first.mp4
    "$ffmpeg" -hide_banner -loglevel error -nostdin -y -stream_loop 191 -i grid-first.mp4 \
        -c copy -movflags +faststart grid.mp4
fi

# Segments for video-only SourceBuffer.changeType and gap tests. The
# H.264 frames are reordered, WebM rounds timestamps to milliseconds.
if [[ ${SUMMIT_SPLICE:-0} == 1 ]]; then
    "$ffmpeg" -hide_banner -loglevel error -nostdin -y \
        -f lavfi -i testsrc2=size=320x240:rate=24 -t 2 -an -pix_fmt yuv420p \
        -c:v libx264 -threads 2 -profile:v main -level 1.3 -bf 2 -g 8 -sc_threshold 0 \
        -movflags "$fragmented" splice.mp4
    "$ffmpeg" -hide_banner -loglevel error -nostdin -y \
        -f lavfi -i testsrc2=size=384x216:rate=24 -t 2 -an -pix_fmt yuv420p \
        -c:v libvpx-vp9 -threads 2 -speed 5 -g 8 -cluster_time_limit 1000 splice.webm
fi
