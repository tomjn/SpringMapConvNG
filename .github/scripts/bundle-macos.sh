#!/usr/bin/env bash
# Make installed macOS binaries run on another Mac. Copies DevIL and its non-system
# transitive deps next to them, with install names under @executable_path/libs, then
# fails if a file still links Homebrew or needs a newer macOS than the one given.
#
# Usage: bundle-macos.sh [folder-with-binaries] [oldest-macos]
#   e.g. bundle-macos.sh dist/bin 15.0
set -euo pipefail

BIN="$1"
OLDEST="$2"

dylibbundler -od -b \
	-x "$BIN/mapcompile" \
	-x "$BIN/mapdecompile" \
	-d "$BIN/libs" \
	-p @executable_path/libs/

status=0
for f in "$BIN/mapcompile" "$BIN/mapdecompile" "$BIN"/libs/*.dylib; do
	if otool -L "$f" | grep -E '/opt/homebrew|/usr/local'; then
		echo "ERROR: $f still links a non-system prefix" >&2
		status=1
	fi
	# Files for old systems have LC_VERSION_MIN_MACOSX with "version" in place of "minos"
	needs="$(otool -l "$f" | awk '/LC_BUILD_VERSION|LC_VERSION_MIN_MACOSX/ { found = 1 } found && ($1 == "minos" || $1 == "version") && !v { v = $2 } END { print v }')"
	echo "$f needs macOS ${needs:-unknown}"
	if [ -z "$needs" ] || [ "$(printf '%s\n' "$needs" "$OLDEST" | sort -V | tail -n 1)" != "$OLDEST" ]; then
		echo "ERROR: $f needs a newer macOS than $OLDEST" >&2
		status=1
	fi
done
exit $status
