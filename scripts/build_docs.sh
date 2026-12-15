#!/bin/bash
# Renders docs/architecture.md to docs/architecture.pdf. Needs pandoc and Chrome.
set -euo pipefail
cd "$(dirname "$0")/../docs"

CHROME="${CHROME:-/Applications/Google Chrome.app/Contents/MacOS/Google Chrome}"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

pandoc architecture.md --from gfm --to html5 --standalone --embed-resources \
    --css print.css --metadata pagetitle="Exchange Simulator: how it works" -o "$tmp/doc.html"
"$CHROME" --headless --disable-gpu --user-data-dir="$tmp/profile" --no-pdf-header-footer \
    --print-to-pdf="$PWD/architecture.pdf" "file://$tmp/doc.html" 2> /dev/null
