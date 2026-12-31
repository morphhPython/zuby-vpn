#!/usr/bin/env bash
# Builds a self-contained Linux x86_64 AppImage for zuby-vpn.
# Needs: an already built ./build/zuby-vpn, ./bin/sing-box, Qt 6 (qmake6),
# curl, file, standard coreutils. Downloads linuxdeploy/appimagetool locally.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:-$ROOT/zuby-vpn-1.1.0-x86_64.AppImage}"
WORK="$(mktemp -d /tmp/zuby-appimage-XXXXXX)"
trap 'rm -rf "$WORK"' EXIT

QT_PREFIX="$(qmake6 -query QT_INSTALL_PREFIX)"
QT_PLUGINS="$(qmake6 -query QT_INSTALL_PLUGINS)"
QT_QML="$(qmake6 -query QT_INSTALL_QML)"
APP="$WORK/AppDir"

mkdir -p "$WORK/tools" "$APP/usr/bin/bin" "$APP/usr/lib" \
         "$APP/usr/plugins/platforms" "$APP/usr/plugins/xcbglintegrations" \
         "$APP/usr/plugins/platforminputcontexts" "$APP/usr/plugins/imageformats" \
         "$APP/usr/plugins/iconengines" "$APP/usr/plugins/generic" "$APP/usr/qml"

cd "$WORK/tools"
curl -fsSL -o linuxdeploy.AppImage \
    https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage
curl -fsSL -o linuxdeploy-plugin-qt.AppImage \
    https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage
curl -fsSL -o appimagetool.AppImage \
    https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage
chmod +x *.AppImage
ln -sf linuxdeploy-plugin-qt.AppImage linuxdeploy-plugin-qt

# Let linuxdeploy pull the Qt/third-party libs; the Qt plugin may stop on an
# optional image-format plugin, so do not fail the build here - the remaining
# libraries are collected explicitly below.
export PATH="$WORK/tools:$PATH" QMAKE="$(command -v qmake6)"
./linuxdeploy.AppImage --appimage-extract-and-run \
    --appdir "$APP" \
    -e "$ROOT/build/zuby-vpn" \
    -d "$ROOT/packaging/zuby-vpn.desktop" \
    -i "$ROOT/packaging/zuby-vpn.png" \
    --plugin qt >/dev/null 2>&1 || true

# Platform plugins we actually ship.
cp "$QT_PLUGINS/platforms/libqxcb.so" "$QT_PLUGINS/platforms/libqwayland.so" \
   "$QT_PLUGINS/platforms/libqwayland-generic.so" "$QT_PLUGINS/platforms/libqwayland-egl.so" \
   "$APP/usr/plugins/platforms/" 2>/dev/null || true
cp "$QT_PLUGINS/xcbglintegrations/"*.so "$APP/usr/plugins/xcbglintegrations/" 2>/dev/null || true
cp "$QT_PLUGINS/platforminputcontexts/libcomposeplatforminputcontextplugin.so" \
   "$APP/usr/plugins/platforminputcontexts/" 2>/dev/null || true
for f in libqsvg.so libqico.so libqjpeg.so libqgif.so; do
    cp "$QT_PLUGINS/imageformats/$f" "$APP/usr/plugins/imageformats/" 2>/dev/null || true
done
cp "$QT_PLUGINS/iconengines/libqsvgicon.so" "$APP/usr/plugins/iconengines/" 2>/dev/null || true
cp "$QT_PLUGINS/generic/"*.so "$APP/usr/plugins/generic/" 2>/dev/null || true

# QML modules imported by qml/Main.qml.
cp -r "$QT_QML/QtQuick" "$QT_QML/QtQml" "$QT_QML/QtCore" "$APP/usr/qml/"
[ -d "$QT_QML/Qt" ] && cp -r "$QT_QML/Qt" "$APP/usr/qml/"

# Engine binary: AppController looks for <app dir>/bin/sing-box.
cp "$ROOT/bin/sing-box" "$APP/usr/bin/bin/sing-box"
cp "$ROOT/packaging/zuby-vpn.desktop" "$ROOT/packaging/zuby-vpn.png" "$APP/"

cat > "$APP/AppRun" <<'APPRUN'
#!/bin/sh
HERE="$(dirname "$(readlink -f "$0")")"
export LD_LIBRARY_PATH="$HERE/usr/lib:$HERE/usr/lib/qt6${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="$HERE/usr/plugins"
export QML2_IMPORT_PATH="$HERE/usr/qml"
export QT_QPA_PLATFORM_PLUGIN_PATH="$HERE/usr/plugins/platforms"
export QT_QPA_PLATFORMTHEME=""
exec "$HERE/usr/bin/zuby-vpn" "$@"
APPRUN
chmod +x "$APP/AppRun"

# Transitive non-glibc library closure. LD_LIBRARY_PATH points ldd at the
# Qt prefix so dependencies of QML plugins (which carry a relative RUNPATH)
# resolve and get copied too.
export LD_LIBRARY_PATH="$APP/usr/lib:$QT_PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
for _ in 1 2 3; do
    find "$APP/usr/bin" "$APP/usr/plugins" "$APP/usr/qml" -type f \( -name "*.so*" -o -name zuby-vpn \) |
    while read -r f; do
        file -b "$f" | grep -q ELF || continue
        ldd "$f" 2>/dev/null | awk '/=> \//{print $3}' |
        while read -r lib; do
            base="$(basename "$lib")"
            case "$base" in
                libc.so*|libm.so*|libdl.so*|libpthread.so*|librt.so*|libgcc_s.so*|libstdc++.so*|ld-linux*) continue ;;
            esac
            [ -f "$APP/usr/lib/$base" ] || cp -L "$lib" "$APP/usr/lib/$base" 2>/dev/null || true
        done
    done
done

ARCH=x86_64 "$WORK/tools/appimagetool.AppImage" --appimage-extract-and-run "$APP" "$OUT"
chmod +x "$OUT"
echo "built: $OUT"
