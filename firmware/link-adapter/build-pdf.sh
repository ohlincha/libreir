#!/bin/sh
# Printable build guide: BUILD.md -> BUILD.pdf (A4, style in print.css). Needs pandoc and google-chrome or chromium.
set -e
cd "$(dirname "$0")"
chrome=$(command -v google-chrome || command -v chromium || command -v chromium-browser)
tmp=$(mktemp --suffix=.html)
pandoc BUILD.md -s --metadata pagetitle="Sally link adapter: build" --embed-resources -c print.css -o "$tmp"
"$chrome" --headless=new --disable-gpu --no-sandbox --no-pdf-header-footer --print-to-pdf="$PWD/BUILD.pdf" "file://$tmp" 2>/dev/null
rm -f "$tmp"
echo "built BUILD.pdf"
