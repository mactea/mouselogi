#!/bin/sh
# 编译两个后台程序到指定目录。需要 gcc 和 libsystemd-dev。
set -eu
here=$(dirname -- "$(readlink -f -- "$0")")
out=${1:?用法：build.sh 输出目录}
flags="-std=gnu11 -Os -flto -Wall -Wextra -Wformat-truncation=0 -fstack-protector-strong -D_FORTIFY_SOURCE=2 -fPIE -pie
    -ffunction-sections -Wl,--gc-sections,--as-needed,-z,relro,-z,now -s"
mkdir -p "$out"
${CC:-cc} $flags "$here/engine.c" -o "$out/mouselogi-engine" -pthread
${CC:-cc} $flags "$here/tray.c" -o "$out/mouselogi-tray" -lsystemd
