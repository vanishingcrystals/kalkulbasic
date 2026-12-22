# kalkülBASIC Language Manual

Copyright (c) 2026 vanishingcrystals

kalkülBASIC is a compiled BASIC. Next to the usual statements it has
multi-word commands, plans, bit types and loop forms taken from Konrad Zuse's
Plankalkül, and errors that leave and unwind through a cleanup stack. `kbc`
translates a program to C and builds a native executable with the C compiler
you already have.

This manual describes the language as kbc 0.1 accepts it. Where a sentence
says "kbc rejects", the compiler reports an error and builds nothing. Where it
says "panics", the program stops at run time with a message.

Contents

1. Programs and source files
2. Lexical structure
3. Types
4. Variables, constants and enumerations
5. Expressions
6. Statements
7. Routines: SUB, FUNCTION and PLAN
8. User types: T, C, R and M
9. Leaves, traps, the cleanup stack and panics
10. Active objects and the scheduler
11. Zuse's notation: ZUSE blocks and annotations
12. The command set
13. The preprocessor
14. Using kbc
15. The rules kbc enforces

---

## 1. Programs and source files

A program is one `.kb` file plus whatever it includes. Statements outside any
routine form the main program and run from top to bottom. Routines (`SUB`,
`FUNCTION`, `PLAN`), types (`TYPE`, `ENUM`) and top-level constants may appear
anywhere in the file; kbc reads all declarations before it compiles any code,
so nothing needs to be declared before it is used and there is no need for
`DECLARE` (it is accepted and ignored at the top level).

```
PRINT Twice(21)

FUNCTION Twice(aX AS INTEGER) AS INTEGER
    RETURN aX * 2
END FUNCTION
```

Source files are UTF-8. A byte order mark is skipped. Lines may end in LF or
CR LF.

## 2. Lexical structure

### 2.1 Lines, statements and comments

A statement ends at the end of the line. A colon puts several statements on
one line. An underscore at the end of a line (after a space) continues the
statement on the next line.

```
a = 1 : b = 2
total = a + _
        b
```

Comments:

| Form | Meaning |
|---|---|
| `' text` | to the end of the line |
| `REM text` | to the end of the line |
| `/' ... '/` | a block comment, may span lines, does not nest |

### 2.2 Names and case

Keywords are not case sensitive: `PRINT`, `Print` and `print` are the same.
Names you choose are case sensitive: `count` and `Count` are two variables.
The naming rules depend on case: `iCount` is a field, `KCount` a constant,
`TCount` a type.

A name starts with a letter or underscore and continues with letters, digits
and underscores. Letters outside ASCII are allowed (`größe`). A name may end
in one of the type suffixes `$` (STRING), `#` (REAL) or `%` (INTEGER); the
suffix is part of the name.

A name whose first letter is lower case and whose second is upper case is
never a keyword. `iN`, `aS`, `iTo` and `aIf` are ordinary names, so the
prefixes `i` (member) and `a` (argument) can be put in front of any word.

Inside a `TYPE`, a method may be given a name that is otherwise a keyword
(`PushL`, `Pop`, `Delete`). Such a method is called through a dot
(`stack.PushL(1)` or `THIS.PushL(1)`).

`W` and `W0` to `W5` open loops only when they start a statement and are
followed by `(` or the end of the statement. Elsewhere they are ordinary
names. `S1.n` (for example `S1.8`) is always read as Zuse's n-bit type.

### 2.3 Literals

| Literal | Example | Notes |
|---|---|---|
| integer | `42`, `-7` | 64-bit |
| hexadecimal | `&HFF` | |
| octal | `&O17` | |
| binary | `&B1010` | |
| Zuse binary | `&ZL0L0` | `L` for one and `0` for zero, as Zuse wrote them (= 10) |
| real | `1.5`, `.25`, `3.`, `6.02e23` | 64-bit IEEE |
| string | `"say ""hi"""` | a doubled quote is a quote; no escapes |
| escaped string | `!"tab\there\n"` | `\n \r \t \a \b \f \v \e \0 \\ \" \' \xHH` |
| plain string | `$"C:\temp"` | never any escapes |
| boolean | `TRUE`, `FALSE` | |
| no object | `NOTHING` | |

`\e` (ESC, 27) is a kalkülBASIC addition for terminal control codes.

### 2.4 Unicode spellings

The mathematical symbols Zuse used can be typed directly. Each has an ASCII
spelling, which is what the rest of this manual uses.

| Symbol | Same as | Symbol | Same as |
|---|---|---|---|
| `⇒` | `=>` | `¬` | `NOT` |
| `→` | `->` | `∧` | `AND` |
| `×` `·` | `*` (and `x` in sizes) | `∨` | `OR` |
| `≠` | `<>` | `∈` | `IN` |
| `≤` | `<=` | `∀` | `ALL` |
| `≥` | `>=` | `∃` | `ANY` |
| `µ` `μ` | `MU` | | |

## 3. Types

| Type | Values | Notes |
|---|---|---|
| `INTEGER` | 64-bit signed | arithmetic is checked: overflow panics |
| `REAL` | 64-bit floating point | `DOUBLE` is accepted as a synonym |
| `BOOLEAN` | `TRUE`, `FALSE` | |
| `STRING` | text of any length | UTF-8; `LEN`, `MID` and `INSTR` count bytes, `ULEN` counts characters |
| `TBUF(n)` | text of at most n bytes | storing more panics |
| `BIT` | 0 or 1 | also written `S0` |
| `BITS(n)` | n-bit unsigned word, 1 ≤ n ≤ 64 | also written `S1.n`; arithmetic wraps |
| arrays | see 4.2 | values, copied on assignment |
| `T` types | records | values, copied on assignment |
| `C` types | heap objects | references; created with `NEWL` |
| `R` types | resource handles | references; created by `DIM` |
| `M` types | interfaces | references to any object that implements them |
| `ENUM` types | named `INTEGER` constants | |

### 3.1 Conversions

A value converts silently when no information is lost or when wrapping is the
point of the target type:

| From | To | How |
|---|---|---|
| INTEGER, BITS | REAL | exactly (up to 2^53) |
| BITS | INTEGER | zero-extended |
| INTEGER, BITS(m) | BITS(n) | the low n bits are kept |
| BOOLEAN | BIT | TRUE is 1 |
| BIT | BOOLEAN | 1 is TRUE |
| TBUF(n) | STRING | always |
| STRING | TBUF(n) | checked at run time; too long panics |
| C object | its base class or an interface it implements | |
| NOTHING | any object type | |

Everything else needs a function. In particular a REAL never becomes an
INTEGER by itself: kbc rejects `DIM n AS INTEGER = 2.5` and asks for one of
`INT` (round down), `FIX` (round toward zero) or `CINT` (round to nearest,
halves away from zero). Numbers become text with `STR` or with `&`, and text
becomes a number with `VAL`, `VALINT` or `PARSEINTL`.

## 4. Variables, constants and enumerations

### 4.1 DIM

```
DIM count AS INTEGER
DIM name AS STRING = "Zuse"
DIM a AS INTEGER, b AS REAL = 1.5
DIM AS INTEGER x, y, z            ' one type for all names
DIM title$, ratio#, total%        ' type from the suffix
DIM SHARED gScore AS INTEGER      ' top level only: visible in SUBs and FUNCTIONs
```

A variable without an initial value starts at 0, `FALSE`, the empty string,
`NOTHING` or a record of such values. `DIM` is a statement: it runs where it
stands and resets the variable each time it runs, so a `DIM` inside a loop
gives a fresh variable on every pass.

Names declared in a routine belong to the whole routine (there is no block
scope), and a name can be declared only once per routine. Variables of the
main program are not visible inside routines unless declared `DIM SHARED`.
Plans cannot see shared variables at all.

A `FOR` loop variable that has not been declared is declared as an INTEGER (or
by its suffix) automatically.

### 4.2 Arrays

Arrays are numbered from 0. There are two ways to give the size:

```
DIM squares(9) AS INTEGER         ' upper bound 9, so 10 elements
DIM grid(7, 7) AS BIT             ' 8 by 8
DIM row AS 10 × INTEGER           ' Zuse: 10 elements (also 10 x INTEGER or 10 * INTEGER)
DIM board AS 8 × 8 × BITS(4)      ' an 8 by 8 board of 4-bit values
DIM list() AS STRING              ' no elements yet; size it with REDIM
```

Bounds in brackets may be any expression; sizes in the `m × T` form must be
constants. Up to four dimensions are allowed. Arrays of narrow `BITS(n)` are
packed: `BIT` and `BITS(1)` to `BITS(8)` take one byte per element.

```
REDIM list(99)                    ' new size, contents reset
REDIM PRESERVE list(199)          ' keep the old contents (one dimension only)
```

`a(i)` reads or writes an element. An index outside the array panics. `N(a)`
is the number of elements in the first dimension (Zuse's N), `UBOUND(a [, d])`
the highest index of dimension d (default 1), and `LBOUND(a [, d])` is always
0.

Arrays are values. `b = a` copies all of `a` into `b`, and changing `b`
afterwards leaves `a` alone. Arrays passed to a `SUB` or `FUNCTION` are passed
by reference; arrays passed to a `PLAN` are read-only.

### 4.3 Z values

In any routine or in the main program, a name of the form `Z` followed by
digits (`Z0`, `Z12`) needs no `DIM`. Its first assignment declares it, with
the type of the value assigned, as Zuse's intermediate values did:

```
V0 * 2 => Z0                      ' Z0 is now an INTEGER
Z1[:8.0] = 0                      ' an annotation can fix the type: Z1 is BITS(8)
```

Reading a Z value before anything has been assigned to it is an error.

### 4.4 Constants

```
CONST KMaxItems = 100
CONST KRatio AS REAL = 2
_LIT KAppName = "kalkülBASIC"
```

Constant names start with `K` followed by a capital letter. Numbers and
booleans are declared with `CONST`; strings with `_LIT`. Values must be
computable when compiling: literals, other constants, and arithmetic,
comparison and logic on them. Top-level constants are visible everywhere,
including plans; constants declared inside a routine are local to it.

kbc predefines the system error codes (`KErrNone` = 0 down to `KErrCommsBreak`
= -48, see RUNTIME.md), `KRequestPending`, the active object priorities
`KPriorityIdle` (-100), `KPriorityLow` (-20), `KPriorityStandard` (0),
`KPriorityUserInput` (10), `KPriorityHigh` (20), and `KMaxInteger`,
`KMinInteger` and `KPi`.

### 4.5 Enumerations

```
ENUM TColour
    ERed                          ' 0
    EGreen                        ' 1
    EBlue = 10
    EViolet                       ' 11
END ENUM

DIM c AS TColour = EGreen
```

An enumeration is a T type, so its name starts with `T`; its members start
with `E`. The members are INTEGER constants and the type behaves as INTEGER.

## 5. Expressions

### 5.1 Precedence

From loosest to tightest:

| Level | Operators |
|---|---|
| 1 | `ORELSE` |
| 2 | `ANDALSO` |
| 3 | `OR` `XOR` |
| 4 | `AND` |
| 5 | `NOT` (prefix) |
| 6 | `=` `<>` `<` `>` `<=` `>=` `IN` |
| 7 | `SHL` `SHR` |
| 8 | `&` |
| 9 | `+` `-` |
| 10 | `MOD` |
| 11 | `\` |
| 12 | `*` `/` |
| 13 | unary `-` `+` |
| 14 | `^` (right to left) |
| 15 | calls, indexing, `.field`, `.n`, `{bits}`, `[:annotation]` |

So `NOT a = b` means `NOT (a = b)`, and `-2 ^ 2` is -4.

Operands, arguments and indices are worked out from left to right, and each
variable is read where it stands: if `Bump()` adds 1 to `g` and returns it,
`g + Bump()` with `g` at 1 is 1 + 2.

### 5.2 Arithmetic

* `+ - *` on INTEGERs give an INTEGER; overflow panics (`KB-ARITH 1`).
* If either side is REAL the result is REAL.
* If either side is `BITS(n)` and the other is an INTEGER or narrower BITS,
  the result is `BITS(n)` and wraps around modulo 2^n.
* `/` always gives a REAL. `7 / 2` is 3.5. Dividing a REAL by zero gives
  `inf` or `nan`, as IEEE arithmetic does.
* `\` is integer division, rounding toward zero; `MOD` is the remainder with
  the sign of the left side. Both panic on a zero divisor (`KB-ARITH 2`)
  and refuse REAL operands.
* `^` raises to a power and always gives a REAL.
* `SHL` and `SHR` shift; shifting by more than 63 places gives 0 (or -1 for
  `SHR` of a negative INTEGER, which shifts arithmetically).

### 5.3 Text

`&` joins two values into a string, converting numbers and booleans to text
first: `"n = " & 42`. `+` joins two strings only. Strings compare byte by byte
with the six comparison operators.

### 5.4 Logic and bits

`AND`, `OR`, `XOR` and `NOT` are logical on BOOLEANs and bitwise on INTEGERs
and BITS. Both sides are always evaluated. `ANDALSO` and `ORELSE` evaluate the
right side only when needed and work on conditions.

A condition (`IF`, `WHILE`, `->`, `UNTIL` and so on) may be a BOOLEAN, or a
number, which counts as true when it is not zero.

Bit selection works on INTEGER and BITS values:

```
x{3}                  ' bit 3, a BIT
x{7..4}               ' bits 7 down to 4, a BITS(4); the bounds must be constants
5 => x{7..4}          ' assignment changes only those bits
```

Bit 0 is the least significant. A bit number outside the value panics
(`KB-BITS 1`).

### 5.5 Quantifiers

Zuse's list operators range over a one-dimensional array. The name before `IN`
is bound to each element in turn, read-only, inside the condition.

| Form | Zuse | Result |
|---|---|---|
| `ALL(x IN a : cond)` | ∀ | TRUE if cond holds for every element (TRUE for an empty array) |
| `ANY(x IN a : cond)` | ∃ | TRUE if cond holds for at least one |
| `COUNT(x IN a : cond)` | | how many elements satisfy cond |
| `THE(x IN a : cond)` | ´ | the single matching element; panics if none (`KB-PLAN 2`) or several (`KB-PLAN 3`) match |
| `HAT(x IN a : cond)` | ˆ | a new array of the matching elements, duplicates removed |
| `HATHAT(x IN a : cond)` | ˆˆ | a new array of the matching elements, in order, duplicates kept |
| `MU(x IN a : cond)` | µ | see below |
| `UM(x IN a : cond)` | λ | MU, walking from the end |

`x IN a` on its own is membership: TRUE if some element equals x.

`MU` belongs inside a `W` loop. Each time it is evaluated it moves on to the
next element that satisfies the condition and yields it. When no element is
left it ends the innermost `W` loop, as Zuse's µ delivered `Fin`. The position
starts again each time the W loop is entered. `MU` and `UM` need an array
variable of scalars or strings.

```
W
    MU(r IN readings : r > 10) => Z0
    PRINT Z0
END W
```

`UM` is MU read backwards. Zuse used λ for this operator; the ASCII spelling
avoids the word LAMBDA, which suggests something else to most programmers.

### 5.6 Other expression forms

* `IIF(cond, a, b)` is `a` when cond holds, otherwise `b`. Only the chosen
  side is evaluated.
* `NEWL CName(args)` and `NEWLC CName(args)` create objects (section 8.4).
* `THIS` is the current object inside a method. `BASE.Method(args)` calls the
  parent class's version of a method.
* `rec.field`, `obj.iField`, `obj.Method(args)` select fields and call methods.
* `.n` with a number selects a component by position, as Zuse's K row did:
  `p.0` is the first field of a record, `a.3` is `a(3)`, and `MinMax(x, y).1`
  is the second result of a plan.
* `expr[:spec]` asserts a type (section 11.2).

## 6. Statements

### 6.1 Assignment

```
x = 5                    ' BASIC: target on the left
LET x = 5                ' the same
x + 1 => x               ' Zuse: target on the right of the yields sign
x += 1                   ' also -= *= /= \= &=
MinMax(a, b) => (lo, hi) ' a plan's several results spread over several targets
```

Strings, arrays and records are assigned by value. Objects (C, R and M types)
are assigned by reference.

In every form the value is worked out first, then the place it goes to. In
`a(i) = Load()` the routine may even resize `a`. The place of `+=` and the
others is worked out once: `a(Pick()) += 1` calls `Pick` one time.

### 6.2 Guarded statements

`cond -> statement` runs the statement only when the condition holds. It is
Zuse's conditional and the shortest form of IF:

```
x < 0 -> x = -x
count = 10 -> FIN
```

Inside a plain `W` loop a guard that fires also keeps the loop going (section
6.6).

### 6.3 IF

```
IF x > 0 THEN PRINT "positive"
IF x > 0 THEN PRINT "positive" ELSE PRINT "not positive"
IF x > 0 THEN y = 1 : z = 2 ELSE y = 0

IF x > 0 THEN
    ...
ELSEIF x < 0 THEN
    ...
ELSE
    ...
END IF                   ' ENDIF is accepted too
```

### 6.4 SELECT CASE

```
SELECT CASE score
CASE 100
    PRINT "perfect"
CASE 90 TO 99, 85
    PRINT "very good"
CASE IS < 50
    PRINT "try again"
CASE ELSE
    PRINT "fine"
END SELECT
```

The selector may be a number, a string or a boolean. It is evaluated once. The
first matching case runs; there is no fall-through.

### 6.5 Loops from BASIC

```
FOR i = 1 TO 10 STEP 2     ' STEP may be negative; the default is 1
    ...
NEXT [i]

WHILE cond
    ...
WEND                       ' or END WHILE, or ENDWHILE

DO [WHILE cond | UNTIL cond]
    ...
LOOP [WHILE cond | UNTIL cond]

REPEAT
    ...
UNTIL cond
```

`FOR` evaluates its start, limit and step once. A `FOR` variable may be
INTEGER or REAL. `DO ... LOOP` with no condition repeats until something
leaves it.

### 6.6 W loops (Wiederholungen)

Zuse's repetition statements. Each is closed by `END W`.

| Loop | Repeats | Counter |
|---|---|---|
| `W` | until a pass in which no guarded statement fired | none |
| `W0(n)` | n times | none |
| `W1(n)` | n times | i = 0, 1, ..., n-1 |
| `W2(n)` | n times | i = n-1, ..., 1, 0 |
| `W3(a, b)` | while i ≤ b | i = a, a+1, ... |
| `W4(a, b)` | while i ≥ b | i = a, a-1, ... |
| `W5(a, b)` | until i reaches b | i steps from a toward b, b itself excluded |

The counter is called `i` unless the loop names it: `W1(10) => k`. It is
read-only. Inside nested counted loops the inner counter hides the outer one,
so name them if both are needed.

The plain `W` is the one to know. Its body is a set of guarded statements; the
loop goes round as long as at least one guard fires, so a guarded `W` reads
like a set of rewrite rules applied until none applies:

```
W
    Z0 > Z1 -> Z0 - Z1 => Z0
    Z1 > Z0 -> Z1 - Z0 => Z1
END W                       ' Euclid: stops when Z0 = Z1
```

A guard inside a FOR, WHILE or DO loop nested in the W still counts for the W.
A guard inside a nested W loop belongs to that loop instead (and a counted W
loop ignores its guards). A plain `W` with no guard at all runs until `FIN`,
`EXIT W`, a `MU` running out, `RETURN` or a leave. kbc rejects a plain W that
has no guard and no way out.

The sources do not agree on whether Zuse's W1(n) stopped at n or at n-1.
kalkülBASIC counts n passes, 0 to n-1, as the reconstructions by Hovestar and
Zaneham do.

### 6.7 FIN, EXIT and CONTINUE

* `FIN` leaves the innermost loop of any kind, like Zuse's Fin.
  `FIN 2` leaves two loops, `FIN 3` three. (The superscript form of Fin is
  not documented in the sources consulted; the count is this language's.)
* `EXIT FOR`, `EXIT DO`, `EXIT WHILE`, `EXIT REPEAT`, `EXIT W` leave the
  innermost loop of that kind. `EXIT SUB`, `EXIT FUNCTION` and `EXIT PLAN`
  return from the routine.
* `CONTINUE` starts the next pass of the innermost loop; `CONTINUE FOR` (and
  so on) of the innermost loop of that kind.

### 6.8 PRINT

```
PRINT "x = "; x          ' ; puts items side by side
PRINT 1, 2, 3            ' , moves to the next 14-column zone
PRINT "no newline";      ' a trailing ; or , keeps the line open
? "short form"
```

Numbers are printed without a leading space in front of non-negative numbers.
REALs use the shortest form that reads back to the same value, with at most 15
significant digits (`0.1 + 0.2` prints `0.3`). Booleans print as `true` and
`false`. BITS values print in decimal; use `BIN`, `HEX` or `ZUSE` for other
forms.

### 6.9 INPUT

```
INPUT "Your name"; name$     ' prints "Your name? "
INPUT "Age: ", age           ' prints "Age: " (a comma means no question mark)
INPUT n                      ' prints "? "
INPUT a, b                   ' reads one line for each
```

Each variable takes one line of input. A number that does not parse reads as
0. At the end of input the variable receives an empty string or 0.

### 6.10 END

`END` stops the program at once, with exit code 0, or with `END code`. The
end-of-program object check (section 9.6) is skipped.

## 7. Routines: SUB, FUNCTION and PLAN

### 7.1 SUB and FUNCTION

```
SUB Greet(aName AS STRING, aTimes AS INTEGER)
    FOR k = 1 TO aTimes
        PRINT "hello, "; aName
    NEXT
END SUB

FUNCTION Area(aW AS REAL, aH AS REAL) AS REAL
    RETURN aW * aH
END FUNCTION
```

`RETURN value` returns from a FUNCTION. Assigning to the function's own name
sets the result without returning; falling off the end returns the result set
so far. A FUNCTION may be called as a statement, which discards its result. A
routine without arguments may be called without brackets, and a SUB may be
called without brackets around its arguments: `Greet "Ada", 2`.

Parameters are passed by value unless marked `BYREF`. A by-value parameter is
a local copy the routine may change. Arrays are always passed by reference and
declared with empty brackets (`a()`, `grid(,)` for two dimensions):

```
SUB Swap(BYREF aA AS INTEGER, BYREF aB AS INTEGER)
    DIM t AS INTEGER = aA
    aA = aB : aB = t
END SUB

SUB Fill(aList() AS INTEGER, aValue AS INTEGER)
    FOR k = 0 TO UBOUND(aList)
        aList(k) = aValue
    NEXT
END SUB
```

SUBs and FUNCTIONs may call themselves.

### 7.2 PLAN

A plan is a calculation in Plankalkül's sense. Its header, Zuse's Randauszug,
lists the input values and the results:

```
PLAN MinMax(V0 a AS INTEGER, V1 b AS INTEGER) => (R0 lo AS INTEGER, R1 hi AS INTEGER)
    a => lo
    b => hi
    a > b -> b => lo
    a > b -> a => hi
END PLAN
```

* The inputs are named `V0`, `V1`, ... in order, and the results `R0`,
  `R1`, ... An alias may follow each slot name (`V0 a`); both names work.
* Inputs are read-only. kbc rejects any assignment to them.
* Every result must be assigned before the plan ends; if one is not, the
  plan panics (`KB-PLAN 1`).
* A plan has no side effects. It cannot use shared variables, print, read
  input, call SUBs, FUNCTIONs or methods, create or delete objects, touch the
  cleanup stack, or use impure commands such as `RND`, `TIMER` or files.
* Plans may call other plans, but not themselves, directly or through other
  plans (Zuse's plans had no recursion).
* Plans may use TRAP and LEAVE. A plan that can leave is named with an L like
  any other routine.
* Inputs and results are values: numbers, strings, BITS, records and arrays,
  never objects. Array and record inputs are passed without copying, which is
  safe because the plan cannot change them.

A plan with one result is used like a function: `Max(a, b) + 1`. A plan with
several results is spread with `=> (x, y)`, or one result is picked with `.n`:
`MinMax(a, b).0`.

The slot types may also be written in the linear form of the FU Berlin
implementation (section 11.2):

```
PLAN Max(V0[:8.0], V1[:8.0]) => R0[:8.0]
```

## 8. User types: T, C, R and M

The first letter of a type's name says what kind of type it is, and kbc
enforces it: a type name must start with T, C, R or M followed by a capital
letter.

| Kind | Is | Created by | Copied | Destroyed by |
|---|---|---|---|---|
| T | a value (record) | `DIM` | yes | going out of use |
| C | a heap object | `NEWL` / `NEWLC` | no, a reference | `DELETE` |
| R | a handle to a resource | `DIM` | no, a reference | its `Close()` method |
| M | an interface | (implemented by C and R types) | | |

### 8.1 T types

```
TYPE TPoint
    x AS REAL
    y AS REAL
    FUNCTION Length() AS REAL
        RETURN SQR(x * x + y * y)
    END FUNCTION
END TYPE

DIM p AS TPoint
p.x = 3 : p.y = 4
DIM q AS TPoint = p          ' an independent copy
PRINT p.Length()
```

Fields may be numbers, strings, BITS, other T types and arrays (`iItems(9) AS
INTEGER` or `items AS 10 × INTEGER`), never objects. T types have no
destructor and no inheritance. Their methods work on the record they are
called on and may change it.

### 8.2 C types

```
TYPE CStack EXTENDS CBase
    iItems(15) AS INTEGER
    iTop AS INTEGER

    SUB ConstructL(aFirst AS INTEGER)
        PushL(aFirst)
    END SUB

    SUB PushL(aValue AS INTEGER)
        iTop > UBOUND(iItems) -> LEAVE KErrOverflow
        iItems(iTop) = aValue
        iTop += 1
    END SUB

    DESTRUCTOR
        PRINT "stack gone"
    END DESTRUCTOR
END TYPE
```

* Field names start with `i` and a capital letter.
* `EXTENDS` names one base class: another C type, `CBase` (the default) or
  `CActive` (section 10). Fields and methods are inherited.
* A method with the same name as one in a base class overrides it, and must
  have the same parameters and result type. All methods are virtual.
* Inside a method, fields and other methods can be used without `THIS.`.
  `THIS` is the object itself. `BASE.Method(...)` calls the base class's
  version.
* `DESTRUCTOR ... END DESTRUCTOR` runs when the object is deleted, followed
  by the destructors of its base classes. A destructor must not leave.

### 8.3 R types

```
TYPE RCounter
    iCount AS INTEGER
    SUB Add()
        iCount += 1
    END SUB
    SUB Close()
        PRINT "closed after "; iCount
    END SUB
END TYPE

DIM c AS RCounter            ' DIM creates the handle object
c.Add()
c.Close()
```

An R type must define `SUB Close()` and has no destructor. Fields start with
`i`. R types cannot use EXTENDS. They are not counted by the heap checks, and
`DELETE` refuses them.

### 8.4 Creating and deleting C objects

Objects are made in two phases. `NEWL CName(args)` allocates the object with
all fields empty, pushes it on the cleanup stack, calls its `ConstructL(args)`
method if it has one (the arguments of NEWL are those of ConstructL), and pops
it again. If ConstructL leaves, the object is destroyed by the cleanup stack
and the leave goes on. `NEWLC` does the same but leaves the new object on the
cleanup stack for the caller to pop.

```
DIM s AS CStack = NEWL CStack(1)
...
DELETE s
```

`DELETE` runs the destructors and releases the fields. Using an object after
it was deleted panics (`KB-CBASE 3`), deleting it twice panics (`KB-CBASE 5`),
and using `NOTHING` as an object panics (`KB-CBASE 4`). `DELETE NOTHING` does
nothing, as `delete` of a null pointer does in C++.

Every C object must eventually be deleted. Objects still alive when the
program ends make it panic with `ALLOC` (section 9.6).

### 8.5 M types (interfaces)

```
TYPE MShape
    DECLARE FUNCTION Area() AS REAL
END TYPE

TYPE CSquare EXTENDS CBase IMPLEMENTS MShape
    iSide AS REAL
    FUNCTION Area() AS REAL
        RETURN iSide * iSide
    END FUNCTION
END TYPE

SUB Report(aShape AS MShape)
    PRINT aShape.Area()
END SUB
```

An M type contains only `DECLARE SUB` and `DECLARE FUNCTION` lines. A C or R
type that lists it after `IMPLEMENTS` must define every declared method with
the same parameters and result. A variable or parameter of an M type holds any
object that implements it.

## 9. Leaves, traps, the cleanup stack and panics

kalkülBASIC separates two kinds of failure:

* A **leave** is an expected failure caused by the world outside the program:
  a missing file, a full buffer, bad input. It carries an error code (by
  convention one of the negative `KErr...` values) and unwinds to the nearest
  `TRAP`.
* A **panic** is a programming error: an index out of range, a TBUF that
  overflows, a plan result never assigned. It stops the program with a
  category and a reason number. It cannot be trapped.

### 9.1 LEAVE and LEAVEIFERROR

```
LEAVE KErrNotFound
LEAVEIFERROR code        ' leaves with code if code is negative
```

### 9.2 TRAP and TRAPD

```
TRAPD err                ' declares err AS INTEGER
    LoadSettingsL()
END TRAP
IF err <> KErrNone THEN PRINT "could not load: "; ERRTEXT(err)

TRAP err                 ' uses an existing INTEGER variable
    ...
END TRAP
```

The variable is `KErrNone` (0) if the body ran to its end, or the leave code
if something in it left. `RETURN`, `FIN`, `EXIT` and `CONTINUE` may jump out
of a TRAP body.

### 9.3 The L rule

Any routine that can leave must have a name ending in `L` (or `LC`, see 9.4).
A routine can leave if, outside every TRAP in its body, it contains

* `LEAVE` or `LEAVEIFERROR`,
* `NEWL` or `NEWLC`,
* a command marked as leaving (`OPEN TO READ`, `MAKE MEMBLOCK`, `PARSEINTL`
  and others, see COMMANDS.md), or
* a call to a routine or method whose name ends in `L` or `LC`.

kbc rejects a routine that can leave but is not named so, and names the first
statement that can leave. It warns about a routine named with an L that cannot
leave (except `ConstructL`, `RunL` and methods that override or implement a
declared name). Destructors must not leave at all. Because the name carries
the information, the check needs only one look at each routine.

The main program may leave; a leave that reaches the top of the program stops
it with exit code 2 and a message naming the error and the line.

The upper-case L is what counts: `SUB Fill` and `SUB Install` do not end in L,
`SUB CloseALL` does.

### 9.4 The cleanup stack

A leave unwinds routines without running their remaining code, so anything
they created would be lost. The cleanup stack holds what must be cleaned up if
a leave happens:

| Statement | Effect |
|---|---|
| `PUSHL obj` | push a C object (deleted on cleanup) or an R handle (closed on cleanup) |
| `PUSHL FILE n` | push an open file (closed on cleanup) |
| `PUSHL MEMBLOCK n` | push a memblock (deleted on cleanup) |
| `POP [n]` | remove the top n items (default 1) without cleaning them up |
| `POPANDDESTROY [n]` | remove the top n items and clean them up |

When a leave reaches a TRAP, every item pushed since that TRAP began is
cleaned up, newest first. Strings and references held only in local variables
are not cleaned up; push what must be destroyed.

kbc checks the stack's balance at run time. A routine must return with the
stack as deep as it found it, and a TRAP body must end that way too; otherwise
the program panics (`KB-CBASE 2`). The exception is a FUNCTION whose name ends
in `LC`: it must return an object, and that object must be on top of the
stack, one item deeper than on entry (`KB-CBASE 6`).

```
FUNCTION LoadLC(aPath AS STRING) AS CDocument
    DIM d AS CDocument = NEWLC CDocument()
    d.ReadL(aPath)              ' if this leaves, d is destroyed
    RETURN d                    ' d stays on the cleanup stack
END FUNCTION

DIM doc AS CDocument = LoadLC("notes.txt")
doc.Show()
POPANDDESTROY                   ' doc is deleted here
```

### 9.5 PANIC and ASSERT

```
PANIC "MYAPP", 3                       ' category and reason
ASSERT count >= 0                      ' panics KB-ASSERT with the line number
ASSERT count >= 0, "MYAPP", 4          ' panics with your own category
```

Messages from the runtime and the full list of panic categories are in
RUNTIME.md.

### 9.6 Heap checks

kalkülBASIC counts the C objects alive (active objects included), so a program
can check that a piece of code leaves nothing behind:

```
HEAP MARK
RunTheTestL()
HEAP MARKEND          ' panics ALLOC n if n objects made since HEAP MARK are still alive
HEAP MARKEND 1        ' expect exactly one survivor
```

Marks nest. In addition, a program that reaches its last line with C objects
still alive panics with `ALLOC` and the number of objects.

## 10. Active objects and the scheduler

An active object handles events without blocking and without threads. It
issues a request, marks itself active, and returns; when the request
completes, the scheduler calls its `RunL`. All active objects share one thread
and run one at a time, highest priority first.

```
TYPE CBlinker EXTENDS CActive(KPriorityStandard)
    iTimes AS INTEGER
    SUB Start()
        After(500)               ' ask for a timer event in 500 ms
        SetActive()              ' and say that a request is outstanding
    END SUB
    SUB RunL()
        iTimes += 1
        PRINT "blink "; iTimes; ", status "; iStatus
        IF iTimes < 5 THEN Start() ELSE SCHEDULER STOP
    END SUB
    SUB DoCancel()
    END SUB
    DESTRUCTOR
        Cancel()
    END DESTRUCTOR
END TYPE

DIM b AS CBlinker = NEWL CBlinker()
b.Start()
SCHEDULER START                  ' runs until SCHEDULER STOP
DELETE b
```

A class that extends `CActive` (directly or through another class) must define
`SUB RunL()` and `SUB DoCancel()`, and may define `FUNCTION RunError(aError AS
INTEGER) AS INTEGER`. The priority goes in brackets after CActive and is
inherited by subclasses. Objects join the scheduler when they are created.

Methods every active object has:

| Method | Does |
|---|---|
| `After(ms)` | request a timer completion after ms milliseconds |
| `RequestKey()` | request the next key press; iStatus receives its code |
| `Complete(code)` | complete the request at once with code |
| `SetActive()` | mark a request as outstanding; panics if already active |
| `Cancel()` | if active, call DoCancel, set iStatus to KErrCancel and stop being active |
| `IsActive()` | TRUE while a request is outstanding |
| `iStatus` | the request status: `KRequestPending` while waiting, then the completion code |

A request may be outstanding only once at a time (`KB-SCHED 7`).

`SCHEDULER START` runs the event loop until `SCHEDULER STOP` is executed by
some RunL. Starts may nest. If a RunL leaves, the scheduler calls RunError
with the leave code; if RunError returns `KErrNone` the scheduler carries on,
otherwise (or if there is no RunError) the program panics (`KB-SCHED 2`).

Mistakes the scheduler catches:

* **Stray signal** (`KB-SCHED 1`): a request completed for an object that
  never called `SetActive()`. This is the commonest mistake with active
  objects.
* **Waiting forever** (`KB-SCHED 3`): no request is outstanding, so nothing
  could ever happen; or an object called SetActive() without issuing a
  request. Rather than hang, the program stops and says why.
* **Deleting an active object** (`KB-SCHED 4`) while a request is
  outstanding. Call `Cancel()` in its destructor.

## 11. Zuse's notation: ZUSE blocks and annotations

### 11.1 ZUSE blocks

Plankalkül was written in two dimensions. The top line holds the expression;
under each variable letter, the V row gives its number, the K row its
component index and the S row its structure (type). A ZUSE block accepts that
layout:

```
PLAN Max(V0[:8.0], V1[:8.0]) => R0[:8.0]
    ZUSE
       | V => R
     V | 0    0
     S | 1.8  1.8
       | R < V -> V => R
     V | 0   1    1    0
     S | 1.8 1.8  1.8  1.8
    END ZUSE
END PLAN
```

Rules:

* `ZUSE` and `END ZUSE` stand on lines of their own.
* Each row has a label, a `|`, and its content. An empty label marks an
  expression row; `V`, `K` and `S` rows belong to the expression row above
  them (`A`, Zuse's earlier name for the S row, is accepted too).
* In the expression row, the single capital letters `V`, `Z` and `R` are
  variables. The V-row entry that covers the letter's column gives its
  number. A missing number is an error that names the column.
* A K-row entry adds a component: a number becomes `.n`, a name becomes
  `(name)`, and dotted entries such as `0.i` combine both (`.0(i)`).
* An S-row entry adds a type annotation: `0` is a bit, `1.n` is Zuse's
  S1.n (n bits), `m×1.n` an array of m such values; `i`, `r`, `b` and `s`
  mean INTEGER, REAL, BOOLEAN and STRING.
* Columns are counted in characters, so the rows must be aligned with
  spaces. Tabs are refused.

Each expression row becomes one ordinary statement, on the line of the
expression row, so error messages point into the block. `kbc -zeilen file.kb`
prints the program with every ZUSE block expanded.

Zuse's constants (C) are not supported in ZUSE blocks; use K constants.

### 11.2 Annotations

`name[:spec]` states a type in the linear form used by Rojas and his
colleagues in their 2000 implementation. The spec is one of:

| Spec | Type |
|---|---|
| `0` | BIT |
| `n.0` | BITS(n); `1.0` is a single bit |
| `m×n.0` (or `mxn.0`) | an array of m BITS(n) |
| `i`, `r`, `b`, `s` | INTEGER, REAL, BOOLEAN, STRING (kalkülBASIC additions) |

On the first assignment to a Z value the annotation declares its type. On plan
slots without `AS` it gives their type. Everywhere else kbc checks that the
value really has that type and reports a mismatch.

## 12. The command set

Command names may be several words long (`WRITE MEMBLOCK BYTE`), statement
commands take their arguments without brackets, and functions take them in
brackets, even when there are none (`TIMER()`, `SCREEN WIDTH()`). kbc reads
the longest run of words that names a command. The one-word statement commands
(`CLS`, `INK`, `TEXT`, `SYNC`, `WAIT`, `SLEEP`, `RANDOMIZE`) are recognised
only at the start of a statement, so the same words remain usable as variable
names. String functions may be written with or without `$`: `INKEY()` and
`INKEY$()` are the same.

The categories are strings, numbers, the console and SYNC frame buffer, files,
memblocks and runtime control. Every command, with its parameters, result and
whether it can leave, is listed in COMMANDS.md.

## 13. The preprocessor

Lines starting with `#` are directives:

| Directive | Effect |
|---|---|
| `#INCLUDE "file.kb"` | include a file, found relative to the including file, then in `-i` directories |
| `#INCLUDE ONCE "file.kb"` | include it only the first time |
| `#DEFINE NAME` | define a symbol (symbols have no values) |
| `#UNDEF NAME` | forget it |
| `#IFDEF NAME` / `#IFNDEF NAME` | compile the following lines only if NAME is (not) defined |
| `#ELSE`, `#ENDIF` | |
| `#ERROR text` | stop compiling with that message |

Predefined symbols: `__KB__`, `__KALKULBASIC__`, `__KB_WINDOWS__` or
`__KB_UNIX__`, and one of `__KB_LINUX__`, `__KB_MACOS__`, `__KB_BSD__`. They
describe the target, not the machine kbc runs on. `PLATFORM()` returns the
same information at run time: "linux", "windows", "macos", "bsd".

## 14. Using kbc

```
kbc hello.kb                 builds hello (hello.exe on Windows)
kbc -run hello.kb -- a b     builds in a temporary directory, runs with arguments a b
kbc -check hello.kb          checks only; no C compiler needed
kbc -x tool hello.kb         names the executable
kbc -target win64 hello.kb   cross-builds hello.exe with MinGW-w64
kbc -emit-c hello.c hello.kb writes the generated C
kbc -zeilen hello.kb         shows ZUSE blocks in linear form
kbc -keywords                prints the keyword list for editors
kbc -help                    lists every option
```

kbc needs a C99 compiler. It uses `-cc` if given, then the `KB_CC` environment
variable, then the first of `cc`, `gcc`, `clang` and `tcc` it finds. For
`-target win64` and `win32` on a non-Windows machine it looks for
`x86_64-w64-mingw32-gcc` and `i686-w64-mingw32-gcc`. The runtime library is
built into kbc and compiled together with each program, so nothing else has to
be installed.

Diagnostics have the form `file.kb(12) error: message`, which editors can
parse. The exit code of kbc is 0 on success and 1 on errors. With `-run`, it
is the program's own exit code.

Programs exit with 0 normally, 2 after a leave nobody trapped, 3 after a
panic, and with the given code after `END code`.

## 15. The rules kbc enforces

Checked when compiling:

| Rule | Section |
|---|---|
| Type names start with T, C, R or M and a capital letter | 8 |
| ENUM names start with T; enumerators with E | 8 |
| Constants start with K; string constants use `_LIT` | 4 |
| Fields of C and R types start with i | 8 |
| A routine that can leave ends in L; one ending in LC returns an object | 9 |
| Destructors do not leave | 8 |
| T types have no destructor and hold no objects | 8 |
| R types define Close() and have no destructor | 8 |
| M types only declare methods | 8 |
| Active objects define RunL and DoCancel | 10 |
| Overrides keep the signature | 8 |
| Plan inputs are V0, V1, ... and read-only; results are R0, R1, ... | 7 |
| Plans have no side effects and no recursion | 7 |
| A plain W loop must be able to end | 6 |
| MU and UM appear only inside W loops | 6 |
| A REAL does not become an INTEGER without INT, FIX or CINT | 3 |
| BYREF arguments are variables; V values are never passed BYREF | 7 |

Checked while the program runs: array indexes, integer overflow, division by
zero, TBUF lengths, bit ranges, plan results, THE, cleanup stack balance, LC
results, deleted and NOTHING objects, leaked objects, file and memblock
numbers, and the scheduler mistakes of section 10.
