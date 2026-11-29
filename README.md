# kalkülBASIC

kalkülBASIC is a compiled BASIC.  Programs are translated to C and built
with a C compiler, so they start at once and run at native speed.

Apart from the usual BASIC statements (`DIM ... AS`, `SUB`, `FUNCTION`,
`SELECT CASE`, `&H` literals) it has:

* commands of several words, such as `WRITE MEMBLOCK BYTE`, numbered files
  and memblocks, and a frame loop with `SYNC ON` / `SYNC` / `SYNC RATE`;
* plans, after Konrad Zuse's Plankalkül: calculations with input (V),
  intermediate (Z) and result (R) values, assignment to the right with
  `=>`, guarded statements, `W` loops, n-bit types, quantifiers and the
  two-dimensional notation;
* errors that "leave" instead of throwing, traps, a cleanup stack, objects
  built in two phases, four kinds of type (T, C, R and M), active objects
  and panics;
* naming rules that kbc checks, not just recommends.

```
PLAN Gcd(V0 AS INTEGER, V1 AS INTEGER) => R0 AS INTEGER
    V0 => Z0
    V1 => Z1
    W
        Z0 > Z1 -> Z0 - Z1 => Z0
        Z1 > Z0 -> Z1 - Z0 => Z1
    END W
    Z0 => R0
END PLAN

SUB ShowFileL(aPath AS STRING)
    DIM line$
    OPEN TO READ 1, aPath
    PUSHL FILE 1
    WHILE NOT FILE END(1)
        READ STRING 1, line$
        PRINT line$
    WEND
    POPANDDESTROY
END SUB

PRINT "gcd: "; Gcd(1071, 462)
TRAPD err
    ShowFileL("notes.txt")
END TRAP
IF err THEN PRINT "could not read notes.txt: "; ERRTEXT(err)
```

`ShowFileL` must end in L because `OPEN TO READ` can leave; kbc refuses
the program if it doesn't. `Gcd` is a plan, so it may not print, may not
change V0 or V1, and may not call itself.

## Building

You need a C99 compiler: gcc, clang, MinGW-w64 or TinyCC. The same compiler
is used later by kbc to build your programs.

```
make                 # builds bin/kbc
make test            # runs the test suite (needs a POSIX shell)
make install         # copies kbc to /usr/local/bin (PREFIX=... to change)
```

With CMake:

```
cmake -S . -B build-cmake
cmake --build build-cmake
ctest --test-dir build-cmake
```

On Windows without make, `build.bat` builds `bin\kbc.exe` with MinGW-w64
gcc. From Linux, `make windows` cross-builds `bin/kbc.exe`.

kbc carries its own copy of the runtime library, so the single `kbc`
executable is all that has to be installed.

## Using kbc

```
kbc -run examples/zuse/plans.kb      compile and run
kbc examples/zuse/plans.kb           make examples/zuse/plans (or plans.exe)
kbc -check prog.kb                   check without building
kbc -target win64 prog.kb            cross-build prog.exe with MinGW-w64
kbc -zeilen prog.kb                  show ZUSE blocks in linear form
kbc -help                            all options
```

Compiler messages have the form `prog.kb(12) error: ...`, which most
editors can jump to.

## Documentation

* `docs/MANUAL.md`: the language
* `docs/COMMANDS.md`: the builtin commands and functions
* `docs/RUNTIME.md`: error codes, panics, exit codes, memory
* `docs/grammar.ebnf`: the syntax in EBNF
* `docs/keywords.ini`: keywords and commands for editors (`kbc -keywords` writes it)
* `docs/CHANGES.txt`: release notes

## Examples

| Folder | Programs |
|---|---|
| `examples/basics` | `hello`, `shapes` (the four kinds of type), `sieve` |
| `examples/zuse` | `plans`, `zeilen` (two-dimensional notation), `bits`, `readings` (quantifiers), `springer` (knight moves from Zuse's chess notes) |
| `examples/objects` | `cleanup` (leaves and the cleanup stack), `metronome` (active objects), `notes` (files) |
| `examples/console` | `stars` (a SYNC ON starfield), `keys` (keyboard through an active object) |

## Platforms

kbc and the programs it builds are plain C99 with a small platform layer
for the terminal, timers and the keyboard (POSIX termios and select on
Unix-like systems, the Win32 console API on Windows).

Any C99 compiler will do as the backend: gcc, clang, MinGW-w64 and TinyCC
are known to work. `make test` runs the test suite with whichever one `CC`
names.

## Author

kalkülBASIC is written by vsv ♡.
Copyright (c) 2026 vanishingcrystals. Released under the MIT licence; see
LICENSE.
