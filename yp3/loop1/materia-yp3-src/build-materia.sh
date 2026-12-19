#!/usr/bin/env sh
# Run from the patched Rockbox checkout, with GNU Arm Embedded 10.3-2021.10
# at the front of PATH and the matching rockslop packaging/mkpkg.py in MKPKG.
set -eu
: "${MKPKG:?Set MKPKG to an absolute path to packaging/mkpkg.py}"
: "${BASE:?Set BASE to the verified stock YP3 firmware image}"
source_dir=$(pwd)
version=${VERSION:-materia-perf-preview5-261212}
build_dir=${BUILD_DIR:-"$source_dir/build-materia"}
mkdir -p "$build_dir"
build_dir=$(cd "$build_dir" && pwd)
python3 "$source_dir/apps/materia/device/generate_assets.py"
cd "$build_dir"
"$source_dir/tools/configure" --no-ccache --compiler-prefix=arm-none-eabi- \
    --target=yp3 --ram=1 --rbdir=/.rockbox --type=N
flags="-DYP3_RECOVERY_WATCHDOG -DMATERIA_DEVICE -DMATERIA_NATIVE_LCD"
if [ "${PERF:-0}" = 1 ]; then
    flags="$flags -DMATERIA_PERF"
fi
make EXTRA_DEFINES="$flags" "$build_dir/lang_enum.h"
make -j"${JOBS:-8}" EXTRA_DEFINES="$flags" "$build_dir/rockbox.elf" \
    "$build_dir/lib/rbcodec/codecs/xip/codecs.flash" codecs
python3 "$source_dir/apps/materia/device/stage_card.py" "$build_dir"
python3 "$MKPKG" yp3 --placer "$source_dir/tools/yp3/package.py" \
    --base "$BASE" \
    --elf "$build_dir/rockbox.elf" --codecs "$build_dir/lib/rbcodec/codecs/xip/codecs.flash" \
    --card "$build_dir/materia-card" --version "$version" --title "Materia-UI for YP3" \
    -o "$build_dir/rockbox-yp3-$version.tar.xz"
