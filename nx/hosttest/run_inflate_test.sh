#!/usr/bin/env bash
# Tests nx_inflate_raw (the host-side raw-deflate decoder used for CgBI PNGs) against streams that
# Python's zlib generates: stored, fixed-Huffman and dynamic-Huffman blocks.
set -e
cd "$(dirname "$0")"
OUT=${TMPDIR:-/tmp}/inflate_test.$$
mkdir -p "$OUT"
trap 'rm -rf "$OUT"' EXIT

python - "$OUT" <<'PY'
import sys, zlib, os
out = sys.argv[1]
texts = {
    "small": b"hola mundo " * 4,
    "text": (b"Iron Man 2 deflate self-test. " * 40),
    "random": bytes((i * 37 + 11) & 0xFF for i in range(5000)),
    "zeros": b"\x00" * 20000,
}
for name, data in texts.items():
    open(os.path.join(out, name + ".plain"), "wb").write(data)
    for level, tag in ((0, "stored"), (1, "fixed"), (9, "dynamic")):
        c = zlib.compressobj(level, zlib.DEFLATED, -15)   # raw deflate, like cgbi.c
        blob = c.compress(data) + c.flush()
        open(os.path.join(out, f"{name}.{tag}.raw"), "wb").write(blob)
PY

gcc -O2 -o "$OUT/inflate_test" inflate_test.c ../src/host/nx_inflate.c
rc=0
"$OUT/inflate_test" || rc=1
for f in "$OUT"/*.raw; do
    plain=${f%.*.*}.plain
    "$OUT/inflate_test" "$f" "$plain" || rc=1
done
if [ $rc -eq 0 ]; then echo "RESULTADO: OK (inflate == zlib)"; else echo "RESULTADO: DIFERENCIAS"; fi
exit $rc
