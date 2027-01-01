#!/bin/sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
build_dir="$script_dir/build"
package_dir="$build_dir/appimage"
appdir="$package_dir/AppDir"
output_dir="$script_dir/dist"
output_file="$output_dir/SpellForce-PAK-Tool-Linux-x86_64.AppImage"
desktop_name=spellforce-pak-tool.desktop
binary_name=spellforce-pak-tool
icon_name=spellforce-pak-tool
linuxdeploy=${LINUXDEPLOY:-linuxdeploy}
real_qmake=${QMAKE:-$(command -v qmake6)}

if ! command -v "$linuxdeploy" >/dev/null 2>&1; then
    printf 'linuxdeploy was not found. Set LINUXDEPLOY or add it to PATH.\n' >&2
    exit 1
fi
if ! command -v linuxdeploy-plugin-qt >/dev/null 2>&1; then
    printf 'linuxdeploy-plugin-qt was not found on PATH.\n' >&2
    exit 1
fi
if [ -z "${LDAI_RUNTIME_FILE:-}" ] || [ ! -f "$LDAI_RUNTIME_FILE" ]; then
    printf 'Set LDAI_RUNTIME_FILE to the AppImage type 2 runtime file.\n' >&2
    exit 1
fi

"$script_dir/build.sh"
rm -rf "$package_dir"
mkdir -p "$appdir/usr/bin" \
    "$appdir/usr/share/applications" \
    "$appdir/usr/share/icons/hicolor/512x512/apps" \
    "$output_dir"
rm -f "$output_dir/DragonUnPACKer-Linux-x86_64.AppImage"
install -m755 "$build_dir/$binary_name" "$appdir/usr/bin/$binary_name"
install -m644 "$script_dir/$desktop_name" "$appdir/usr/share/applications/$desktop_name"
install -m644 "$script_dir/assets/$icon_name.png" "$appdir/usr/share/icons/hicolor/512x512/apps/$icon_name.png"

qt_plugins_dir="$package_dir/qt-plugins"
system_qt_plugins=$("$real_qmake" -query QT_INSTALL_PLUGINS)
mkdir -p "$qt_plugins_dir"
cp -a "$system_qt_plugins"/. "$qt_plugins_dir"/
find "$qt_plugins_dir" -type f -name 'kimg_*.so' -delete
# These optional host plugins pull in PDF, SVG, and QML stacks unused by this app.
rm -f "$qt_plugins_dir/iconengines/libqsvgicon.so" \
    "$qt_plugins_dir/imageformats/libqpdf.so" \
    "$qt_plugins_dir/imageformats/libqsvg.so" \
    "$qt_plugins_dir/platforminputcontexts/libqtvirtualkeyboardplugin.so"
cat > "$package_dir/qmake6-appimage" <<'QMAKE_WRAPPER'
#!/bin/sh
set -eu
real_qmake=${REAL_QMAKE:-qmake6}
if [ "${1:-}" = "-query" ]; then
    "$real_qmake" "$@" | sed "s|^QT_INSTALL_PLUGINS:.*$|QT_INSTALL_PLUGINS:$APPIMAGE_QT_PLUGIN_DIR|"
else
    exec "$real_qmake" "$@"
fi
QMAKE_WRAPPER
chmod +x "$package_dir/qmake6-appimage"
REAL_QMAKE="$real_qmake"
APPIMAGE_QT_PLUGIN_DIR="$qt_plugins_dir"
QMAKE="$package_dir/qmake6-appimage"
export REAL_QMAKE APPIMAGE_QT_PLUGIN_DIR QMAKE

cd "$package_dir"
LDAI_NO_APPSTREAM=1 NO_STRIP=true "$linuxdeploy" \
    --appdir "$appdir" \
    --executable "$appdir/usr/bin/$binary_name" \
    --desktop-file "$appdir/usr/share/applications/$desktop_name" \
    --icon-file "$appdir/usr/share/icons/hicolor/512x512/apps/$icon_name.png" \
    --plugin qt \
    --output appimage

set -- "$package_dir"/*.AppImage
if [ "$#" -ne 1 ] || [ ! -f "$1" ]; then
    printf 'linuxdeploy did not produce exactly one AppImage in %s.\n' "$package_dir" >&2
    exit 1
fi
install -m755 "$1" "$output_file"
printf 'Created %s\n' "$output_file"
