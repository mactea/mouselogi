#!/bin/sh
# 移除 install.sh 安装的程序，保留鼠标设置和笔记。
set -eu
data=${XDG_DATA_HOME:-$HOME/.local/share}
lib="$HOME/.local/lib/mouselogi"
[ -x "$lib/mouselogi.sh" ] && "$lib/mouselogi.sh" --quit || true
[ -d "$lib" ] && find "$lib" -delete
[ -d "$data/gnome-shell/extensions/focus@mouselogi.io" ] && find "$data/gnome-shell/extensions/focus@mouselogi.io" -delete
rm -f "$HOME/.local/bin/mouselogi" "$data/icons/hicolor/scalable/apps/mouselogi.svg" \
    "$data/applications/mouselogi.desktop" "$data/applications/io.mouselogi.Settings.desktop" \
    "$data/applications/io.mouselogi.Notes.desktop" "${XDG_CONFIG_HOME:-$HOME/.config}/autostart/mouselogi.desktop"
echo "已移除。鼠标设置和笔记仍保留。"
