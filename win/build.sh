#!/bin/bash
# Builds win/build/RETERM.EXE for 64-bit Windows with Zig's C compiler, which brings
# its own Windows headers and libraries. ZIG=path names it if it is not in PATH.
#   build.sh check    as well stops at undefined behaviour, for the tests
set -e
cd "$(dirname "$0")"
ZIG=${ZIG:-$(command -v zig || ls "$LOCALAPPDATA"/Microsoft/WinGet/Packages/zig.zig_*/*/zig.exe 2>/dev/null | head -1)}
OUT=build
SAN=-fno-sanitize=all
if [ "$1" = check ]; then OUT=build/check; SAN="-fsanitize=undefined -fsanitize-trap=undefined -fno-sanitize=alignment"; fi
mkdir -p "$OUT/obj"
CC=("$ZIG" cc -target x86_64-windows-gnu -O2 $SAN)
WARN="-Wall -Wno-pointer-sign -Wno-unused -Wno-parentheses -Wno-char-subscripts -Wno-unknown-pragmas"
SSH="-Ilibssh2/include -DLIBSSH2_WINCNG -DLIBSSH2_ECDSA_WINCNG -DHAVE_WINDOWS_H -DHAVE_LIBCRYPT32"

# Watcom's char is unsigned, and the program counts on it
app=(-std=gnu11 -funsigned-char $WARN -Icompat -I../src -I. -include compat/dosish.h)
compile() { echo "$1"; "${CC[@]}" "${@:3}" -c "$2" -o "$OUT/obj/$1.o"; }
export -f compile
pids=()
sshnew=$(ls -t libssh2/src/* libssh2/include/* build.sh | head -1)
newest=$(ls -t ../src/*.h compat/*.h *.h build.sh | head -1)
run() {         # NAME SOURCE FLAGS...: only what changed since the last time
    local o="$OUT/obj/$1.o" h=$newest
    case $1 in ssh2_*) h=$sshnew ;; esac
    if [ -s "$o" ] && [ "$o" -nt "$2" ] && [ "$o" -nt "$h" ]; then return; fi
    rm -f "$o"
    compile "$@" > "$OUT/obj/$1.log" 2>&1 & pids+=($!)
    while [ "$(jobs -rp | wc -l)" -ge 8 ]; do wait -n || true; done
}
for f in ../src/*.c; do
    n=$(basename "$f" .c)
    case $n in
    uart|sysinfo) continue ;;           # line.c and sysinfo.c here take their place
    main) run $n "$f" "${app[@]}" -Dmain=reterm_main ;;
    *) run $n "$f" "${app[@]}" ;;
    esac
done
for f in sysinfo netdial; do run $f $f.c "${app[@]}"; done
for f in machine files line ssh; do run $f $f.c -std=gnu11 -Wall -Wextra $SSH; done
for f in libssh2/src/*.c; do
    n=$(basename "$f" .c)
    grep -q "^#include \"$n.c\"" libssh2/src/*.c && continue      # part of another file
    run ssh2_$n "$f" $SSH -Ilibssh2/src
done
bad=0
for p in "${pids[@]}"; do wait "$p" || bad=1; done
grep -hE "warning:|error:" "$OUT"/obj/*.log || true
[ $bad = 0 ] || { echo "It did not compile"; exit 1; }
MSYS2_ARG_CONV_EXCL="*" "$ZIG" rc -fo "$OUT/obj/reterm.res" -- reterm.rc
"${CC[@]}" -s -Wl,--subsystem,windows -o "$OUT/RETERM.EXE" "$OUT"/obj/*.o "$OUT/obj/reterm.res" \
    -lws2_32 -lbcrypt -lcrypt32 -lgdi32 -luser32 -lwinmm -ladvapi32
rm -f "$OUT/RETERM.pdb" "$OUT/RETERM.lib"
ls -l "$OUT/RETERM.EXE"
