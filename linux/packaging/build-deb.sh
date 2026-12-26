#!/bin/sh
# 生成 linux/dist/mouselogi_版本_架构.deb，不需要管理员权限。
set -eu
umask 022
here=$(dirname -- "$(readlink -f -- "$0")")
root=$(dirname -- "$here")
version=$(cat "$here/VERSION")
arch=$(dpkg --print-architecture)
stage=$(mktemp -d)
trap 'find "$stage" -delete' EXIT
chmod 755 "$stage"
lib="$stage/usr/lib/mouselogi"
install -d "$stage/DEBIAN" "$stage/usr/bin" "$lib/mouselogi/icons"
install -m 755 "$root/mouselogi.sh" "$lib/"
"$root/src/build.sh" "$lib"
install -m 644 "$root"/mouselogi/*.py "$lib/mouselogi/"
install -m 644 "$root"/mouselogi/icons/*.svg "$lib/mouselogi/icons/"
ln -s ../lib/mouselogi/mouselogi.sh "$stage/usr/bin/mouselogi"
install -Dm 644 -t "$stage/usr/share/applications" "$here"/*.desktop
install -Dm 644 -t "$stage/usr/share/icons/hicolor/scalable/apps" "$here/mouselogi.svg"
install -Dm 644 -t "$stage/usr/share/gnome-shell/extensions/focus@mouselogi.io" "$root"/extension/*
install -Dm 644 -t "$stage/usr/lib/udev/rules.d" "$here/70-mouselogi.rules"
install -d "$stage/usr/lib/modules-load.d"
echo uinput > "$stage/usr/lib/modules-load.d/mouselogi.conf"
cat > "$stage/DEBIAN/control" <<END
Package: mouselogi
Version: $version
Architecture: $arch
Maintainer: MouseLogi <mouselogi@localhost>
Depends: libc6 (>= 2.38), libsystemd0, python3 (>= 3.10), python3-gi, gir1.2-gtk-4.0, gir1.2-adw-1 (>= 1.5), gir1.2-secret-1
Section: utils
Priority: optional
Description: 鼠标按键设置工具和云写字板
 用中文界面设置鼠标侧键、中键、滚轮和罗技特殊按键。
END
cat > "$stage/DEBIAN/postinst" <<'END'
#!/bin/sh
set -e
if [ "$1" = configure ]; then
    modprobe uinput 2>/dev/null || true
    if [ -d /run/udev ]; then
        udevadm control --reload || true
        udevadm trigger --action=change --subsystem-match=input --subsystem-match=hidraw || true
        udevadm trigger --action=change --sysname-match=uinput || true
    fi
fi
END
chmod 755 "$stage/DEBIAN/postinst"
mkdir -p "$root/dist"
dpkg-deb --root-owner-group --build "$stage" "$root/dist/mouselogi_${version}_${arch}.deb"
