#!/bin/sh
# Builds a Grok Bot Speaker release: the firmware, the release files, and the copy on the project site that the
# speaker's update page ("Update firmware" in its menu) installs with its "Download and install" button.
#
#   tools/make-release.sh
#
# The version comes from GROKBOT_VERSION in platformio.ini. Writes:
#   release/<version>/   the files for the GitHub release (git-ignored)
#   docs/firmware/       latest.json and the update file, served by GitHub Pages (committed)
# Then commit docs/firmware (and the version bump), push, and publish release/<version>/* with `gh release create`.
set -eu
cd "$(dirname "$0")/.."

UVX=${UVX:-~/.local/bin/uvx}
PIO="$UVX --from platformio pio"
ESPTOOL="$UVX --from esptool==4.8.1 esptool.py"
BOOT_APP0=~/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin

V=$(sed -n 's/.*GROKBOT_VERSION=\\"\([^\\]*\)\\".*/\1/p' platformio.ini | head -1)
[ -n "$V" ] || { echo "no GROKBOT_VERSION in platformio.ini" >&2; exit 1; }
echo "Grok Bot Speaker $V"

$PIO run -e s3audio
B=.pio/build/s3audio
strings -a "$B/firmware.bin" | grep -q 'GROKBOT-SPEAKER-FIRMWARE-ID:' ||
    { echo "the firmware lacks its ID text: the update page would refuse it" >&2; exit 1; }

OUT=release/$V
rm -rf "$OUT"
mkdir -p "$OUT"
cp "$B/firmware.bin" "$OUT/grokbot-speaker-$V-update.bin"
# The complete image for a new board, flashed once over USB at 0x0 (the ESP32-S3's bootloader starts there).
$ESPTOOL --chip esp32s3 merge_bin -o "$OUT/grokbot-speaker-$V.bin" \
    --flash_mode keep --flash_freq keep --flash_size 16MB \
    0x0 "$B/bootloader.bin" 0x8000 "$B/partitions.bin" 0xe000 "$BOOT_APP0" 0x10000 "$B/firmware.bin" >/dev/null
zip -qr "$OUT/grokbot-speaker-$V-licenses.zip" LICENSES
(cd "$OUT" && shasum -a 256 ./*.bin ./*.zip | sed 's| \./| |' > SHA256SUMS.txt)

# The project site keeps only the newest update file.
FW=docs/firmware
rm -rf "$FW"
mkdir -p "$FW"
cp "$OUT/grokbot-speaker-$V-update.bin" "$FW/"
python3 - "$V" "$FW" <<'EOF'
import hashlib, json, pathlib, sys
v, fw = sys.argv[1], pathlib.Path(sys.argv[2])
name = f"grokbot-speaker-{v}-update.bin"
data = (fw / name).read_bytes()
latest = {"version": v,
          "esp32s3": {"file": name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}}
(fw / "latest.json").write_text(json.dumps(latest, indent=2) + "\n")
EOF

echo
ls -l "$OUT" "$FW"
echo
echo "Next: commit docs/firmware (and the version bump), push, then:"
echo "  gh release create v$V --title \"Grok Bot Speaker $V\" --notes-file <notes.md> --latest $OUT/*"
