#!/bin/sh
# 用已编译的程序生成安装包、便携版和在线更新信息。需要 nsis 和 zip。
# 用法：package.sh 程序目录 输出目录
set -eu
here=$(dirname -- "$(readlink -f -- "$0")")
root=$(readlink -f -- "$here/../..")
bin=$(readlink -f -- "$1")
mkdir -p "$2"
out=$(readlink -f -- "$2")
version=$(sed -n 's/^#define MOUSELOGI_VERSION "\(.*\)"$/\1/p' "$root/src/Version.h")
numbers=$(sed -n 's/^#define MOUSELOGI_VERSION_NUMBERS //p' "$root/src/Version.h" | tr , .)
if [ "$numbers" != "$version.0" ] || [ "$(cat "$root/linux/packaging/VERSION")" != "$version" ]; then
    echo "版本号不一致，请检查 src/Version.h 和 linux/packaging/VERSION" >&2
    exit 1
fi
setup="$out/MouseLogi-$version-setup.exe"
portable="$out/MouseLogi-$version-portable.zip"
makensis -V2 -WX -INPUTCHARSET UTF8 "-DVERSION=$version" "-DBIN=$bin" "-DOUTPUT=$setup" "$here/installer.nsi"
rm -f "$portable"
zip -jq "$portable" "$bin/MouseLogiNative.exe" "$bin/MouseLogiNotes.exe"
{
    echo MouseLogiUpdate/1
    echo "version=$version"
    echo "size=$(stat -c %s "$setup")"
    echo "sha256=$(sha256sum "$setup" | cut -d ' ' -f 1)"
} > "$out/update.txt"
ls -l "$out"
