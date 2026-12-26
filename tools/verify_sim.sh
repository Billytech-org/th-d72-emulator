#!/bin/sh
# Prove that sim/ is GNU gdb 14.2's sim/m32c plus our fixes (sim/d72-fixes.patch) and nothing else.
# Downloads the upstream archive once (pinned by sha256) into ${TMPDIR:-/tmp}.
set -e
R=$(cd "$(dirname "$0")/.." && pwd); T=${TMPDIR:-/tmp}/d72-verify-sim; mkdir -p "$T"; cd "$T"
SHA=2d4dd8061d8ded12b6c63f55e45344881e8226105f4d2a9b234040efa5ce7772
[ -f gdb-14.2.tar.xz ] || curl -sSfLO https://ftp.gnu.org/gnu/gdb/gdb-14.2.tar.xz
echo "$SHA  gdb-14.2.tar.xz" | sha256sum -c -
rm -rf u && mkdir u && tar xf gdb-14.2.tar.xz -C u gdb-14.2/sim/m32c gdb-14.2/include/ansidecl.h gdb-14.2/include/libiberty.h gdb-14.2/COPYING3
U=u/gdb-14.2; mkdir -p w; cp $U/sim/m32c/* $U/include/ansidecl.h $U/include/libiberty.h $U/COPYING3 w/
(cd w && patch -s -p3 < "$R/sim/d72-fixes.patch")
for f in "$R"/sim/*; do n=$(basename "$f"); [ "$n" = d72-fixes.patch ] && continue; cmp "$f" "w/$n" || { echo "DIFFERS: sim/$n"; exit 1; }; done
echo "sim/ = gdb-14.2 sim/m32c + sim/d72-fixes.patch: OK"
