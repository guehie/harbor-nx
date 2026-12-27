#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export DEVKITPRO="${DEVKITPRO:-$PWD/.build/toolchain/opt/devkitpro}"
export PATH="$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
base="$PWD/.build/deps"
mkdir -p "$base"
cd "$base"
ff=ffmpeg-7.1.6
if [ ! -f "$ff.tar.xz" ]; then
  cp "../../third_party/$ff.tar.xz" "$ff.tar.xz"
fi
python3 - "$ff.tar.xz" <<'CHECK'
import hashlib, sys
if hashlib.sha256(open(sys.argv[1],"rb").read()).hexdigest()!="d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f":
    sys.exit("Unexpected FFmpeg source archive")
CHECK
if [ ! -d "$ff" ]; then tar -xf "$ff.tar.xz"; fi
cd "$ff"
export LC_ALL=C
./configure --prefix="$base/av" --disable-shared --enable-static \
 --enable-cross-compile --cross-prefix=aarch64-none-elf- --arch=aarch64 --cpu=cortex-a57 --target-os=none --enable-pic \
 --extra-cflags="-D__SWITCH__ -D_GNU_SOURCE -O2 -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIC -ftls-model=local-exec -isystem $DEVKITPRO/libnx/include" \
 --extra-ldflags="-fPIC -specs=$DEVKITPRO/libnx/switch.specs -L$DEVKITPRO/libnx/lib" --extra-libs='-lnx -lm' \
 --disable-runtime-cpudetect --disable-programs --disable-debug --disable-doc --disable-autodetect \
 --disable-pthreads --disable-w32threads --disable-os2threads --disable-network --disable-avdevice --disable-avfilter --disable-postproc \
 --disable-everything --enable-asm --enable-neon --enable-swscale --enable-swresample \
 --enable-demuxer=mov,matroska,avi,mpegps,mpegts --enable-parser=h264,hevc,vp8,vp9,mpeg4video,mpegaudio,aac,mpegvideo,opus,ac3 \
 --enable-decoder=h264,hevc,mpeg4,mpeg1video,mpeg2video,mjpeg,vp8,vp9,aac,aac_latm,mp3,mp2,ac3,eac3,opus,flac,vorbis,pcm_s16le,pcm_s24le,pcm_s16be,pcm_u8
make -j6
make install
