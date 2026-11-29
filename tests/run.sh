#!/bin/sh
# kalkulBASIC test suite.
#
#   sh tests/run.sh            run everything
#   sh tests/run.sh -update    rewrite the expected .out files (check them by hand first)
#
# tests/run/*.kb       compiled and run; stdout, stderr and the exit code must
#                      match NAME.out.  NAME.in is fed to stdin, NAME.args
#                      holds program arguments.
# tests/fail/*.kb      must be rejected by kbc -check, and the diagnostics must
#                      contain every line of NAME.err.
# tests/examples/      expected output of the deterministic examples.
#
# KBC=path/to/kbc and KB_CC=compiler override the defaults.  KBFLAGS adds
# options for kbc (for example -g); KBMODS=1 builds every program with
# -modules, in a module directory of its own.

cd "$(dirname "$0")/.." || exit 1
ROOT=$(pwd)
KBC=${KBC:-bin/kbc}
UPDATE=0
[ "$1" = "-update" ] && UPDATE=1
OUT=tests/out
mkdir -p "$OUT"
pass=0
fail=0

check_output() {    # name, actual file, expected file
    if [ $UPDATE = 1 ]; then
        cp "$2" "$3"
        pass=$((pass + 1))
    elif cmp -s "$2" "$3"; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL $1"
        diff "$3" "$2" | head -20
    fi
}

run_program() {     # source, expected
    src=$1
    base=${src%.kb}
    name=$(basename "$base")
    exe="$OUT/$name"
    mods=""
    [ "${KBMODS:-0}" = 1 ] && mods="-modules $OUT/mod_$name"
    if ! "$KBC" $KBFLAGS $mods -x "$exe" "$src" 2>"$OUT/$name.cc"; then
        fail=$((fail + 1))
        echo "FAIL $src (did not compile)"
        cat "$OUT/$name.cc"
        return
    fi
    args=""
    [ -f "$base.args" ] && args=$(cat "$base.args")
    input=/dev/null
    [ -f "$base.in" ] && input="$ROOT/$base.in"
    # run from the source directory so relative file names work
    ( cd "$(dirname "$src")" && "$ROOT/$exe" $args <"$input" >"$ROOT/$OUT/$name.actual" 2>&1
      echo "exit $?" >>"$ROOT/$OUT/$name.actual" )
    check_output "$src" "$OUT/$name.actual" "$2"
}

for src in tests/run/*.kb; do
    run_program "$src" "${src%.kb}.out"
done

# the examples whose output does not depend on timing or the terminal
for ex in basics/shapes zuse/plans zuse/zeilen zuse/bits zuse/readings zuse/springer \
          objects/cleanup objects/notes; do
    run_program "examples/$ex.kb" "tests/examples/$(basename $ex).out"
done

# every example must at least compile
for src in examples/*/*.kb; do
    if "$KBC" -check "$src" 2>"$OUT/check.err"; then pass=$((pass + 1)); else
        fail=$((fail + 1)); echo "FAIL $src (kbc -check)"; cat "$OUT/check.err"; fi
done

for src in tests/fail/*.kb; do
    name=$(basename "${src%.kb}")
    if "$KBC" -check "$src" >"$OUT/$name.diag" 2>&1; then
        fail=$((fail + 1))
        echo "FAIL $src (was accepted)"
        continue
    fi
    ok=1
    while IFS= read -r want; do
        [ -z "$want" ] && continue
        grep -F -q -- "$want" "$OUT/$name.diag" || { ok=0; echo "FAIL $src: missing \"$want\""; sed 's/^/    /' "$OUT/$name.diag"; }
    done <"${src%.kb}.err"
    if [ $ok = 1 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); fi
done

echo "passed $pass, failed $fail"
[ $fail = 0 ]
