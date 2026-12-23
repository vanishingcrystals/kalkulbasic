#!/bin/sh
# Builds js/kbc.wasm.  Needs zig, and kbc built once with make.
#   sh source/kbc-wasm.sh ../kalkulbasic
set -e
KB=${1:-../kalkulbasic}
T=$(mktemp -d)
mkdir -p "$T/sys"
# the checks never start another program, so these only have to exist
cat > "$T/shim.c" <<'EOF'
int system(const char *c) { (void)c; return -1; }
char *mkdtemp(char *t) { (void)t; return 0; }
EOF
cat > "$T/shim.h" <<'EOF'
#include <stdlib.h>
int system(const char *c);
char *mkdtemp(char *t);
EOF
cat > "$T/sys/wait.h" <<'EOF'
#define WIFEXITED(s) (((s) & 0x7f) == 0)
#define WEXITSTATUS(s) (((s) >> 8) & 0xff)
EOF
zig cc -target wasm32-wasi -Oz -std=c99 -D_GNU_SOURCE \
  -D_WASI_EMULATED_SIGNAL -D_WASI_EMULATED_PROCESS_CLOCKS \
  -I"$T" -include shim.h -I"$KB/src/kbc" -o js/kbc.wasm \
  "$KB"/src/kbc/*.c "$KB/build/kbrt_embed.c" "$T/shim.c" \
  -lm -lwasi-emulated-signal -lwasi-emulated-process-clocks \
  -Wl,--strip-all -Wl,-z,stack-size=1048576
rm -r "$T"
ls -l js/kbc.wasm
