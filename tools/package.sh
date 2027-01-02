#!/bin/bash
# Make the Mac installer: build/WSJT-W-<version>-<WSJT-X version>-macOS-arm64.dmg
# Run tools/dev.sh build first. The app in it doesn't need Homebrew.
# For a release, do both in a fresh clone of the release commit, outside your
# home folder: compiled programs contain the path they were built in.
# It is signed "ad hoc" (no Apple certificate), so a downloaded copy has to be
# approved in System Settings the first time.
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD
brew=/opt/homebrew
stage=$root/build/package
app=$stage/WSJT-W.app
bin=$app/Contents/MacOS

rm -rf "$stage"
cmake --install build --prefix "$stage" > build/package.log
# WSJT-X's own installer notes: they name WSJT-X and send people to its helpers.
rm -f "$stage/ReadMe.txt" "$stage/com.wsjtx.sysctl.plist"

version=$(plutil -extract CFBundleVersion raw "$app/Contents/Info.plist")
base=$(sed -nE 's/^set \(WSJTX_BASE_VERSION "(.*)"\)/\1/p' CMakeLists.txt)

# WSJT-X installs the Hamlib programs as links that don't work once moved.
for f in rigctl rigctld rigctlcom; do
  rm -f "$bin/$f-wsjtx"
  cp -L "$brew/opt/hamlib/bin/$f" "$bin/$f-wsjtx"
  chmod u+w "$bin/$f-wsjtx"
done

# Copy in Qt and the other libraries, for the main program and its helpers.
helpers=()
for f in "$bin"/*; do
  [ "$(basename "$f")" = WSJT-W ] || helpers+=("-executable=$f")
done
"$brew/opt/qt@5/bin/macdeployqt" "$app" -verbose=1 -libpath="$brew/lib" \
  "${helpers[@]}" 2>&1 | tee -a build/package.log
if grep -q ERROR build/package.log; then exit 1; fi

# macdeployqt misses these two, needed by the Fortran and WebP libraries.
for f in gcc/lib/gcc/current/libgcc_s.1.1.dylib webp/lib/libsharpyuv.0.dylib; do
  cp -L "$brew/opt/$f" "$app/Contents/Frameworks/"
  chmod u+w "$app/Contents/Frameworks/$(basename "$f")"
done

# Qt's on-screen keyboard isn't used, and brings Qt Quick with it.
rm -rf "$app/Contents/PlugIns/platforminputcontexts" \
  "$app/Contents/PlugIns/virtualkeyboard" \
  "$app/Contents/Frameworks"/Qt{VirtualKeyboard,Quick,Qml,QmlModels}.framework

# Nothing may still point at Homebrew, and the newest library sets the oldest
# macOS the app can run on.
minimum=11.0
while IFS= read -r f; do
  file -b "$f" | grep -q Mach-O || continue
  case $f in
    *.dylib) install_name_tool -id "@rpath/$(basename "$f")" "$f" 2>/dev/null ;;
  esac
  if otool -L "$f" | tail -n +2 | grep -q "$brew"; then
    echo "still uses Homebrew: $f" >&2
    otool -L "$f" | grep "$brew" >&2
    exit 1
  fi
  for lib in $(otool -L "$f" | awk '/^\t@/{print $1}'); do
    case $lib in
      *.framework/*) lib=$(echo "$lib" | sed 's|.*/\([^/]*\.framework/.*\)|\1|') ;;
      *) lib=$(basename "$lib") ;;
    esac
    [ -e "$app/Contents/Frameworks/$lib" ] || [ "$lib" = "$(basename "$f")" ] ||
      { echo "missing library $lib, needed by $f" >&2; exit 1; }
  done
  for rpath in $(otool -l "$f" | awk '/LC_RPATH/{r=1} r&&/ path /{print $2; r=0}'); do
    case $rpath in "$brew"*) install_name_tool -delete_rpath "$rpath" "$f" 2>/dev/null ;; esac
  done
  needs=$(otool -l "$f" | awk '/LC_BUILD_VERSION/{b=1} b&&/minos/{print $2; exit}')
  minimum=$(printf '%s\n' "$minimum" "${needs:-0}" | sort -V | tail -1)
done < <(find "$app" -type f)
plutil -replace LSMinimumSystemVersion -string "$minimum" "$app/Contents/Info.plist"

if grep -rqF "$HOME/" "$app"; then
  echo "Warning: the app contains paths in $HOME. Don't publish this one." >&2
fi

# Licences: ours (from WSJT-X) and those of the bundled libraries.
licences=$stage/Licences
mkdir -p "$licences"
cp COPYING "$licences/WSJT-W and WSJT-X - COPYING.txt"
cp AUTHORS "$licences/WSJT-W and WSJT-X - AUTHORS.txt"
{
  echo "WSJT-W $version is GPL-3.0. Source: https://github.com/ww8l/wsjt-w (tag v$version-$base)"
  echo
  echo "Libraries in the app, as packaged by Homebrew (https://brew.sh), unchanged"
  echo "except for the paths they load each other from:"
  echo
} > "$licences/Bundled libraries.txt"
# The package each library came from, found by looking for it in Homebrew.
formulas=$(
  for f in "$app"/Contents/Frameworks/*.dylib; do
    for d in "$brew"/opt/*/lib/"$(basename "$f")" "$brew"/opt/gcc/lib/gcc/current/"$(basename "$f")"; do
      [ -e "$d" ] && readlink -f "$d" && break
    done || { echo "no package found for $f" >&2; exit 1; }
  done | sed -E "s|$brew/Cellar/([^/]+)/.*|\1|" | sort -u
)
for formula in qt@5 $formulas; do
  cellar=$(cd "$brew/opt/$formula" && pwd -P)
  # The recipe Homebrew kept with the installed version, not the latest one.
  recipe=$(ls "$cellar"/.brew/*.rb | head -1)
  {
    echo "$formula $(basename "$cellar")"
    sed -nE 's/^  (homepage|url) "([^"]+)".*/  \2/p' "$recipe" | head -2
    echo
  } >> "$licences/Bundled libraries.txt"
  for f in "$cellar"/COPYING* "$cellar"/COPYRIGHT* "$cellar"/LICEN[CS]E*; do
    [ -f "$f" ] && cp "$f" "$licences/$formula - $(basename "$f" .txt).txt"
  done
done

sed "s/@VERSION@/$version/g; s/@MINIMUM@/$minimum/g" tools/install-notes.txt \
  > "$stage/Read me first.txt"
ln -s /Applications "$stage/Applications"

codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"

dmg=$root/build/WSJT-W-$version-$base-macOS-arm64.dmg
rm -f "$dmg"
hdiutil create -quiet -volname "WSJT-W $version" -srcfolder "$stage" \
  -format UDZO "$dmg"
echo "Made $dmg (needs macOS $minimum or later)"
shasum -a 256 "$dmg"
