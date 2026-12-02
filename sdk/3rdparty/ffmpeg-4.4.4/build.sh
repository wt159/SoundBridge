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

# ---------------------------------------------------------------------------
# 清理上一轮的 ffmpeg 产物（doc/distribution-spec.md §7.7 第三层防护）
#
# 为什么只清 ffmpeg 自己的文件，而不是 `rm -rf "$prefix_dir"`：
#   $prefix_dir 是**所有**第三方库共用的安装前缀（Boost / FLAC / SDL2 / Ogg / Vorbis
#   都装到同一目录）。而 sdk/3rdparty/CMakeLists.txt 里 ffmpeg 排在 Boost 之后，
#   无条件删掉整个前缀会把本轮刚装好的 Boost 一起抹掉，紧接着的链接阶段才报错。
# 要防的问题只有一个：`make install` 不会删除已从构建配置里移除的库，于是
# avfilter/avdevice/swscale 这类上一轮（nonfree 口径）留下的 DLL 会存活下来，
# 让「已去 nonfree」的自证失效。逐文件清掉 ffmpeg 的安装物即可达成同一目的。
# ---------------------------------------------------------------------------
rm -f "$prefix_dir"/bin/avcodec-*.dll "$prefix_dir"/bin/avformat-*.dll \
      "$prefix_dir"/bin/avutil-*.dll "$prefix_dir"/bin/avfilter-*.dll \
      "$prefix_dir"/bin/avdevice-*.dll "$prefix_dir"/bin/swscale-*.dll \
      "$prefix_dir"/bin/swresample-*.dll "$prefix_dir"/bin/postproc-*.dll
rm -f "$prefix_dir"/bin/avcodec.lib "$prefix_dir"/bin/avformat.lib \
      "$prefix_dir"/bin/avutil.lib "$prefix_dir"/bin/avfilter.lib \
      "$prefix_dir"/bin/avdevice.lib "$prefix_dir"/bin/swscale.lib \
      "$prefix_dir"/bin/swresample.lib
rm -f "$prefix_dir"/lib/libavcodec.* "$prefix_dir"/lib/libavformat.* \
      "$prefix_dir"/lib/libavutil.* "$prefix_dir"/lib/libavfilter.* \
      "$prefix_dir"/lib/libavdevice.* "$prefix_dir"/lib/libswscale.* \
      "$prefix_dir"/lib/libswresample.* "$prefix_dir"/lib/libpostproc.*
# pkg-config 的 .pc 也要清：残留的 libavfilter.pc 会让下一轮 configure 以为 avfilter
# 还在（`--disable-avfilter` 之外又出现「pkg-config says avfilter exists」的歧义）。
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
# 许可证口径（#400 / doc/distribution-spec.md §6）：
#   --enable-gpl / --enable-nonfree 已移除 ⇒ LGPL version 3 or later，可再分发；
#   --enable-version3 保留（LGPLv3，而不是默认的 LGPLv2.1）；
#   --disable-avfilter/avdevice/swscale 显式关闭：GPL-only 滤镜的宿主，
#   SDK 与 app 内零引用（exe 导入表只有 avcodec/avformat/avutil/swresample）。
# 不得重新引入 --enable-gpl：唯一合法路径是 app/ + sdk/ 整体转 GPLv3。
./configure --pkg-config-flags="" \
    --prefix="$prefix_dir" \
    --ln_s="cp -f" \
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
    --disable-asm
# gcc 11以上的高版本汇编接口不对,直接disable-asm

echo "start make"
$MAKE V=1 #-j

echo "start make install"
$MAKE install
