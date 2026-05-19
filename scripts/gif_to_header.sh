#!/usr/bin/env bash
# Convert a .gif file to a C header for Larry Bank AnimatedGIF (flash playback).
# Usage: ./scripts/gif_to_header.sh assets/sample.gif ex-arduino-sketch/qtpy_s3_gc9a01a_gif/my_gif.h my_gif

set -euo pipefail
if [[ $# -lt 3 ]]; then
  echo "Usage: $0 input.gif output.h symbol_name" >&2
  exit 1
fi
IN="$1"
OUT="$2"
SYM="$3"
xxd -i "$IN" | sed "s/unsigned char [a-zA-Z0-9_]*\[\]/unsigned char ${SYM}[]/" | sed "s/unsigned int [a-zA-Z0-9_]*_len/unsigned int ${SYM}_len/" > "$OUT"
echo "Wrote $OUT (${SYM}, ${SYM}_len)"
