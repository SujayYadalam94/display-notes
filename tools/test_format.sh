#!/bin/sh
# test_format.sh
#
# Checks that the drawing page and the panel firmware agree on the image format
# BEFORE you flash anything. It:
#   1. takes the real encoder out of web/index.html and runs it on a known
#      test picture,
#   2. compiles the firmware's real image_format.h on this computer and decodes
#      the result with it,
#   3. compares every pixel, every byte and the checksum.
#
# Needs: a C++ compiler (Xcode Command Line Tools on a Mac) and either Node.js
# or macOS's built-in JavaScript engine. Run it from anywhere:
#     sh tools/test_format.sh

set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

JSC=/System/Library/Frameworks/JavaScriptCore.framework/Versions/Current/Helpers/jsc
if command -v node >/dev/null 2>&1; then
  JS=node
elif [ -x "$JSC" ]; then
  JS=$JSC
else
  echo "Need Node.js (or macOS's built-in jsc) to run the page's JavaScript." >&2
  exit 2
fi

# --- 1. Run the page's encoder ------------------------------------------------
sed -n '/=== FORMAT-BEGIN/,/=== FORMAT-END/p' "$ROOT/web/index.html" > "$WORK/encoder.js"
cat >> "$WORK/encoder.js" <<'EOF'
var out = (typeof print === 'function') ? print : console.log;
formatSelfTest().forEach(function (r) { out('SELF ' + (r.pass ? 'ok   ' : 'FAIL ') + r.name); });
var bits = encode1bpp(testPatternRgba());
var hex = '';
for (var i = 0; i < bits.length; i++) hex += ('0' + bits[i].toString(16)).slice(-2);
out('HEX ' + hex);
out('CRC ' + crc32Hex(bits));
EOF
"$JS" "$WORK/encoder.js" > "$WORK/js.out"

echo "Web page encoder, built-in checks:"
grep '^SELF ' "$WORK/js.out" | sed 's/^SELF /  /'
if grep -q '^SELF FAIL' "$WORK/js.out"; then
  echo "FAILED: the page's own checks did not pass." >&2
  exit 1
fi

grep '^HEX ' "$WORK/js.out" | cut -c5- | xxd -r -p > "$WORK/message.bin"
JS_CRC=$(grep '^CRC ' "$WORK/js.out" | cut -c5-)

# --- 2. Decode with the firmware's code ----------------------------------------
c++ -std=c++11 -Wall -Wextra -o "$WORK/decode_check" "$ROOT/tools/decode_check.cpp"
echo "Firmware decoder (image_format.h):"
if ! "$WORK/decode_check" "$WORK/message.bin" > "$WORK/cpp.out"; then
  sed 's/^/  /' "$WORK/cpp.out"
  echo "FAILED: the firmware would not see the picture the page drew." >&2
  exit 1
fi
CPP_CRC=$(grep '^CRC ' "$WORK/cpp.out" | cut -c5-)
echo "  ok   all 384,000 pixels match, bytes identical"

# --- 3. Checksums must agree ---------------------------------------------------
if [ "$JS_CRC" != "$CPP_CRC" ]; then
  echo "FAILED: checksum differs (page $JS_CRC, firmware $CPP_CRC)." >&2
  exit 1
fi
echo "  ok   checksum agrees ($JS_CRC)"

# --- 4. Make sure the test can fail: damage one pixel and expect a complaint ---
# Byte 5050 is row 50, x = 400..407: plain white (0xFF) in the test picture.
cp "$WORK/message.bin" "$WORK/damaged.bin"
printf '\357' | dd of="$WORK/damaged.bin" bs=1 seek=5050 conv=notrunc 2>/dev/null
if "$WORK/decode_check" "$WORK/damaged.bin" > /dev/null; then
  echo "FAILED: a damaged image was accepted, so this test proves nothing." >&2
  exit 1
fi
echo "  ok   a one-pixel error is caught"

echo "PASSED: the page and the firmware agree on the image format."
