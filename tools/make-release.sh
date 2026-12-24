#!/bin/sh
# Builds a Grok Bot Speaker release and the project site that goes with it.
#
#   tools/make-release.sh v0.3.0        # the tag must match GROKBOT_VERSION in platformio.ini
#
# Writes release/<version>/:
#   grokbot-speaker-<version>-update.bin   the app alone, for the update page and automatic updates (keeps settings)
#   grokbot-speaker-<version>.bin          the complete image for a new board, flashed once over USB at 0x0
#   grokbot-speaker-<version>-licenses.zip, SHA256SUMS.txt
#   site/                                  docs/ (the user guide) plus firmware/latest.json and the update file
# The release workflow (.github/workflows/firmware.yml) runs this for a pushed v* tag, publishes the release and
# then deploys site/ to GitHub Pages, where the speakers' update page and automatic updates read it.
# Locally PlatformIO and esptool run through uvx; set PIO and ESPTOOL to use others (CI: PIO=pio ESPTOOL=esptool.py).
set -eu
cd "$(dirname "$0")/.."

PIO=${PIO:-"$HOME/.local/bin/uvx --from platformio pio"}
ESPTOOL=${ESPTOOL:-"$HOME/.local/bin/uvx --from esptool==4.8.1 esptool.py"}
BOOT_APP0=$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin

V=$(sed -n 's/.*GROKBOT_VERSION=\\"\([^\\]*\)\\".*/\1/p' platformio.ini | head -1)
[ -n "$V" ] || { echo "no GROKBOT_VERSION in platformio.ini" >&2; exit 1; }
if [ $# -gt 0 ] && [ "$1" != "v$V" ]; then
    echo "the tag $1 doesn't match GROKBOT_VERSION $V in platformio.ini" >&2
    exit 1
fi
echo "Grok Bot Speaker $V"

$PIO run -e s3audio
B=.pio/build/s3audio
# grep on the file itself (not strings | grep -q, which fails under pipefail when grep stops reading early).
grep -a -q 'GROKBOT-SPEAKER-FIRMWARE-ID:' "$B/firmware.bin" ||
    { echo "the firmware lacks its ID text: the update page would refuse it" >&2; exit 1; }

OUT=release/$V
rm -rf "$OUT"
mkdir -p "$OUT"
cp "$B/firmware.bin" "$OUT/grokbot-speaker-$V-update.bin"
# The complete image for a new board (the ESP32-S3's bootloader starts at 0x0).
$ESPTOOL --chip esp32s3 merge_bin -o "$OUT/grokbot-speaker-$V.bin" \
    --flash_mode keep --flash_freq keep --flash_size 16MB \
    0x0 "$B/bootloader.bin" 0x8000 "$B/partitions.bin" 0xe000 "$BOOT_APP0" 0x10000 "$B/firmware.bin" >/dev/null
zip -qr "$OUT/grokbot-speaker-$V-licenses.zip" LICENSES
(cd "$OUT" && shasum -a 256 ./*.bin ./*.zip | sed 's| \./| |' > SHA256SUMS.txt)

tools/make-site.sh "$OUT/grokbot-speaker-$V-update.bin" "$V" "$OUT/site"

echo
ls -l "$OUT" "$OUT/site/firmware"
