#!/bin/sh
# The project site for GitHub Pages: docs/ (the user guide) plus the update feed for one release, firmware/latest.json
# and the update file beside it, read by the speakers' update page and automatic updates.
#
#   tools/make-site.sh <grokbot-speaker-<version>-update.bin> <version> <out dir>
#
# Used by make-release.sh for a new release, and by the workflow to republish the guide with the latest release's
# feed when docs/ changes on main.
set -eu
cd "$(dirname "$0")/.."
BIN=$1 V=$2 SITE=$3

rm -rf "$SITE"
mkdir -p "$SITE"
cp -R docs/. "$SITE/"
rm -rf "$SITE/firmware"
mkdir -p "$SITE/firmware"
cp "$BIN" "$SITE/firmware/grokbot-speaker-$V-update.bin"
python3 - "$V" "$SITE/firmware" <<'EOF'
import hashlib, json, pathlib, sys
v, fw = sys.argv[1], pathlib.Path(sys.argv[2])
name = f"grokbot-speaker-{v}-update.bin"
data = (fw / name).read_bytes()
latest = {"version": v,
          "esp32s3": {"file": name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}}
(fw / "latest.json").write_text(json.dumps(latest, indent=2) + "\n")
EOF
