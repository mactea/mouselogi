#!/bin/sh
# 只为当前用户安装，不需要管理员密码。重复运行即为升级。
set -eu
here=$(dirname -- "$(readlink -f -- "$0")")
data=${XDG_DATA_HOME:-$HOME/.local/share}
lib="$HOME/.local/lib/mouselogi"
if ! /usr/bin/python3 -c 'import gi
for name, version in (("Gtk", "4.0"), ("Adw", "1"), ("Secret", "1")): gi.require_version(name, version)
from gi.repository import Adw; Adw.AlertDialog' 2>/dev/null; then
    echo "缺少系统组件，请改用 deb 安装包（会自动补齐）。" >&2
    exit 1
fi
build=$(mktemp -d)
trap 'find "$build" -delete' EXIT
if ! "$here/src/build.sh" "$build"; then
    echo "无法编译后台程序，请改用 deb 安装包。" >&2
    exit 1
fi
install -d "$lib/mouselogi/icons" "$HOME/.local/bin"
install -m 755 "$build"/mouselogi-* "$lib/"
# 旧版留下的后台模块。
for name in engine gestures hidpp tray; do rm -f "$lib/mouselogi/$name.py"; done
install -m 755 "$here/mouselogi.sh" "$lib/"
install -m 644 "$here"/mouselogi/*.py "$lib/mouselogi/"
install -m 644 "$here"/mouselogi/icons/*.svg "$lib/mouselogi/icons/"
ln -sfn "$lib/mouselogi.sh" "$HOME/.local/bin/mouselogi"
install -Dm 644 -t "$data/icons/hicolor/scalable/apps" "$here/packaging/mouselogi.svg"
install -Dm 644 -t "$data/gnome-shell/extensions/focus@mouselogi.io" "$here"/extension/*
install -d "$data/applications"
for file in "$here"/packaging/*.desktop; do
    # 写绝对路径，桌面环境不一定把 ~/.local/bin 放进 PATH。
    sed "s|^Exec=mouselogi|Exec=\"$lib/mouselogi.sh\"|" "$file" > "$data/applications/$(basename "$file")"
done
update-desktop-database "$data/applications" 2>/dev/null || true
if [ ! -w /dev/uinput ]; then
    echo "已安装，但当前用户没有控制鼠标的权限，请再安装 deb 安装包。"
else
    echo "已安装。在应用列表中打开「MouseLogi 鼠标设置」。"
fi
