#!/bin/bash
# Build the ffmpeg-based software H.264 VideoToolbox decoder (tools/ondevice/h264sw_videodecoder.c) for iOS 6 armv7s.
# NEON assembly and 2 slice threads (A9 has 2 cores): software decode keeps up with 720p30 YouTube/TikTok streams.
# Output: deploy/se_hardware/System/Library/VideoDecoders/H264H2.videodecoder. Needs network once (ffmpeg 4.4.4 source -> work/ffmpeg).
set -e
cd "$(dirname "$0")/.."
ROOT=$PWD; FF=$ROOT/work/ffmpeg/ffmpeg-4.4.4; TBD=$ROOT/tools/compat_tbd/libSystem_h264.tbd
CC="xcrun clang -target armv7s-apple-ios6.0 -marm -fno-stack-protector -D_FORTIFY_SOURCE=0 -Wno-incompatible-sysroot"
if [ ! -f "$FF/libavcodec/libavcodec.a" ]; then
  mkdir -p work/ffmpeg && [ -d "$FF" ] || { curl -sL https://ffmpeg.org/releases/ffmpeg-4.4.4.tar.xz | tar xJ -C work/ffmpeg; }
  cd "$FF"
  ./configure --enable-cross-compile --arch=arm --cpu=cortex-a9 --target-os=darwin --cc="$CC" --as="$CC" --enable-neon --enable-asm --disable-everything --disable-autodetect \
    --disable-programs --disable-doc --disable-avdevice --disable-avformat --disable-swscale --disable-swresample --disable-avfilter \
    --disable-network --enable-pthreads --disable-debug --enable-small --enable-decoder=h264 --enable-parser=h264 --enable-static \
    --disable-shared --enable-pic --extra-cflags="-O2 -fPIC" --extra-ldflags="-nostdlib -Wl,-platform_version,ios,6.0,6.0 -Wl,-e,_main $TBD" >/dev/null
  # configure's link probes fail without an SDK sysroot; libm is present on-device
  for n in ATANF ATAN2F CBRT CBRTF COSF ERF EXP2 EXP2F EXPF HYPOT LDEXPF LLRINT LLRINTF LOG2 LOG2F LRINT LRINTF POWF RINT ROUND ROUNDF SINF TRUNC TRUNCF; do
    sed -i '' "s/#define HAVE_$n 0/#define HAVE_$n 1/" config.h
  done
  make -j8 libavcodec/libavcodec.a libavutil/libavutil.a >/dev/null 2>&1
  cd "$ROOT"
fi
OUT=deploy/se_hardware/System/Library/VideoDecoders; mkdir -p $OUT
$CC -O2 -I"$FF" -Wall -c tools/ondevice/h264sw_videodecoder.c -o work/ffmpeg/h264sw_dec.o
xcrun ld -arch armv7s -dylib -platform_version ios 6.0 6.0 -install_name /System/Library/VideoDecoders/H264H2.videodecoder \
  -exported_symbol _H264H2Register -dead_strip -o $OUT/H264H2.videodecoder work/ffmpeg/h264sw_dec.o "$FF/libavcodec/libavcodec.a" "$FF/libavutil/libavutil.a" "$TBD"
codesign -f -s - $OUT/H264H2.videodecoder
ls -la $OUT/H264H2.videodecoder
