#!/bin/bash
set -e
# usage: WORK=<dir with src/ (this repo), mpc/ (open-mpc wrapper+tools), venv/ (pip install ziglang)>
S=${WORK:?set WORK}; cd $S
Z() { $S/venv/bin/python3 -m ziglang "$@"; }
eval "$(python3 -I mpc/tools/gen_vst.py src/vst/vst.json --shell)"
T="-target aarch64-linux-gnu.2.36 -O2 -fPIC -fvisibility=hidden -w"
rm -rf obj; mkdir obj; cd src; OBJS=()
for f in $SOURCES; do o="../obj/${f//\//_}.o"; case "$f" in *.cpp|*.cc) C="c++ -std=gnu++11";; *) C="cc -std=gnu11";; esac
  Z $C $T $CFLAGS $CFLAGS_A64 -Ivst/build -I../mpc/wrapper -c "$f" -o "$o"; OBJS+=("$o"); done
Z cc -std=gnu11 $T -Ivst/build -I../mpc/wrapper -c ../mpc/wrapper/vst2_wrap.c -o ../obj/wrap.o
Z c++ -target aarch64-linux-gnu.2.36 -O2 -shared -s -fPIC "${OBJS[@]}" ../obj/wrap.o $LIBS -lpthread -Wl,--no-undefined -o ../mutable_vibe_mpc.so
file ../mutable_vibe_mpc.so
