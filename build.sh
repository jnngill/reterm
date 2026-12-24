#!/bin/bash
# Builds RETERM.EXE and the DOS test programs into build/. -0 restricts code
# generation to the 8086; -ml is the large memory model; -fpc uses software
# floating point, since an 8086 usually has no FPU. Each source file gets
# its own code segment, because one 16-bit segment cannot hold the whole program.
# -zt20 moves arrays and texts out of the 64 KB default data segment; it must be
# the same for every file, or they disagree about where a variable is.
# -of+ and "option dynamic" make overlays: the parts below "begin" are read from
# RETERM.EXE when they are needed, so the program fits beside DOS on an 8086.
# "area" is the room for the parts, the largest being the host mode with 26 KB.
# Interrupt handlers and swap.asm (which must come first) stay in memory.
set -e
ROOT=$(cd "$(dirname "$0")" && pwd)
export WATCOM='C:\terminate\tools\watcom'
export INCLUDE='C:\terminate\tools\watcom\h'
export PATH="/c/terminate/tools/watcom/binnt64:/c/terminate/tools/watcom/binnt:$PATH"
FLAGS="-q -bt=dos -ml -0 -fpc -ox -w3 -zu -zt20 -of+ -i=../src"

mkdir -p "$ROOT/build"
cd "$ROOT/build"

compile() {     # compile SRC: produces an object named after it
    local base
    base=$(basename "$1" .c)
    wcc $FLAGS -nt="${base^^}_TEXT" -fo="$base.obj" "$1"
}

link() {        # link NAME OBJ...
    local name=$1
    shift
    local files
    files=$(printf 'file %s.obj ' "$@")
    wlink option quiet option stack=8k system dos $files name "$name.EXE"
}

for f in ../src/*.c ../tests/*.c; do
    compile "$f"
done
wasm -q -ml -0 -fo=swap.obj ../src/swap.asm

cat > reterm.lnk <<'EOF'
option quiet
option stack=8k
option dynamic
option map=reterm.map
system dos
name RETERM.EXE
option area=40000
file swap.obj, main.obj, share.obj, term.obj, uart.obj, extra.obj
begin
section file xfer.obj
section file dialer.obj
section file config.obj
section file editors.obj
section file misc.obj, tools.obj
section file sysinfo.obj
section file phone.obj, panels.obj
section file phonex.obj, proto.obj
section file world.obj
section file fax.obj
section file fm.obj
section file host.obj, hostdb.obj, hostui.obj
section file mail.obj, mailui.obj
section file sccomp.obj
section file scvm.obj
end
EOF
wlink @reterm.lnk
python ../fixreloc.py RETERM.EXE     # lets it start from a MiSTer shared folder
link TERMTEST termtest term
link UARTTEST uarttest uart
link XFERTEST xfertest xfer uart
link SCCHECK sccheck sccomp
link SNAP snap
link LOADCMP loadcmp
ls -l RETERM.EXE
