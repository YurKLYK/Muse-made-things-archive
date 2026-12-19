#!/bin/sh
set -eu
project=$1
reference=$2
out=$3
mkdir -p "$out"
out=$(cd "$out" && pwd)
core="fb font player album_art sprite dsp app"
test="$project/tests/test_native_pixels.c"
for src in $core; do
    gcc -std=gnu11 -O2 -U_WIN32 -I"$reference/include" -c "$reference/src/$src.c" -o "$out/reference-$src.o"
    extra=""
    if [ "$src" = font ]; then extra=-DMATERIA_DEVICE; fi
    gcc -std=gnu11 -O2 -U_WIN32 -DMATERIA_NATIVE_LCD $extra -I"$project/include"       -c "$project/src/$src.c" -o "$out/native-$src.o"
done
gcc -std=gnu11 -O2 -Dyp3_sprite_free=materia_embedded_sprite_free -I"$project/include"   -c "$project/device/sprite_asset.c" -o "$out/native-asset.o"
gcc -std=gnu11 -O2 -I"$reference/include" "$test" "$out"/reference-*.o -o "$out/reference.exe"
gcc -std=gnu11 -O2 -DMATERIA_NATIVE_LCD -I"$project/include" "$test" "$out"/native-*.o -o "$out/native.exe"
(cd "$reference" && "$out/reference.exe") > "$out/reference.txt"
(cd "$project" && "$out/native.exe") > "$out/native.txt"
cmp "$out/reference.txt" "$out/native.txt"
printf 'Identical logical RGB565 output for %s screen and font-style combinations.\n' "$(wc -l < "$out/native.txt")"
