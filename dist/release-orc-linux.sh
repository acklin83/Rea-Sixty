#!/usr/bin/env bash
# ORC for Linux, the tarball (plan .local-docs/orc-extensions-plan.md, section 19,
# L8; Frank 17.12.2026: "tarball", the same as Rea-Sixty's Linux package).
#
# ORC on Linux has the UF8, the UF1 and the UC1, the DAW Bridge and the extensions,
# no RME TotalMix and no MoreMe (orc/OrcConfig.h kRme). The settings open in the
# default browser (orc/OrcLinux.cpp).
#
# Pre-reqs: extension/build/orc built on Linux (ubuntu:22.04, as the CI's Linux job,
# for the glibc floor), with its bundled libusb and resources/ beside it (the CMake
# POST_BUILD step puts them there).
#
# Run:    ./dist/release-orc-linux.sh [build dir]
# Output: dist/orc-linux-<version>.tar.gz, one folder ORC/ with install.sh in it.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${1:-$REPO_ROOT/extension/build}"
DIST_DIR="$REPO_ROOT/dist"
VERSION="$(sed -n 's/^set(MACOSX_BUNDLE_SHORT_VERSION_STRING \(.*\))$/\1/p' "$REPO_ROOT/extension/CMakeLists.txt")"
STAGE="$DIST_DIR/stage-orc-linux-$VERSION/ORC"
TGZ="$DIST_DIR/orc-linux-$VERSION.tar.gz"

[[ -x "$BUILD_DIR/orc" ]] || { echo "ERROR: $BUILD_DIR/orc not built. cmake --build $BUILD_DIR --target orc"; exit 1; }
[[ -d "$BUILD_DIR/resources/settings" ]] || { echo "ERROR: $BUILD_DIR/resources missing (the POST_BUILD step)"; exit 1; }

echo "==> Stage $STAGE"
rm -rf "$(dirname "$STAGE")"
mkdir -p "$STAGE"
cp -f "$BUILD_DIR/orc" "$STAGE/orc"
cp -R "$BUILD_DIR/resources" "$STAGE/resources"
shopt -s nullglob
LIBS=()
for lib in "$BUILD_DIR"/libusb-1.0.so.*; do cp -f "$lib" "$STAGE/"; LIBS+=("$(basename "$lib")"); done
shopt -u nullglob
[[ ${#LIBS[@]} -ge 1 ]] || { echo "ERROR: no bundled libusb beside $BUILD_DIR/orc"; exit 1; }

# The same floor as Rea-Sixty's Linux package (dist/check-linux-abi.py).
python3 "$REPO_ROOT/dist/check-linux-abi.py" "$STAGE/orc" "${LIBS[@]/#/$STAGE/}"

cat > "$STAGE/99-orc.rules" <<'RULES'
# Solid State Logic UF8, UF1 and UC1: USB access for ORC (and Rea-Sixty) without root.
SUBSYSTEM=="usb",    ATTRS{idVendor}=="31e9", MODE="0666", TAG+="uaccess"
SUBSYSTEM=="hidraw", ATTRS{idVendor}=="31e9", MODE="0666", TAG+="uaccess"
RULES

cat > "$STAGE/install.sh" <<'INSTALL'
#!/usr/bin/env bash
# Installs ORC for this user: the program into ~/.local/share/ORC, a launcher with
# "Settings" and "Quit", .orcext files opening in ORC. The USB rule needs root once.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
DEST="${XDG_DATA_HOME:-$HOME/.local/share}/ORC"
APPS="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
MIME="${XDG_DATA_HOME:-$HOME/.local/share}/mime"

echo "ORC goes to $DEST"
mkdir -p "$DEST" "$APPS" "$MIME/packages"
cp -R "$HERE/." "$DEST/"
chmod +x "$DEST/orc"

cat > "$APPS/orc.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=ORC
Comment=SSL UF8, UF1 and UC1 for your DAW
Exec="$DEST/orc" %f
Terminal=false
Categories=AudioVideo;Audio;
MimeType=application/x-orcext;
Actions=Settings;Quit;

[Desktop Action Settings]
Name=Settings
Exec="$DEST/orc"

[Desktop Action Quit]
Name=Quit ORC
Exec="$DEST/orc" --quit
EOF

cat > "$MIME/packages/orc.xml" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">
  <mime-type type="application/x-orcext">
    <comment>ORC extension</comment>
    <glob pattern="*.orcext"/>
  </mime-type>
</mime-info>
EOF
command -v update-mime-database >/dev/null && update-mime-database "$MIME" || true
command -v update-desktop-database >/dev/null && update-desktop-database "$APPS" || true

if [[ ! -f /etc/udev/rules.d/99-orc.rules ]]; then
    echo "The surfaces need a USB rule, once, as root:"
    sudo install -m 644 "$HERE/99-orc.rules" /etc/udev/rules.d/99-orc.rules
    sudo udevadm control --reload-rules
    sudo udevadm trigger
fi
echo "Done. Start ORC from your applications; it opens its settings in your browser."
INSTALL
chmod +x "$STAGE/install.sh"

cat > "$STAGE/INSTALL.txt" <<EOF
ORC $VERSION for Linux

  ./install.sh

installs ORC for you (into ~/.local/share/ORC) with a launcher, and asks for root
once for the USB rule (99-orc.rules into /etc/udev/rules.d).

Start ORC from your applications: its settings open in your browser, and starting
ORC again opens them again. With "Open at login" (General) it starts with no page.
"Quit ORC" in the launcher's menu, or: orc --quit.

On Linux, ORC has the UF8, the UF1 and the UC1 for your DAW (the DAW Bridge:
Mackie Control or HUI on the MIDI ports "ORC DAW 1" to "ORC DAW 3") and runs
extensions. RME TotalMix and MoreMe are not part of ORC on Linux.

Requires glibc 2.34 or newer (Ubuntu 22.04+, Debian 12+, Fedora 35+).
Plug the UF8 and the UC1 into separate USB ports.
EOF

echo "==> Pack $TGZ"
rm -f "$TGZ"
tar -C "$(dirname "$STAGE")" -czf "$TGZ" ORC
ls -lh "$TGZ"
