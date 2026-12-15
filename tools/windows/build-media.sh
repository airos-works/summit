#!/bin/bash
# A playback-only, dynamically linked LGPL build. Network and file protocols
# stay off. WebKit supplies all data through memory buffers.
set -euo pipefail
. "$(dirname "$0")/env.sh"
ffmpeg=9.1
nv=88fee5c37318c991a8762d423530f91681e32e3a
media="$root/media"
mkdir -p "$media"
cd "$media"
download() {
    if ! echo "$1  $2" | sha256sum --check --status; then
        curl -fsSL --retry 4 -o "$2.part" "$3"
        echo "$1  $2.part" | sha256sum -c -
        mv "$2.part" "$2"
    fi
}
download 1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433 ffmpeg.tar.xz \
    "https://ffmpeg.org/releases/ffmpeg-$ffmpeg.tar.xz"
download a5f838f82e6208505102c2ce257673288846b18092f1f66368340b1338cd93f4 nv.tar.gz \
    "https://codeload.github.com/FFmpeg/nv-codec-headers/tar.gz/$nv"
stamp=$(sha256sum "$repo/tools/windows/build-media.sh" | cut -d' ' -f1)
if [[ -f "$media/$stamp.done" && -f "$media/prefix/lib/avcodec.lib" && -f "$media/prefix/lib/avfilter.lib" ]]; then exit 0; fi
rm -rf "$media/ffmpeg-$ffmpeg" "$media/prefix"
rm -f "$media"/*.done
tar xf ffmpeg.tar.xz
tar xf nv.tar.gz
make -C "nv-codec-headers-$nv" PREFIX="$media/prefix" install
# The MPEG-TS prober needs extract_extradata to recover SPS/PPS from
# Annex B video in HLS segments before configuring the sample decoder.
# MinGW and clang-cl share the x64 C ABI. Keep other MSVC headers out of
# the FFmpeg build. Link dav1d dynamically for efficient AV1 on older GPUs.
cp -r "$deps/include/dav1d" "$media/prefix/include/"
cp "$deps/lib/dav1d.lib" "$media/prefix/lib/"
cp "$deps/lib/pkgconfig/dav1d.pc" "$media/prefix/lib/pkgconfig/"
export PKG_CONFIG_LIBDIR="$media/prefix/lib/pkgconfig"
cd "ffmpeg-$ffmpeg"
./configure --prefix="$media/prefix" --enable-cross-compile --cross-prefix=x86_64-w64-mingw32- \
    --target-os=mingw32 --arch=x86_64 --pkg-config=pkg-config --cc=x86_64-w64-mingw32-gcc-win32 \
    --enable-shared --disable-static --disable-programs --disable-debug --disable-doc --disable-everything \
    --disable-autodetect --disable-avdevice --enable-avfilter --enable-filter=atempo,abuffer,abuffersink --disable-network --disable-pthreads \
    --enable-libdav1d --enable-w32threads --enable-d3d11va --enable-ffnvcodec --enable-nvdec \
    --enable-hwaccel=h264_d3d11va,hevc_d3d11va,vp9_d3d11va,av1_d3d11va,h264_d3d11va2,hevc_d3d11va2,vp9_d3d11va2,av1_d3d11va2,h264_nvdec,hevc_nvdec,vp9_nvdec,av1_nvdec \
    --enable-bsf=extract_extradata,aac_adtstoasc \
    --enable-demuxer=aac,flac,matroska,mov,mpegts,mp3,ogg,wav \
    --enable-parser=aac,aac_latm,av1,ac3,flac,h264,hevc,mpegaudio,opus,vorbis,vp8,vp9 \
    --enable-decoder=h264,hevc,vp8,vp9,av1,libdav1d,aac,aac_latm,alac,ac3,eac3,flac,mp1,mp2,mp3,opus,vorbis,pcm_s16le,pcm_s24le,pcm_s32le,pcm_u8,pcm_f32le,pcm_f64le \
    --extra-ldflags=-static-libgcc
nice -n 15 make -j8
make install
for lib in avcodec avfilter avformat avutil swscale swresample; do
    def=$(find "lib$lib" -name "$lib-*.def" -print -quit)
    dll=$(basename "$def" .def).dll
    test -s "$media/prefix/bin/$dll"
    { echo "LIBRARY $dll"; cat "$def"; } >"$media/$lib.def"
    lld-link-20 /lib /machine:x64 /def:"$media/$lib.def" /out:"$media/prefix/lib/$lib.lib"
done
touch "$media/$stamp.done"
