#!/bin/sh
# Collects the emscripten build's page into a directory for a static site
# (GitHub Pages): index.html (the editor, full page) and its files.
#
#   tools/web-site.sh BUILD_DIR SITE_DIR
set -eu
build=$1
site=$2
mkdir -p "$site"
cp "$build/medit.html" "$site/index.html"
cp "$build/medit.js" "$build/medit.wasm" "$build/medit.data" "$site/"
# No Jekyll processing of the files.
touch "$site/.nojekyll"
echo "site in $site:"
ls -la "$site"
