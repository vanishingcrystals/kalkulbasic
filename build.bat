@echo off
rem Build kbc on Windows with MinGW-w64 gcc (or clang) on the PATH.
rem   build.bat            uses gcc
rem   build.bat clang      uses clang
setlocal
set CC=%1
if "%CC%"=="" set CC=gcc
if not exist build mkdir build
if not exist bin mkdir bin
%CC% -O1 -o build\embed.exe tools\embed.c || goto :fail
build\embed.exe build\kbrt_embed.c src\kbrt\kbrt.h src\kbrt\kbrt.c || goto :fail
%CC% -std=c99 -O2 -Wall -o bin\kbc.exe src\kbc\main.c src\kbc\util.c src\kbc\lex.c src\kbc\cmds.c src\kbc\parse.c src\kbc\gen_decl.c src\kbc\gen_expr.c src\kbc\gen_stmt.c build\kbrt_embed.c || goto :fail
echo built bin\kbc.exe
exit /b 0
:fail
echo build failed
exit /b 1
