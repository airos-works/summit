#!/bin/sh
# Make stationary 720p video clips for tests/fixtures/gpu/video-planes.html.
# Each picture has a horizontal luma ramp and six horizontal chroma bands.
set -eu

if [ "$#" -ne 1 ]; then
    echo "Usage: $0 output-directory" >&2
    exit 2
fi
output=$1
mkdir -p "$output"
ramp='nullsrc=size=1280x720:rate=30,format=yuv420p10le,geq=lum=64+876*X/W:cb=192+128*floor(6*Y/H):cr=896-128*floor(6*Y/H)'
picture="$ramp,trim=end_frame=1,loop=loop=119:size=1:start=0,setpts=N/30/TB"

encode_picture() {
    name=$1
    shift
    "${FFMPEG:-ffmpeg}" -nostdin -v error -n -f lavfi -i "$picture" \
        -an -frames:v 120 "$@" "$output/$name"
}

encode_picture avc8.mp4 -c:v libx264 -threads 4 -pix_fmt yuv420p -preset ultrafast -crf 15 -movflags +faststart
encode_picture avc10.mp4 -c:v libx264 -threads 4 -profile:v high10 -preset ultrafast -crf 15 -movflags +faststart
encode_picture hevc10.mp4 -c:v libx265 -preset ultrafast -x265-params 'log-level=error:pools=3:frame-threads=2:repeat-headers=1' \
    -crf 17 -tag:v hvc1 -movflags +faststart
encode_picture vp910.webm -c:v libvpx-vp9 -threads 4 -pix_fmt yuv420p10le -profile:v 2 -speed 6 -b:v 0 -crf 17
encode_picture av110.mp4 -c:v libaom-av1 -threads 4 -cpu-used 8 -pix_fmt yuv420p10le -crf 22 -movflags +faststart
