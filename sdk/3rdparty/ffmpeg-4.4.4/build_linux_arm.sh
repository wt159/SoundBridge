#!/bin/bash
# bash.exe build.sh windows amd64 gcc
system_name=$1
system_process=$2
toolchain=$3
install_dir=$4
script_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)

if [ "$system_name" == "windows" ];
then
    MAKE=mingw32-make
else
    MAKE=make
fi

root_dir="$script_dir"
prefix_dir="$script_dir/../dist/$install_dir"
echo "[$system_name]安装目录为：$prefix_dir"

echo "ffmpeg_build: system_name is $system_name"
echo "ffmpeg_build: system_process is $system_process"
echo "ffmpeg_build: toolchain is $toolchain"
echo "ffmpeg_build: prefix is $prefix_dir"
echo "ffmpeg_build: build_dir is $root_dir"

# 只清 ffmpeg 自己的安装物，不删整个前缀：该前缀被 Boost / FLAC / SDL2 / Ogg /
# Vorbis 共用，整删会把本轮先装好的库一起抹掉。要防的是 `make install` 不删除
# 已移除的库（avfilter/avdevice/swscale 从上一次 nonfree 口径存活）。理由同 build.sh。
rm -f "$prefix_dir"/bin/avcodec-*.dll "$prefix_dir"/bin/avformat-*.dll \
      "$prefix_dir"/bin/avutil-*.dll "$prefix_dir"/bin/avfilter-*.dll \
      "$prefix_dir"/bin/avdevice-*.dll "$prefix_dir"/bin/swscale-*.dll \
      "$prefix_dir"/bin/swresample-*.dll "$prefix_dir"/bin/postproc-*.dll
rm -f "$prefix_dir"/lib/libavcodec.* "$prefix_dir"/lib/libavformat.* \
      "$prefix_dir"/lib/libavutil.* "$prefix_dir"/lib/libavfilter.* \
      "$prefix_dir"/lib/libavdevice.* "$prefix_dir"/lib/libswscale.* \
      "$prefix_dir"/lib/libswresample.* "$prefix_dir"/lib/libpostproc.*
rm -f "$prefix_dir"/lib/pkgconfig/libavcodec.pc "$prefix_dir"/lib/pkgconfig/libavformat.pc \
      "$prefix_dir"/lib/pkgconfig/libavutil.pc "$prefix_dir"/lib/pkgconfig/libavfilter.pc \
      "$prefix_dir"/lib/pkgconfig/libavdevice.pc "$prefix_dir"/lib/pkgconfig/libswscale.pc \
      "$prefix_dir"/lib/pkgconfig/libswresample.pc "$prefix_dir"/lib/pkgconfig/libpostproc.pc
rm -rf "$prefix_dir"/include/libavcodec "$prefix_dir"/include/libavformat \
       "$prefix_dir"/include/libavutil "$prefix_dir"/include/libavfilter \
       "$prefix_dir"/include/libavdevice "$prefix_dir"/include/libswscale \
       "$prefix_dir"/include/libswresample "$prefix_dir"/include/libpostproc

cd "$root_dir"
echo "start config"
# 许可口径同 build.sh：去 --enable-gpl / --enable-nonfree，保留 --enable-version3，
# 显式关闭 avfilter / avdevice / swscale（#400）。
./configure --pkg-config-flags="" \
    --cross-prefix=arm-linux-gnueabihf- \
    --target-os=linux \
    --arch=arm \
    --prefix="$prefix_dir" \
    --enable-shared \
    --enable-version3 \
    --disable-avfilter \
    --disable-avdevice \
    --disable-swscale \
    --disable-postproc \
    --disable-debug \
    --disable-doc \
    --disable-ffmpeg \
    --disable-ffplay \
    --disable-ffprobe \
    --disable-x86asm

echo "start make"
$MAKE V=1 #-j

echo "start make install"
$MAKE install
