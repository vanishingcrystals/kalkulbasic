cmake_minimum_required(VERSION 3.10)
project(kalkulBASIC C)

# kbc embeds the runtime sources, so the first step builds a small tool
# that turns kbrt.c and kbrt.h into byte arrays.

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_executable(kb_embed tools/embed.c)

set(RT_EMBED ${CMAKE_CURRENT_BINARY_DIR}/kbrt_embed.c)
add_custom_command(
    OUTPUT ${RT_EMBED}
    COMMAND kb_embed ${RT_EMBED} ${CMAKE_CURRENT_SOURCE_DIR}/src/kbrt/kbrt.h ${CMAKE_CURRENT_SOURCE_DIR}/src/kbrt/kbrt.c
    DEPENDS kb_embed src/kbrt/kbrt.h src/kbrt/kbrt.c
    COMMENT "Embedding the kalkulBASIC runtime")

add_executable(kbc
    src/kbc/main.c src/kbc/util.c src/kbc/lex.c src/kbc/cmds.c src/kbc/parse.c
    src/kbc/gen_decl.c src/kbc/gen_expr.c src/kbc/gen_stmt.c
    ${RT_EMBED})

if(NOT MSVC)
    target_compile_options(kbc PRIVATE -Wall -Wextra)
    target_link_libraries(kbc m)
endif()

install(TARGETS kbc DESTINATION bin)

enable_testing()
find_program(SH sh)
if(SH)
    add_test(NAME kalkulbasic COMMAND ${SH} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run.sh
             WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(kalkulbasic PROPERTIES ENVIRONMENT "KBC=$<TARGET_FILE:kbc>")
endif()
