#!/bin/sh
# Printable build guide: BUILD.md -> BUILD.pdf, or ./build-pdf.sh SOLDER (A4, style in print.css). Needs pandoc and
# google-chrome or chromium.
set -e
cd "$(dirname "$0")"
n=${1:-BUILD}
chrome=$(command -v google-chrome || command -v chromium || command -v chromium-browser)
tmp=$(mktemp --suffix=.html)
pandoc "$n.md" -s --metadata pagetitle="Sally link adapter: $n" --embed-resources -c print.css -o "$tmp"
"$chrome" --headless=new --disable-gpu --no-sandbox --no-pdf-header-footer --print-to-pdf="$PWD/$n.pdf" "file://$tmp" 2>/dev/null
rm -f "$tmp"
echo "built $n.pdf"
