/*
 * cmds.c - the builtin command table.
 *
 * Commands may be several words long: "WRITE MEMBLOCK BYTE" is one command.
 * The lexer merges the longest run of words that names a command into a
 * single T_CMD token by looking it up here.
 *
 * Parameter letters:  i INTEGER  r REAL  n INTEGER or REAL  s STRING
 *                     b BOOLEAN  p any scalar  S STRING variable
 *                     ? the parameters after it are optional
 * Return letters:     v none  i r s b  N same numeric type as the arguments
 * F_LEAVE marks commands that can leave; F_IMPURE those a PLAN may not use.
 */
#include "kb.h"
#include <ctype.h>

const Cmd kb_cmds[] = {
    /* strings (pure) */
    { "LEN",        C_FUNC, "s",   'i', 0, "kb_fn_len",      "(String)" },
    { "ULEN",       C_FUNC, "s",   'i', 0, "kb_fn_ulen",     "(String)" },
    { "LEFT",       C_FUNC, "si",  's', 0, "kb_fn_left",     "(String, Count)" },
    { "RIGHT",      C_FUNC, "si",  's', 0, "kb_fn_right",    "(String, Count)" },
    { "MID",        C_FUNC, "si?i",'s', 0, "kb_fn_mid",      "(String, Start[, Count])" },
    { "UCASE",      C_FUNC, "s",   's', 0, "kb_fn_ucase",    "(String)" },
    { "LCASE",      C_FUNC, "s",   's', 0, "kb_fn_lcase",    "(String)" },
    { "LTRIM",      C_FUNC, "s",   's', 0, "kb_fn_ltrim",    "(String)" },
    { "RTRIM",      C_FUNC, "s",   's', 0, "kb_fn_rtrim",    "(String)" },
    { "TRIM",       C_FUNC, "s",   's', 0, "kb_fn_trim",     "(String)" },
    { "INSTR",      C_FUNC, "ss",  'i', 0, "kb_fn_instr2",   "([Start,] String, Find)" },
    { "INSTR",      C_FUNC, "iss", 'i', 0, "kb_fn_instr",    "([Start,] String, Find)" },
    { "CHR",        C_FUNC, "i",   's', 0, "kb_fn_chr",      "(Code)" },
    { "ASC",        C_FUNC, "s?i", 'i', 0, "kb_fn_asc",      "(String[, Position])" },
    { "HEX",        C_FUNC, "i?i", 's', 0, "kb_fn_hex",      "(Value[, Digits])" },
    { "BIN",        C_FUNC, "i?i", 's', 0, "kb_fn_bin",      "(Value[, Digits])" },
    { "ZUSE",       C_FUNC, "i?i", 's', 0, "kb_fn_zuse",     "(Value[, Digits])" },
    { "SPACE",      C_FUNC, "i",   's', 0, "kb_fn_space",    "(Count)" },
    { "STR",        C_FUNC, "p",   's', 0, "kb_str",         "(Value)" },
    { "VAL",        C_FUNC, "s",   'r', 0, "kb_fn_val",      "(String)" },
    { "VALINT",     C_FUNC, "s",   'i', 0, "kb_fn_valint",   "(String)" },
    { "PARSEINTL",  C_FUNC, "s",   'i', F_LEAVE, "kb_fn_parseintl",  "(String)" },
    { "PARSEREALL", C_FUNC, "s",   'r', F_LEAVE, "kb_fn_parsereall", "(String)" },
    { "ERRTEXT",    C_FUNC, "i",   's', 0, "kb_fn_errtext",  "(Code)" },
    { "PLATFORM",   C_FUNC, "",    's', 0, "kb_fn_platform", "()" },
    /* numbers (pure) */
    { "ABS",        C_FUNC, "n",   'N', 0, "kb_fn_abs",      "(Value)" },
    { "SGN",        C_FUNC, "n",   'i', 0, "kb_fn_sgn",      "(Value)" },
    { "MIN",        C_FUNC, "nn",  'N', 0, "kb_fn_min",      "(A, B)" },
    { "MAX",        C_FUNC, "nn",  'N', 0, "kb_fn_max",      "(A, B)" },
    { "SQR",        C_FUNC, "r",   'r', 0, "kb_fn_sqr",      "(Value)" },
    { "SQRT",       C_FUNC, "r",   'r', 0, "kb_fn_sqr",      "(Value)" },
    { "SIN",        C_FUNC, "r",   'r', 0, "sin",            "(Radians)" },
    { "COS",        C_FUNC, "r",   'r', 0, "cos",            "(Radians)" },
    { "TAN",        C_FUNC, "r",   'r', 0, "tan",            "(Radians)" },
    { "ATN",        C_FUNC, "r",   'r', 0, "atan",           "(Value)" },
    { "ATAN2",      C_FUNC, "rr",  'r', 0, "atan2",          "(Y, X)" },
    { "EXP",        C_FUNC, "r",   'r', 0, "exp",            "(Value)" },
    { "LOG",        C_FUNC, "r",   'r', 0, "kb_fn_log",      "(Value)" },
    { "INT",        C_FUNC, "r",   'i', 0, "kb_floor",       "(Value)" },
    { "FIX",        C_FUNC, "r",   'i', 0, "kb_fix",         "(Value)" },
    { "CINT",       C_FUNC, "r",   'i', 0, "kb_cint",        "(Value)" },
    { "CREAL",      C_FUNC, "r",   'r', 0, "(kb_real)",      "(Value)" },
    { "POPCOUNT",   C_FUNC, "i",   'i', 0, "kb_fn_popcount", "(Value)" },
    { "RGB",        C_FUNC, "iii", 'i', 0, "kb_fn_rgb",      "(Red, Green, Blue)" },
    /* impure functions */
    { "RND",        C_FUNC, "",    'r', F_IMPURE, "kb_rnd_r",  "([Range])" },
    { "RND",        C_FUNC, "i",   'i', F_IMPURE, "kb_rnd_i",  "([Range])" },
    { "TIMER",      C_FUNC, "",    'i', F_IMPURE, "kb_timer",  "()" },
    { "INKEY",      C_FUNC, "",    's', F_IMPURE, "kb_inkey",  "()" },
    { "DATE",       C_FUNC, "",    's', F_IMPURE, "kb_fn_date", "()" },
    { "TIME",       C_FUNC, "",    's', F_IMPURE, "kb_fn_time", "()" },
    { "COMMAND",    C_FUNC, "i",   's', F_IMPURE, "kb_fn_command", "(Index)" },
    { "ARGC",       C_FUNC, "",    'i', F_IMPURE, "kb_fn_argc", "()" },
    { "SCREEN WIDTH",  C_FUNC, "", 'i', F_IMPURE, "kb_screen_width",  "()" },
    { "SCREEN HEIGHT", C_FUNC, "", 'i', F_IMPURE, "kb_screen_height", "()" },
    { "FILE EXIST",    C_FUNC, "s", 'b', F_IMPURE, "kb_file_exist", "(Filename)" },
    { "FILE END",      C_FUNC, "i", 'b', F_IMPURE, "kb_file_end",   "(File Number)" },
    { "FILE OPEN",     C_FUNC, "i", 'b', F_IMPURE, "kb_file_open",  "(File Number)" },
    { "MEMBLOCK EXIST", C_FUNC, "i",  'b', F_IMPURE, "kb_memblock_exist", "(Memblock Number)" },
    { "MEMBLOCK SIZE",  C_FUNC, "i",  'i', F_IMPURE, "kb_memblock_size",  "(Memblock Number)" },
    { "MEMBLOCK BYTE",  C_FUNC, "ii", 'i', F_IMPURE, "kb_memblock_byte",  "(Memblock Number, Position)" },
    { "MEMBLOCK DWORD", C_FUNC, "ii", 'i', F_IMPURE, "kb_memblock_dword", "(Memblock Number, Position)" },
    { "MEMBLOCK BITS",  C_FUNC, "iii",'i', F_IMPURE, "kb_memblock_bits",  "(Memblock Number, Bit Position, Width)" },
    /* console statements */
    { "CLS",        C_STMT, "",    'v', F_IMPURE, "kb_cls",        "*no parameters*" },
    { "INK",        C_STMT, "ii",  'v', F_IMPURE, "kb_ink",        "Foreground Color, Background Color" },
    { "SET CURSOR", C_STMT, "ii",  'v', F_IMPURE, "kb_set_cursor", "X, Y" },
    { "TEXT",       C_STMT, "iis", 'v', F_IMPURE, "kb_text",       "X, Y, String" },
    { "SYNC",       C_STMT, "",    'v', F_IMPURE, "kb_sync",       "*no parameters*" },
    { "SYNC ON",    C_STMT, "",    'v', F_IMPURE, "kb_sync_on",    "*no parameters*" },
    { "SYNC OFF",   C_STMT, "",    'v', F_IMPURE, "kb_sync_off",   "*no parameters*" },
    { "SYNC RATE",  C_STMT, "i",   'v', F_IMPURE, "kb_sync_rate",  "Rate" },
    { "WAIT",       C_STMT, "i",   'v', F_IMPURE, "kb_wait",       "Milliseconds" },
    { "SLEEP",      C_STMT, "i",   'v', F_IMPURE, "kb_wait",       "Milliseconds" },
    { "WAIT KEY",   C_STMT, "",    'v', F_IMPURE, "kb_wait_key",   "*no parameters*" },
    { "RANDOMIZE",  C_STMT, "i",   'v', F_IMPURE, "kb_randomize",  "Seed Value" },
    { "HIDE CURSOR", C_STMT, "",   'v', F_IMPURE, "kb_hide_cursor", "*no parameters*" },
    { "SHOW CURSOR", C_STMT, "",   'v', F_IMPURE, "kb_show_cursor", "*no parameters*" },
    /* files */
    { "OPEN TO READ",   C_STMT, "is", 'v', F_IMPURE | F_LEAVE, "kb_open_read",   "File Number, Filename" },
    { "OPEN TO WRITE",  C_STMT, "is", 'v', F_IMPURE | F_LEAVE, "kb_open_write",  "File Number, Filename" },
    { "OPEN TO APPEND", C_STMT, "is", 'v', F_IMPURE | F_LEAVE, "kb_open_append", "File Number, Filename" },
    { "READ STRING",    C_STMT, "iS", 'v', F_IMPURE | F_LEAVE, "kb_read_string", "File Number, Variable String" },
    { "WRITE STRING",   C_STMT, "is", 'v', F_IMPURE | F_LEAVE, "kb_write_string","File Number, String" },
    { "CLOSE FILE",     C_STMT, "i",  'v', F_IMPURE, "kb_close_file",  "File Number" },
    { "DELETE FILE",    C_STMT, "s",  'v', F_IMPURE | F_LEAVE, "kb_delete_file", "Filename" },
    /* memblocks */
    { "MAKE MEMBLOCK",        C_STMT, "ii",    'v', F_IMPURE | F_LEAVE, "kb_make_memblock", "Memblock Number, Size in Bytes" },
    { "DELETE MEMBLOCK",      C_STMT, "i",     'v', F_IMPURE, "kb_delete_memblock",      "Memblock Number" },
    { "WRITE MEMBLOCK BYTE",  C_STMT, "iii",   'v', F_IMPURE, "kb_write_memblock_byte",  "Memblock Number, Position, Byte" },
    { "WRITE MEMBLOCK DWORD", C_STMT, "iii",   'v', F_IMPURE, "kb_write_memblock_dword", "Memblock Number, Position, DWord" },
    { "WRITE MEMBLOCK BITS",  C_STMT, "iiii",  'v', F_IMPURE, "kb_write_memblock_bits",  "Memblock Number, Bit Position, Width, Value" },
    { "COPY MEMBLOCK",        C_STMT, "iiiii", 'v', F_IMPURE, "kb_copy_memblock",        "From, To, PosFrom, PosTo, Bytes" },
    /* kalkuelBASIC runtime control */
    { "SCHEDULER START", C_STMT, "",   'v', F_IMPURE, "kb_sched_start",  "*no parameters*" },
    { "SCHEDULER STOP",  C_STMT, "",   'v', F_IMPURE, "kb_sched_stop",   "*no parameters*" },
    { "HEAP MARK",       C_STMT, "",   'v', F_IMPURE, "kb_heap_mark",    "*no parameters*" },
    { "HEAP MARKEND",    C_STMT, "?i", 'v', F_IMPURE, "kb_heap_markend", "[Expected Leaks]" },
};
const int kb_ncmds = (int)(sizeof kb_cmds / sizeof kb_cmds[0]);

static int nwords(const char *s)
{
    int n = 1;
    for (; *s; s++) if (*s == ' ') n++;
    return n;
}

int cmd_lookup_words(char **words, int n)
{
    int i, j;
    for (i = 0; i < kb_ncmds; i++) {
        const char *p = kb_cmds[i].name;
        if (nwords(p) != n) continue;
        for (j = 0; j < n; j++) {
            size_t len = strlen(words[j]);
            size_t k;
            for (k = 0; k < len; k++)
                if (toupper((unsigned char)words[j][k]) != p[k]) break;
            if (k < len || (p[len] != ' ' && p[len] != 0)) break;
            p += len;
            if (*p == ' ') p++;
        }
        if (j == n && *p == 0) return i;
    }
    return -1;
}

int cmd_find_func(const char *name, int nargs)
{
    int i, best = -1;
    char *u = upper(name);
    size_t L = strlen(u);
    if (L > 1 && u[L - 1] == '$') u[L - 1] = 0;
    for (i = 0; i < kb_ncmds; i++) {
        const Cmd *c = &kb_cmds[i];
        const char *q;
        int req = 0, opt = 0, after = 0;
        if (c->kind != C_FUNC || strcmp(c->name, u) != 0) continue;
        for (q = c->params; *q; q++) {
            if (*q == '?') { after = 1; continue; }
            if (after) opt++; else req++;
        }
        if (nargs >= req && nargs <= req + opt) { best = i; break; }
        if (best < 0) best = -2 - i;      /* right name, wrong arity */
    }
    free(u);
    return best;
}

/* true when the word starts some multi-word command (used for merging) */
int cmd_is_word(const char *name)
{
    int i;
    for (i = 0; i < kb_ncmds; i++) {
        const char *p = kb_cmds[i].name;
        size_t L = strlen(name), k;
        for (k = 0; k < L; k++) if (toupper((unsigned char)name[k]) != p[k]) break;
        if (k == L && (p[L] == ' ' || p[L] == 0)) return 1;
    }
    return 0;
}

static const char *const kwtext[K__COUNT] = {
    "", "AND", "ANDALSO", "AS", "ASSERT", "BASE", "BIT", "BITS", "BOOLEAN", "BYREF", "BYVAL",
    "CASE", "CONST", "CONTINUE", "DECLARE", "DELETE", "DESTRUCTOR", "DIM", "DO", "DOUBLE",
    "ELSE", "ELSEIF", "END", "ENDIF", "ENUM", "EXIT", "EXTENDS", "FALSE", "FIN", "FOR",
    "FUNCTION", "IF", "IMPLEMENTS", "IN", "INPUT", "INTEGER", "IS", "LEAVE", "LEAVEIFERROR",
    "LET", "_LIT", "LOOP", "MOD", "NEWL", "NEWLC", "NEXT", "NOT", "NOTHING", "OR", "ORELSE",
    "PANIC", "PLAN", "POP", "POPANDDESTROY", "PRESERVE", "PRINT", "PUSHL", "REAL", "REDIM",
    "REPEAT", "RETURN", "SELECT", "SHARED", "SHL", "SHR", "STEP", "STRING", "SUB", "TBUF",
    "THEN", "THIS", "TO", "TRAP", "TRAPD", "TRUE", "TYPE", "UNTIL", "WEND", "WHILE", "XOR",
    "ENDWHILE", "ENDFUNCTION", "ENDSUB", "ENDTYPE"
};

const char *kw_name(int k) { return k > 0 && k < K__COUNT ? kwtext[k] : "?"; }

/*
 * Writes the keyword file editors use for highlighting and code tips, one
 * entry a line: NAME=helpfile=parameters.  Language keywords have
 * "*keyword*" for parameters.
 */
void dump_keywords(FILE *f)
{
    int i;
    fprintf(f, "; kalkulBASIC %s keywords: NAME=helpfile=parameters\n", KBC_VERSION);
    for (i = 0; i < kb_ncmds; i++) {
        const Cmd *c = &kb_cmds[i];
        if (i > 0 && strcmp(kb_cmds[i - 1].name, c->name) == 0) continue;
        fprintf(f, "%s%s=kb\\%s.htm=%s\n", c->name,
                (c->kind == C_FUNC && c->ret == 's') ? "$" : "", c->name, c->help);
    }
    for (i = 1; i < K__COUNT; i++) fprintf(f, "%s=kb\\keywords.htm=*keyword*\n", kwtext[i]);
    fprintf(f, "W=kb\\keywords.htm=*keyword*\nW0=kb\\keywords.htm=*keyword*\nW1=kb\\keywords.htm=*keyword*\n"
               "W2=kb\\keywords.htm=*keyword*\nW3=kb\\keywords.htm=*keyword*\nW4=kb\\keywords.htm=*keyword*\n"
               "W5=kb\\keywords.htm=*keyword*\nZUSE=kb\\keywords.htm=*keyword*\n");
    fprintf(f, "ALL=kb\\keywords.htm=(x IN Array : Condition)\nANY=kb\\keywords.htm=(x IN Array : Condition)\n"
               "COUNT=kb\\keywords.htm=(x IN Array : Condition)\nTHE=kb\\keywords.htm=(x IN Array : Condition)\n"
               "HAT=kb\\keywords.htm=(x IN Array : Condition)\nHATHAT=kb\\keywords.htm=(x IN Array : Condition)\n"
               "MU=kb\\keywords.htm=(x IN Array : Condition)\nUM=kb\\keywords.htm=(x IN Array : Condition)\n"
               "N=kb\\keywords.htm=(Array)\nUBOUND=kb\\keywords.htm=(Array[, Dimension])\n"
               "LBOUND=kb\\keywords.htm=(Array[, Dimension])\nIIF=kb\\keywords.htm=(Condition, A, B)\n");
}
