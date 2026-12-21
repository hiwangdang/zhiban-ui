#!/bin/sh
# 桌面预览：把界面渲染成 PPM/PNG，无需机器人。
#   ./tools/build_preview.sh          # 编译并生成全部截图到 /tmp/pv
# 依赖：macOS 的 clang、/System/Library/Fonts/Supplemental/Arial Unicode.ttf
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-/tmp/pv}
OBJ=${OBJ:-/tmp/pvobj}
CC=${CC:-cc}
FONT=${FONT:-/System/Library/Fonts/Supplemental/Arial Unicode.ttf}

mkdir -p "$OUT" "$OBJ"
SRCS=$(ls "$ROOT"/src/*.c | grep -v 'src/touch_input.c')
for f in $SRCS; do
    $CC -DZB_PREVIEW -Dmain=zb_real_main -O1 -std=gnu11 \
        -I "$ROOT/tools/preview_include" -I "$ROOT/src" -I "$ROOT/third_party" \
        -c "$f" -o "$OBJ/$(basename "$f" .c).o"
done
$CC -DZB_PREVIEW -O1 -std=gnu11 -I "$ROOT/tools/preview_include" -I "$ROOT/src" -I "$ROOT/third_party" \
    -c "$ROOT/tools/preview_main.c" -o "$OBJ/preview_main.o"
$CC -o "$OBJ/preview" "$OBJ"/*.o -lm -lpthread

"$OBJ/preview" all "$OUT" "$FONT"
python3 - "$OUT" <<'PY'
import sys, glob, os
from PIL import Image
for p in glob.glob(os.path.join(sys.argv[1], "*.ppm")):
    Image.open(p).save(p[:-4] + ".png")
print("png written to", sys.argv[1])
PY
