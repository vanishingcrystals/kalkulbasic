# kalkulBASIC - build kbc, the compiler
#
#   make                 build bin/kbc for this machine
#   make test            build, then run the test suite
#   make windows         cross-build bin/kbc.exe with MinGW-w64
#   make install         copy kbc to $(PREFIX)/bin
#
# Works with gcc and clang on Linux, macOS and the BSDs, and with
# MinGW-w64 (mingw32-make) on Windows.

CC      ?= cc
CFLAGS  ?= -O2
CFLAGS  += -std=c99 -Wall -Wextra
PREFIX  ?= /usr/local
MINGW   ?= x86_64-w64-mingw32-gcc

ifeq ($(OS),Windows_NT)
EXE := .exe
else
EXE :=
endif

KBC_SRC = src/kbc/main.c src/kbc/util.c src/kbc/lex.c src/kbc/cmds.c src/kbc/parse.c \
          src/kbc/gen_decl.c src/kbc/gen_expr.c src/kbc/gen_stmt.c
KBC_HDR = src/kbc/kb.h src/kbc/gen.h
RT      = src/kbrt/kbrt.c src/kbrt/kbrt.h

all: bin/kbc$(EXE)

build/embed$(EXE): tools/embed.c
	@mkdir -p build
	$(CC) -O1 -o $@ tools/embed.c

# the runtime is compiled here only to catch mistakes early; kbc compiles
# its embedded copy together with each program
build/kbrt.o: $(RT)
	@mkdir -p build
	$(CC) $(CFLAGS) -c -o $@ src/kbrt/kbrt.c

build/kbrt_embed.c: build/embed$(EXE) build/kbrt.o $(RT)
	./build/embed$(EXE) $@ src/kbrt/kbrt.h src/kbrt/kbrt.c

bin/kbc$(EXE): $(KBC_SRC) $(KBC_HDR) build/kbrt_embed.c
	@mkdir -p bin
	$(CC) $(CFLAGS) -o $@ $(KBC_SRC) build/kbrt_embed.c -lm

windows: build/kbrt_embed.c
	@mkdir -p bin
	$(MINGW) $(CFLAGS) -o bin/kbc.exe $(KBC_SRC) build/kbrt_embed.c -lm

test: bin/kbc$(EXE)
	sh tests/run.sh

install: bin/kbc$(EXE)
	mkdir -p $(PREFIX)/bin
	cp bin/kbc$(EXE) $(PREFIX)/bin/

clean:
	rm -rf build bin/kbc bin/kbc.exe tests/out

.PHONY: all windows test install clean
