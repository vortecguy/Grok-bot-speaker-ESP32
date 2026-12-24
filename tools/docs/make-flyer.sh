#!/bin/sh
# Prints the user guide (docs/index.html) to docs/Grok-Bot-Speaker-flyer.pdf, US Letter.
#
#   tools/docs/make-flyer.sh
#
# The flyer is the guide page itself: its @media print rules lay it out for paper. Edit docs/index.html (and
# redraw the diagrams with tools/docs/make_images.py if the light or buttons changed), then run this and look the
# PDF over before committing. Needs Google Chrome or Chromium; set CHROME to use another path.
set -eu
cd "$(dirname "$0")/../.."

if [ -z "${CHROME:-}" ]; then
    for c in "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" \
             "/Applications/Chromium.app/Contents/MacOS/Chromium" \
             google-chrome google-chrome-stable chromium chromium-browser; do
        if [ -x "$c" ] || command -v "$c" >/dev/null 2>&1; then CHROME=$c; break; fi
    done
fi
[ -n "${CHROME:-}" ] || { echo "Chrome not found: set CHROME to its path" >&2; exit 1; }

out=docs/Grok-Bot-Speaker-flyer.pdf
"$CHROME" --headless=new --disable-gpu --no-pdf-header-footer --print-to-pdf="$PWD/$out" \
    "file://$PWD/docs/index.html" 2>/dev/null
echo "wrote $out ($(wc -c <"$out" | tr -d ' ') bytes)"
