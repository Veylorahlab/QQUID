#!/usr/bin/env bash
# Publish a set of release packages on the website.
#
#   sudo bash website/deploy/publish-release.sh 1.1.0 ~/quidpay-release
#
# The folder must hold the release packages and their SHA256SUMS file. Every
# file is checked against SHA256SUMS before anything is copied. The files go
# to /opt/quidpay/website/public/downloads/<version>/, where the website
# serves them, and the home page then shows the download table by itself.
# Nothing outside /opt/quidpay is touched.
set -euo pipefail

VERSION="${1:?usage: publish-release.sh <version> <folder with the packages and SHA256SUMS>}"
SRC="${2:?usage: publish-release.sh <version> <folder with the packages and SHA256SUMS>}"
SITE="${QUIDPAY_WEBSITE_DIR:-/opt/quidpay/website}"
DEST="$SITE/public/downloads/$VERSION"

case "$VERSION" in
    *[!0-9.]*|'') echo "The version must look like 1.1.0." >&2; exit 1 ;;
esac
[ -f "$SRC/SHA256SUMS" ] || { echo "No SHA256SUMS file in $SRC." >&2; exit 1; }
[ -d "$SITE/public" ] || { echo "No website found in $SITE." >&2; exit 1; }

echo "Checking the packages against SHA256SUMS ..."
( cd "$SRC" && sha256sum --check --strict SHA256SUMS )

count=0
while read -r _ name; do
    name="${name#\*}"
    case "$name" in
        quidpay-"$VERSION"-*) count=$((count + 1)) ;;
        *) echo "SHA256SUMS lists '$name', which is not a quidpay-$VERSION package." >&2; exit 1 ;;
    esac
done < "$SRC/SHA256SUMS"
[ "$count" -gt 0 ] || { echo "SHA256SUMS lists no packages." >&2; exit 1; }

install -d -m 755 "$DEST"
while read -r _ name; do
    name="${name#\*}"
    install -m 644 "$SRC/$name" "$DEST/$name"
done < "$SRC/SHA256SUMS"
# The checksum list goes last: the page shows the table once it is there.
install -m 644 "$SRC/SHA256SUMS" "$DEST/SHA256SUMS"

echo "Published $count packages for version $VERSION:"
ls -l "$DEST"
