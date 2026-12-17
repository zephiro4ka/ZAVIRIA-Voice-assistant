#!/usr/bin/env bash
# Сборка установщика для Linux: один файл dist/ZAVIRIA-Setup-<версия>.run.
# Запуск двойным щелчком (или ./ZAVIRIA-Setup.run): распаковывается во временную папку, открывает окно установки,
# после установки или отмены временная папка стирается. Ставится в ~/.local/share/zaviria/app без пароля.
# Инструменты сборки (linuxdeploy и его модуль для Qt) скачиваются в tools/.cache при первом запуске.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/ZAVIRIA"
BUILD="$ROOT/build-release"
CACHE="$ROOT/tools/.cache"
DIST="$ROOT/dist"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/zaviria-pack.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT INT TERM
VERSION="$(sed -n 's/.*kVersion = "\([^"]*\)".*/\1/p' "$SRC/app/Updater.h")"
[ -n "$VERSION" ] || { echo "Не нашла версию в app/Updater.h" >&2; exit 1; }
for tool in cmake ninja xz tar curl; do command -v "$tool" >/dev/null || { echo "Нужна программа: $tool" >&2; exit 1; }; done

echo "== Сборка $VERSION"
cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$BUILD"

echo "== Инструменты"
mkdir -p "$CACHE"
get() { # имя, адрес
    [ -s "$CACHE/$1" ] && return
    curl -fL --retry 3 -o "$CACHE/$1.part" "$2"
    mv "$CACHE/$1.part" "$CACHE/$1"
    chmod +x "$CACHE/$1"
}
get linuxdeploy-x86_64.AppImage https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage
get linuxdeploy-plugin-qt-x86_64.AppImage https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage

echo "== Раскладка"
APPDIR="$WORK/ZAVIRIA.AppDir"
mkdir -p "$APPDIR/usr/bin"
cp "$BUILD/bin/ZAVIRIA" "$APPDIR/usr/bin/"
# только файлы программы — личное (настройки, данные, журналы, модели) из папки сборки не берём
cp -r "$BUILD/bin/runtime" "$APPDIR/usr/bin/runtime"
mkdir -p "$APPDIR/usr/bin/runtime/third_party/espeech"
cp "$SRC/third_party/espeech/"*.py "$APPDIR/usr/bin/runtime/third_party/espeech/"
cat > "$WORK/zaviria.desktop" <<'DESK'
[Desktop Entry]
Type=Application
Name=ZAVIRIA
Icon=zaviria
Exec=ZAVIRIA
Categories=Utility;
DESK
cp "$ROOT/assets/logo.png" "$WORK/zaviria.png"

export QML_SOURCES_PATHS="$SRC/qml"
REAL_QMAKE="$(command -v qmake6 || command -v qmake)"
# Модули Qt — через свою папку ссылок без модуля картинок JPEG XR из KDE: его библиотеки часто нет в системе,
# и linuxdeploy тогда падает (программе он не нужен). qmake подменяем обёрткой, которая указывает на эту папку
FARM="$WORK/qt-plugins"
REAL_PLUG="$("$REAL_QMAKE" -query QT_INSTALL_PLUGINS)"
for dir in "$REAL_PLUG"/*/; do
    name="$(basename "$dir")"; mkdir -p "$FARM/$name"
    for f in "$dir"*; do [ "$(basename "$f")" = kimg_jxr.so ] || ln -s "$f" "$FARM/$name/"; done
done
cat > "$WORK/qmake" <<QM
#!/bin/sh
if [ "\$1" = "-query" ] && [ "\$2" = "QT_INSTALL_PLUGINS" ]; then echo "$FARM"; exit 0; fi
if [ "\$1" = "-query" ] && [ -z "\$2" ]; then "$REAL_QMAKE" -query | sed "s|^QT_INSTALL_PLUGINS:.*|QT_INSTALL_PLUGINS:$FARM|"; exit 0; fi
exec "$REAL_QMAKE" "\$@"
QM
chmod +x "$WORK/qmake"
export QMAKE="$WORK/qmake"
export EXTRA_PLATFORM_PLUGINS="libqwayland.so;libqxcb.so"
export EXTRA_QT_MODULES="waylandclient"
export APPIMAGE_EXTRACT_AND_RUN=1 NO_STRIP=1
"$CACHE/linuxdeploy-x86_64.AppImage" --appdir "$APPDIR" -e "$APPDIR/usr/bin/ZAVIRIA" \
    -d "$WORK/zaviria.desktop" -i "$WORK/zaviria.png" --plugin qt
# окна поверх экрана (LayerShellQt) и рамки окон Wayland — модули, которые linuxdeploy сам не берёт
QTPLUG="$("$QMAKE" -query QT_INSTALL_PLUGINS)"
for dir in wayland-shell-integration wayland-decoration-client wayland-graphics-integration-client; do
    [ -d "$QTPLUG/$dir" ] && mkdir -p "$APPDIR/usr/plugins/$dir" && cp -n "$QTPLUG/$dir/"*.so "$APPDIR/usr/plugins/$dir/"
done
rm -f "$APPDIR/usr/bin/zaviria.ini"
rm -f "$APPDIR/usr/plugins/imageformats/kimg_jxr.so" # без своей библиотеки он всё равно не загрузится

echo "== Упаковка"
mkdir -p "$DIST"
OUT="$DIST/ZAVIRIA-Setup-$VERSION.run"
cat > "$WORK/head.sh" <<'HEAD'
#!/bin/sh
# Установщик ZAVIRIA: распаковка во временную папку и окно установки. Ничего не ставит без твоего выбора.
SELF="$(readlink -f "$0")"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/zaviria-setup.XXXXXX")" || exit 1
trap 'rm -rf "$TMP"' EXIT INT TERM HUP
SKIP=$(awk '/^__PAYLOAD__$/ { print NR + 1; exit }' "$SELF")
if ! tail -n +"$SKIP" "$SELF" | tar -xJ -C "$TMP"; then
    msg="Установщик повреждён или не хватает места во временной папке."
    if command -v kdialog >/dev/null; then kdialog --error "$msg"
    elif command -v zenity >/dev/null; then zenity --error --text="$msg"
    else echo "$msg" >&2; fi
    exit 1
fi
ZAVIRIA_SETUP_ROOT="$TMP/ZAVIRIA.AppDir" ZAVIRIA_SETUP_FILE="$SELF" "$TMP/ZAVIRIA.AppDir/usr/bin/ZAVIRIA" --install "$@"
exit $?
__PAYLOAD__
HEAD
tar -C "$WORK" -cf - ZAVIRIA.AppDir | xz -9e -T0 > "$WORK/payload.tar.xz"
cat "$WORK/head.sh" "$WORK/payload.tar.xz" > "$OUT.part"
chmod +x "$OUT.part"
mv "$OUT.part" "$OUT"
echo "Готово: $OUT ($(du -h "$OUT" | cut -f1))"
