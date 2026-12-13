#!/bin/bash
set -e
# Gen2 (aarch64) build of an open-mpc/vst.json port without Docker.
# usage: WORK=<dir with src/ (the port repo checked out, vst/vst.json inside), mpc/ (open-mpc wrapper+tools at the
#        pinned commit with wrapper-two-way-switch.patch applied), venv/ (pip install ziglang)>  bash build_aarch64.sh
# The params header must exist: python3 -I mpc/tools/gen_vst.py src/vst/vst.json --params-h
S=${WORK:?set WORK}; cd $S
Z() { $S/venv/bin/python3 -m ziglang "$@"; }
eval "$(python3 -I mpc/tools/gen_vst.py src/vst/vst.json --shell)"
T="-target aarch64-linux-gnu.2.36 -O2 -fPIC -fvisibility=hidden -w"
rm -rf obj; mkdir obj; cd src; OBJS=()
for f in $SOURCES; do o="../obj/${f//\//_}.o"; case "$f" in *.cpp|*.cc) C="c++ -std=gnu++11";; *) C="cc -std=gnu11";; esac
  Z $C $T $CFLAGS $CFLAGS_A64 -Ivst/build -I../mpc/wrapper -c "$f" -o "$o"; OBJS+=("$o"); done
Z cc -std=gnu11 $T -Ivst/build -I../mpc/wrapper -c ../mpc/wrapper/vst2_wrap.c -o ../obj/wrap.o
Z c++ -target aarch64-linux-gnu.2.36 -O2 -shared -s -fPIC "${OBJS[@]}" ../obj/wrap.o $LIBS -lpthread -Wl,--no-undefined -o ../$SO
file ../$SO
