#!/bin/sh
# Builds console.c around the OPL source in $1, into $2. Needs mipsel-linux-gnu-gcc.
# What is changed in OPL's files on the way: the two waits after a start, so that a test takes
# seconds; the clock register, which only a kernel may read; the module's entry point's name.
set -e
here=$(cd "$(dirname "$0")" && pwd); opl=$1; out=$2; mkdir -p "$out/inc"
for h in tamtypes loadcore thbase intrman sifman smapregs sifdma osd_config irx; do echo '#include "ee.h"' > "$out/inc/$h.h"; done
for h in smap ee_core; do echo '#include "ee.h"' > "$out/inc/$h.h"; done
mkdir -p "$out/inc/include"; echo '#include "ee.h"' > "$out/inc/include/opl.h"; echo > "$out/inc/include/ioman.h"
cp "$opl/include/rawatch.h" "$out/inc/include/"
sed -e 's/#define RA_START_DELAY 600/#define RA_START_DELAY 60/' -e 's/asm volatile("mfc0 %0, $9"/t = host_ticks(); asm volatile(""/' \
    -e 's/: "=r"(t));/: "+r"(t));/' -e 's#"../../modules/network/common/#"#' "$opl/ee_core/src/ra.c" > "$out/ra.c"
sed -e 's/(30 \* 1000 \* 1000)$/(1000 * 1000)/' -e 's/^int _start(/int _start_raudp(/' -e 's/^extern struct irx_export_table _exp_raudp;/extern int _exp_raudp;/' \
    "$opl/modules/network/raudp/raudp.c" > "$out/raudp.c"
cp "$opl/src/rawatch.c" "$out/rawatch.c"
mipsel-linux-gnu-gcc -O2 -g -static -std=gnu11 -DRA_MINISTACK -I"$here/stub" -I"$out/inc" -I"$opl" -I"$opl/include" -I"$opl/ee_core/include" \
    -I"$opl/modules/network/common" -Wl,-Ttext-segment=0x10000000 \
    -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast \
    "$here/console.c" "$out/ra.c" "$out/raudp.c" "$out/rawatch.c" -o "$out/console"
