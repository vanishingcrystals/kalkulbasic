# kalkülBASIC Command Reference

The builtin commands and functions, grouped by subject. Statement commands take their parameters without brackets; functions take them in brackets, even when there are none. Names of several words are written with single spaces. Functions returning a string may also be written with a `$` (`INKEY$()`).

Commands marked *pure* may be used inside a PLAN. Commands that list leave codes can leave, so a routine that uses them outside a TRAP must have a name ending in L.

Language keywords (PRINT, DIM, TRAP, the W loops and so on) are described in MANUAL.md.

## Index

**Strings:** LEN, ULEN, LEFT, RIGHT, MID, UCASE, LCASE, LTRIM, RTRIM, TRIM, INSTR, CHR, ASC, SPACE, STR, HEX, BIN, ZUSE, VAL, VALINT, PARSEINTL, PARSEREALL, ERRTEXT, PLATFORM

**Numbers:** ABS, SGN, MIN, MAX, SQR, SIN COS TAN, ATN, ATAN2, EXP, LOG, INT, FIX, CINT, CREAL, POPCOUNT, RGB, RND, TIMER, DATE, TIME, COMMAND, ARGC

**Console:** CLS, INK, SET CURSOR, TEXT, SYNC ON, SYNC OFF, SYNC, SYNC RATE, WAIT, WAIT KEY, INKEY, SCREEN WIDTH, SCREEN HEIGHT, HIDE CURSOR, SHOW CURSOR, RANDOMIZE

**Files:** OPEN TO READ, OPEN TO WRITE, OPEN TO APPEND, READ STRING, WRITE STRING, CLOSE FILE, DELETE FILE, FILE EXIST, FILE END, FILE OPEN

**Memblocks:** MAKE MEMBLOCK, DELETE MEMBLOCK, MEMBLOCK EXIST, MEMBLOCK SIZE, MEMBLOCK BYTE, WRITE MEMBLOCK BYTE, MEMBLOCK DWORD, WRITE MEMBLOCK DWORD, MEMBLOCK BITS, WRITE MEMBLOCK BITS, COPY MEMBLOCK

**Runtime control:** SCHEDULER START, SCHEDULER STOP, HEAP MARK, HEAP MARKEND


---

## Strings

Positions in strings count from 1, as in BASIC. Lengths and positions are in bytes; the text is UTF-8.


### LEN

```
result = LEN(String)
```

**Parameters**

- *String* (String): the text

**Returns:** Integer *(pure)*

Returns the length of the string in bytes.

```
PRINT LEN("Zuse")          ' 4
```

See also: ULEN


### ULEN

```
result = ULEN(String)
```

**Parameters**

- *String* (String): the text

**Returns:** Integer *(pure)*

Returns the number of characters in the string, counting each UTF-8 sequence once. kalkülBASIC addition.

```
PRINT LEN("Kalkül"); " "; ULEN("Kalkül")   ' 7 6
```

See also: LEN


### LEFT

```
result = LEFT(String, Count)
```

**Parameters**

- *String* (String): the text
- *Count* (Integer): how many bytes to take

**Returns:** String *(pure)*

Returns the first Count bytes of the string. A Count of zero or less gives an empty string; a Count beyond the end gives the whole string.

```
PRINT LEFT("Plankalkül", 4)   ' Plan
```

See also: RIGHT, MID


### RIGHT

```
result = RIGHT(String, Count)
```

**Parameters**

- *String* (String): the text
- *Count* (Integer): how many bytes to take

**Returns:** String *(pure)*

Returns the last Count bytes of the string.

```
PRINT RIGHT("Zuse Z3", 2)   ' Z3
```

See also: LEFT, MID


### MID

```
result = MID(String, Start [, Count])
```

**Parameters**

- *String* (String): the text
- *Start* (Integer): position of the first byte, from 1
- *Count* (Integer): optional; how many bytes. Without it, the rest of the string

**Returns:** String *(pure)*

Returns part of a string. A Start outside the string gives an empty string. There is no MID statement for overwriting part of a string.

```
PRINT MID("Plankalkül", 5, 4)   ' kalk
```


### UCASE

```
result = UCASE(String)
```

**Parameters**

- *String* (String): the text

**Returns:** String *(pure)*

Returns the string with the ASCII letters a to z made upper case. Other characters are left as they are.

```
PRINT UCASE("plan")   ' PLAN
```

See also: LCASE


### LCASE

```
result = LCASE(String)
```

**Parameters**

- *String* (String): the text

**Returns:** String *(pure)*

Returns the string with the ASCII letters A to Z made lower case.

```
PRINT LCASE("PLAN")   ' plan
```

See also: UCASE


### LTRIM

```
result = LTRIM(String)
```

**Parameters**

- *String* (String): the text

**Returns:** String *(pure)*

Removes spaces and tabs from the start of the string.

```
PRINT "["; LTRIM("   x"); "]"   ' [x]
```

See also: RTRIM, TRIM


### RTRIM

```
result = RTRIM(String)
```

**Parameters**

- *String* (String): the text

**Returns:** String *(pure)*

Removes spaces and tabs from the end of the string.

```
PRINT "["; RTRIM("x   "); "]"   ' [x]
```

See also: LTRIM, TRIM


### TRIM

```
result = TRIM(String)
```

**Parameters**

- *String* (String): the text

**Returns:** String *(pure)*

Removes spaces and tabs from both ends of the string.

```
PRINT "["; TRIM("  x  "); "]"   ' [x]
```


### INSTR

```
result = INSTR([Start,] String, Find)
```

**Parameters**

- *Start* (Integer): optional; position to start searching from, default 1
- *String* (String): the text to search
- *Find* (String): the text to look for

**Returns:** Integer *(pure)*

Returns the position of the first occurrence of Find in String at or after Start, or 0 if there is none. An empty Find is found at Start.

```
PRINT INSTR("Plankalkül", "kal")      ' 5
PRINT INSTR(6, "abcabc", "abc")       ' 0
```


### CHR

```
result = CHR(Code)
```

**Parameters**

- *Code* (Integer): a Unicode code point, 0 to &H10FFFF

**Returns:** String *(pure)*

Returns the character with the given code, encoded as UTF-8. A code outside the range panics with KB-ARG 1.

```
PRINT CHR(65); CHR(&HFC)   ' Aü
```

See also: ASC


### ASC

```
result = ASC(String [, Position])
```

**Parameters**

- *String* (String): the text
- *Position* (Integer): optional; which byte, default 1

**Returns:** Integer *(pure)*

Returns the value of one byte of the string, or 0 if Position is outside it. For text outside ASCII this is one byte of the UTF-8 sequence, not the code point.

```
PRINT ASC("A")   ' 65
```

See also: CHR


### SPACE

```
result = SPACE(Count)
```

**Parameters**

- *Count* (Integer): number of spaces

**Returns:** String *(pure)*

Returns a string of Count spaces.

```
PRINT "["; SPACE(3); "]"   ' [   ]
```


### STR

```
result = STR(Value)
```

**Parameters**

- *Value* (any number, BITS or Boolean): the value to convert

**Returns:** String *(pure)*

Returns the value as text, in the same form PRINT uses. A string is returned unchanged. No space is put in front of positive numbers.

```
PRINT "[" & STR(42) & "] [" & STR(2.5) & "] [" & STR(TRUE) & "]"   ' [42] [2.5] [true]
```

See also: VAL


### HEX

```
result = HEX(Value [, Digits])
```

**Parameters**

- *Value* (Integer): the number
- *Digits* (Integer): optional; pad with zeros to at least this many digits

**Returns:** String *(pure)*

Returns the number in hexadecimal, upper case, without a prefix. Negative numbers show their 64-bit two's complement form.

```
PRINT HEX(255); " "; HEX(10, 4)   ' FF 000A
```

See also: BIN, ZUSE


### BIN

```
result = BIN(Value [, Digits])
```

**Parameters**

- *Value* (Integer): the number
- *Digits* (Integer): optional; pad with zeros

**Returns:** String *(pure)*

Returns the number in binary.

```
PRINT BIN(10, 8)   ' 00001010
```

See also: HEX, ZUSE


### ZUSE

```
result = ZUSE(Value [, Digits])
```

**Parameters**

- *Value* (Integer): the number
- *Digits* (Integer): optional; pad with zeros

**Returns:** String *(pure)*

Returns the number in binary written the way Zuse wrote it, with L for one and 0 for zero. The result can be read back with an &Z literal. kalkülBASIC addition.

```
PRINT ZUSE(9, 4)   ' L00L
```

See also: BIN


### VAL

```
result = VAL(String)
```

**Parameters**

- *String* (String): text holding a number

**Returns:** Real *(pure)*

Converts text to a REAL. Leading spaces are skipped. Text that is not a number gives 0, as in BASIC; use PARSEREALL when bad input should be an error.

```
PRINT VAL("2.5") * 2   ' 5
```

See also: VALINT, PARSEREALL


### VALINT

```
result = VALINT(String)
```

**Parameters**

- *String* (String): text holding a whole number

**Returns:** Integer *(pure)*

Converts text to an INTEGER. &H and &B prefixes are understood. Text that is not a number gives 0.

```
PRINT VALINT("&HFF")   ' 255
```

See also: VAL, PARSEINTL


### PARSEINTL

```
result = PARSEINTL(String)
```

**Parameters**

- *String* (String): text holding a whole number

**Returns:** Integer *(pure)*

**Leaves:** KErrArgument, KErrOverflow

Converts text to an INTEGER, like VALINT, but leaves with KErrArgument if the whole string is not a number and with KErrOverflow if it does not fit. Spaces around the number are allowed.

```
TRAPD err
    PRINT PARSEINTL("12x")
END TRAP
PRINT ERRTEXT(err)   ' KErrArgument
```


### PARSEREALL

```
result = PARSEREALL(String)
```

**Parameters**

- *String* (String): text holding a number

**Returns:** Real *(pure)*

**Leaves:** KErrArgument

Converts text to a REAL, like VAL, but leaves with KErrArgument if the whole string is not a number.

```
PRINT PARSEREALL("6.02e23")   ' 6.02e+23
```


### ERRTEXT

```
result = ERRTEXT(Code)
```

**Parameters**

- *Code* (Integer): an error code

**Returns:** String *(pure)*

Returns the name of a system error code, such as "KErrNotFound" for -1, or "error n" for codes without a name.

```
PRINT ERRTEXT(KErrEof)   ' KErrEof
```


### PLATFORM

```
result = PLATFORM()
```

**Returns:** String *(pure)*

Returns the operating system the program was built for: "linux", "windows", "macos", "bsd" or "unknown".

```
PRINT "built for "; PLATFORM()
```


---

## Numbers

Functions marked as numeric accept INTEGER or REAL; if any argument is REAL the result is REAL.


### ABS

```
result = ABS(Value)
```

**Parameters**

- *Value* (Integer or Real): the number

**Returns:** same as Value *(pure)*

Returns the absolute value. ABS(KMinInteger) panics with KB-ARITH 1, because the result does not fit.

```
PRINT ABS(-7); " "; ABS(-2.5)   ' 7 2.5
```


### SGN

```
result = SGN(Value)
```

**Parameters**

- *Value* (Integer or Real): the number

**Returns:** Integer *(pure)*

Returns -1, 0 or 1 according to the sign of the value.

```
PRINT SGN(-3.2)   ' -1
```


### MIN

```
result = MIN(A, B)
```

**Parameters**

- *A* (Integer or Real)
- *B* (Integer or Real)

**Returns:** INTEGER, or REAL if either is REAL *(pure)*

Returns the smaller of two numbers.

```
PRINT MIN(3, 1.5)   ' 1.5
```

See also: MAX


### MAX

```
result = MAX(A, B)
```

**Parameters**

- *A* (Integer or Real)
- *B* (Integer or Real)

**Returns:** INTEGER, or REAL if either is REAL *(pure)*

Returns the larger of two numbers.

```
PRINT MAX(4, 9)   ' 9
```

See also: MIN


### SQR

```
result = SQR(Value)
```

**Parameters**

- *Value* (Real): a number, not negative

**Returns:** Real *(pure)*

Returns the square root. SQRT is the same function. A negative value panics with KB-ARITH 4.

```
PRINT SQR(2)   ' 1.4142135623731
```


### SIN COS TAN

```
result = SIN(Radians)
```

**Parameters**

- *Radians* (Real): an angle in radians

**Returns:** Real *(pure)*

The trigonometric functions. COS and TAN are written the same way.

```
PRINT SIN(KPi / 2)   ' 1
```


### ATN

```
result = ATN(Value)
```

**Parameters**

- *Value* (Real)

**Returns:** Real *(pure)*

Returns the arc tangent in radians, between -pi/2 and pi/2.

```
PRINT ATN(1) * 4   ' 3.14159265358979
```

See also: ATAN2


### ATAN2

```
result = ATAN2(Y, X)
```

**Parameters**

- *Y* (Real)
- *X* (Real)

**Returns:** Real *(pure)*

Returns the angle of the point (X, Y) in radians, between -pi and pi.

```
PRINT ATAN2(1, -1)
```


### EXP

```
result = EXP(Value)
```

**Parameters**

- *Value* (Real)

**Returns:** Real *(pure)*

Returns e raised to the power Value.

```
PRINT EXP(1)   ' 2.71828182845905
```


### LOG

```
result = LOG(Value)
```

**Parameters**

- *Value* (Real): a number above zero

**Returns:** Real *(pure)*

Returns the natural logarithm. A value of zero or less panics with KB-ARITH 4.

```
PRINT LOG(EXP(2))   ' 2
```


### INT

```
result = INT(Value)
```

**Parameters**

- *Value* (Real)

**Returns:** Integer *(pure)*

Rounds down to the next whole number and returns it as an INTEGER. A value that does not fit an INTEGER panics with KB-ARITH 3.

```
PRINT INT(2.7); " "; INT(-2.5)   ' 2 -3
```

See also: FIX, CINT


### FIX

```
result = FIX(Value)
```

**Parameters**

- *Value* (Real)

**Returns:** Integer *(pure)*

Drops the fraction, rounding toward zero.

```
PRINT FIX(-2.5)   ' -2
```

See also: INT, CINT


### CINT

```
result = CINT(Value)
```

**Parameters**

- *Value* (Real)

**Returns:** Integer *(pure)*

Rounds to the nearest whole number; halves go away from zero.

```
PRINT CINT(2.5); " "; CINT(-2.5)   ' 3 -3
```

See also: INT, FIX


### CREAL

```
result = CREAL(Value)
```

**Parameters**

- *Value* (Integer or Real)

**Returns:** Real *(pure)*

Returns the value as a REAL. Rarely needed, since INTEGER becomes REAL by itself.

```
PRINT CREAL(7) / 2   ' 3.5
```


### POPCOUNT

```
result = POPCOUNT(Value)
```

**Parameters**

- *Value* (Integer or BITS)

**Returns:** Integer *(pure)*

Returns the number of one bits in the value.

```
PRINT POPCOUNT(&B1011)   ' 3
```


### RGB

```
result = RGB(Red, Green, Blue)
```

**Parameters**

- *Red* (Integer): 0 to 255
- *Green* (Integer): 0 to 255
- *Blue* (Integer): 0 to 255

**Returns:** Integer *(pure)*

Combines three colour components into one colour value for INK.

```
INK RGB(255, 128, 0), -1
```

See also: INK


### RND

```
result = RND()
result = RND(Range)
```

**Parameters**

- *Range* (Integer): optional; the highest number wanted

**Returns:** REAL without Range, INTEGER with it

Without an argument, returns a REAL from 0 up to but not including 1. With a Range, returns a whole number from 0 to Range inclusive. The generator is the same on every platform, so a program gives the same numbers each run until RANDOMIZE gives it another seed.

```
RANDOMIZE TIMER()
PRINT "die: "; RND(5) + 1
```

See also: RANDOMIZE


### TIMER

```
result = TIMER()
```

**Returns:** Integer

Returns the number of milliseconds since the program started.

```
DIM t AS INTEGER = TIMER()
WAIT 100
PRINT TIMER() - t; " ms"
```


### DATE

```
result = DATE()
```

**Returns:** String

Returns today's date as mm-dd-yyyy. DATE$ is the same.

```
PRINT DATE$()
```


### TIME

```
result = TIME()
```

**Returns:** String

Returns the time as hh:mm:ss. TIME$ is the same.

```
PRINT TIME$()
```


### COMMAND

```
result = COMMAND(Index)
```

**Parameters**

- *Index* (Integer): 0 for the program itself, 1 for the first argument

**Returns:** String

Returns a command line argument, or an empty string if there is no such argument.

```
FOR k = 1 TO ARGC()
    PRINT COMMAND$(k)
NEXT
```

See also: ARGC


### ARGC

```
result = ARGC()
```

**Returns:** Integer

Returns the number of command line arguments, not counting the program name.

```
PRINT ARGC(); " argument(s)"
```

See also: COMMAND


---

## Console

The text screen is addressed in columns and rows from 0, top left. Colours use 24-bit terminal escape codes; on Windows the program switches the console to accept them. Without SYNC ON everything appears at once; with SYNC ON, drawing goes to a frame buffer that SYNC shows.


### CLS

```
CLS
```

**Returns:** nothing; this is a statement

Clears the screen (or, after SYNC ON, the frame buffer) in the current INK background colour and moves the cursor to the top left.

```
CLS
PRINT "fresh screen"
```

See also: INK


### INK

```
INK Foreground Color, Background Color
```

**Parameters**

- *Foreground Color* (Integer): an RGB() value, or -1 for the terminal's own colour
- *Background Color* (Integer): an RGB() value, or -1

**Returns:** nothing; this is a statement

Sets the colours used by PRINT, TEXT and CLS from now on.

```
INK RGB(255, 255, 0), RGB(0, 0, 128)
PRINT "yellow on blue"
INK -1, -1
```

See also: RGB


### SET CURSOR

```
SET CURSOR X, Y
```

**Parameters**

- *X* (Integer): column
- *Y* (Integer): row

**Returns:** nothing; this is a statement

Moves the PRINT position.

```
SET CURSOR 10, 5
PRINT "here"
```


### TEXT

```
TEXT X, Y, String
```

**Parameters**

- *X* (Integer): column
- *Y* (Integer): row
- *String* (String): the text

**Returns:** nothing; this is a statement

Writes text at a position without moving the PRINT position.

```
TEXT 0, 0, "score: 100"
```


### SYNC ON

```
SYNC ON
```

**Returns:** nothing; this is a statement

Switches to manual refresh. From now on CLS, PRINT and TEXT draw into a frame buffer the size of the terminal, and nothing is shown until SYNC. Only the rows that changed since the last SYNC are sent to the terminal, so animation does not flicker.

```
SYNC ON
DO
    CLS
    TEXT RND(70), RND(20), "*"
    SYNC
LOOP UNTIL LEN(INKEY()) > 0
```

See also: SYNC, SYNC OFF, SYNC RATE


### SYNC OFF

```
SYNC OFF
```

**Returns:** nothing; this is a statement

Shows the frame buffer one last time and returns to immediate output.

```
SYNC OFF
```

See also: SYNC ON


### SYNC

```
SYNC
```

**Returns:** nothing; this is a statement

Shows the frame buffer (after SYNC ON) and then waits as long as needed to keep to the SYNC RATE. Without SYNC ON it only flushes output.

```
SYNC
```

See also: SYNC ON, SYNC RATE


### SYNC RATE

```
SYNC RATE Rate
```

**Parameters**

- *Rate* (Integer): frames per second; 0 for no limit

**Returns:** nothing; this is a statement

Sets the highest number of frames per second SYNC allows. The default is no limit.

```
SYNC ON
SYNC RATE 30
```

See also: SYNC


### WAIT

```
WAIT Milliseconds
```

**Parameters**

- *Milliseconds* (Integer): how long to pause

**Returns:** nothing; this is a statement

Pauses the program. SLEEP is another name for it.

```
PRINT "wait for it"
WAIT 500
PRINT "now"
```


### WAIT KEY

```
WAIT KEY
```

**Returns:** nothing; this is a statement

Waits until a key is pressed. The key is consumed.

```
PRINT "press a key"
WAIT KEY
```

See also: INKEY


### INKEY

```
result = INKEY()
```

**Returns:** String

Returns the next waiting key as a one-character string, or an empty string if no key is waiting. It does not wait. INKEY$ is the same. On a terminal, keys are read without echo; special keys arrive as their escape sequence, one byte per call.

```
DO
    DIM k AS STRING = INKEY()
    IF k <> "" THEN PRINT "you pressed "; k
LOOP UNTIL k = "q"
```

See also: WAIT KEY


### SCREEN WIDTH

```
result = SCREEN WIDTH()
```

**Returns:** Integer

Returns the width of the terminal in columns, or 80 if it cannot be found.

```
PRINT SCREEN WIDTH(); " x "; SCREEN HEIGHT()
```

See also: SCREEN HEIGHT


### SCREEN HEIGHT

```
result = SCREEN HEIGHT()
```

**Returns:** Integer

Returns the height of the terminal in rows, or 25 if it cannot be found.

```
PRINT SCREEN HEIGHT()
```

See also: SCREEN WIDTH


### HIDE CURSOR

```
HIDE CURSOR
```

**Returns:** nothing; this is a statement

Hides the terminal cursor. It is shown again when the program ends.

```
HIDE CURSOR
```

See also: SHOW CURSOR


### SHOW CURSOR

```
SHOW CURSOR
```

**Returns:** nothing; this is a statement

Shows the terminal cursor again.

```
SHOW CURSOR
```

See also: HIDE CURSOR


### RANDOMIZE

```
RANDOMIZE Seed
```

**Parameters**

- *Seed* (Integer): any number

**Returns:** nothing; this is a statement

Starts the random number generator from the given seed. The same seed always gives the same sequence.

```
RANDOMIZE 1941
PRINT RND(99)
```

See also: RND


---

## Files

Files are numbered from 1 to 64. Commands that can fail leave with a system error code, so routines that use them end in L. A file can be put on the cleanup stack with PUSHL FILE n.


### OPEN TO READ

```
OPEN TO READ File Number, Filename
```

**Parameters**

- *File Number* (Integer): 1 to 64
- *Filename* (String): the file to read

**Returns:** nothing; this is a statement

**Leaves:** KErrNotFound if the file does not exist, KErrAccessDenied, KErrInUse if the number is already open

Opens a file for reading.

```
OPEN TO READ 1, "data.txt"
PUSHL FILE 1
...
POPANDDESTROY
```

See also: READ STRING, CLOSE FILE


### OPEN TO WRITE

```
OPEN TO WRITE File Number, Filename
```

**Parameters**

- *File Number* (Integer): 1 to 64
- *Filename* (String): the file to create

**Returns:** nothing; this is a statement

**Leaves:** KErrAlreadyExists, KErrAccessDenied, KErrInUse, KErrDiskFull

Creates a file for writing. The file must not exist already: OPEN TO WRITE never overwrites. Delete the old file first, or use OPEN TO APPEND.

```
IF FILE EXIST("out.txt") THEN DELETE FILE "out.txt"
OPEN TO WRITE 1, "out.txt"
WRITE STRING 1, "hello"
CLOSE FILE 1
```

See also: OPEN TO APPEND, WRITE STRING


### OPEN TO APPEND

```
OPEN TO APPEND File Number, Filename
```

**Parameters**

- *File Number* (Integer): 1 to 64
- *Filename* (String): the file

**Returns:** nothing; this is a statement

**Leaves:** KErrAccessDenied, KErrInUse

Opens a file for writing at its end, creating it if it does not exist. kalkülBASIC addition.

```
OPEN TO APPEND 3, "log.txt"
WRITE STRING 3, TIME$() & " started"
CLOSE FILE 3
```

See also: OPEN TO WRITE


### READ STRING

```
READ STRING File Number, Variable String
```

**Parameters**

- *File Number* (Integer): an open file
- *Variable String* (String variable): receives the line

**Returns:** nothing; this is a statement

**Leaves:** KErrEof when there is nothing left to read

Reads the next line into the variable, without its line ending (LF or CR LF).

```
DIM line$
WHILE NOT FILE END(1)
    READ STRING 1, line$
    PRINT line$
WEND
```

See also: FILE END


### WRITE STRING

```
WRITE STRING File Number, String
```

**Parameters**

- *File Number* (Integer): a file open for writing
- *String* (String): the line

**Returns:** nothing; this is a statement

**Leaves:** KErrWrite if the write fails

Writes the string and a line feed.

```
WRITE STRING 1, "one line"
```


### CLOSE FILE

```
CLOSE FILE File Number
```

**Parameters**

- *File Number* (Integer): an open file

**Returns:** nothing; this is a statement

Closes the file. Closing a file number that is not open panics with KB-FILE 1.

```
CLOSE FILE 1
```


### DELETE FILE

```
DELETE FILE Filename
```

**Parameters**

- *Filename* (String): the file

**Returns:** nothing; this is a statement

**Leaves:** KErrNotFound, KErrAccessDenied

Deletes a file.

```
DELETE FILE "old.txt"
```


### FILE EXIST

```
result = FILE EXIST(Filename)
```

**Parameters**

- *Filename* (String)

**Returns:** Boolean

Returns TRUE if the file exists and can be opened for reading.

```
PRINT FILE EXIST("data.txt")
```


### FILE END

```
result = FILE END(File Number)
```

**Parameters**

- *File Number* (Integer): an open file

**Returns:** Boolean

Returns TRUE if nothing is left to read.

```
WHILE NOT FILE END(1)
    READ STRING 1, line$
WEND
```


### FILE OPEN

```
result = FILE OPEN(File Number)
```

**Parameters**

- *File Number* (Integer)

**Returns:** Boolean

Returns TRUE if the file number is open.

```
IF FILE OPEN(1) THEN CLOSE FILE 1
```


---

## Memblocks

A memblock is a numbered block of raw bytes. Numbers run from 1 to 1024 and positions from 0. Reading or writing outside a block panics with KB-MEM 2. kalkülBASIC adds bit-level access, since Zuse's data were all built from bits.


### MAKE MEMBLOCK

```
MAKE MEMBLOCK Memblock Number, Size in Bytes
```

**Parameters**

- *Memblock Number* (Integer): 1 to 1024
- *Size in Bytes* (Integer): at least 1

**Returns:** nothing; this is a statement

**Leaves:** KErrAlreadyExists if the number is taken, KErrArgument for a bad size, KErrNoMemory

Creates a memblock filled with zero bytes.

```
MAKE MEMBLOCK 1, 256
PUSHL MEMBLOCK 1
```

See also: DELETE MEMBLOCK


### DELETE MEMBLOCK

```
DELETE MEMBLOCK Memblock Number
```

**Parameters**

- *Memblock Number* (Integer): an existing memblock

**Returns:** nothing; this is a statement

Frees the memblock. Deleting one that does not exist panics with KB-MEM 1.

```
DELETE MEMBLOCK 1
```


### MEMBLOCK EXIST

```
result = MEMBLOCK EXIST(Memblock Number)
```

**Parameters**

- *Memblock Number* (Integer)

**Returns:** Boolean

Returns TRUE if the memblock exists.

```
IF MEMBLOCK EXIST(1) THEN DELETE MEMBLOCK 1
```


### MEMBLOCK SIZE

```
result = MEMBLOCK SIZE(Memblock Number)
```

**Parameters**

- *Memblock Number* (Integer)

**Returns:** Integer

Returns the size in bytes.

```
PRINT MEMBLOCK SIZE(1)
```


### MEMBLOCK BYTE

```
result = MEMBLOCK BYTE(Memblock Number, Position)
```

**Parameters**

- *Memblock Number* (Integer)
- *Position* (Integer): from 0

**Returns:** Integer

Returns the byte at the position, 0 to 255.

```
PRINT MEMBLOCK BYTE(1, 0)
```

See also: WRITE MEMBLOCK BYTE


### WRITE MEMBLOCK BYTE

```
WRITE MEMBLOCK BYTE Memblock Number, Position, Byte
```

**Parameters**

- *Memblock Number* (Integer)
- *Position* (Integer): from 0
- *Byte* (Integer): only the low 8 bits are stored

**Returns:** nothing; this is a statement

Writes one byte.

```
WRITE MEMBLOCK BYTE 1, 0, 255
```


### MEMBLOCK DWORD

```
result = MEMBLOCK DWORD(Memblock Number, Position)
```

**Parameters**

- *Memblock Number* (Integer)
- *Position* (Integer): from 0

**Returns:** Integer

Returns the unsigned 32-bit value stored little-endian at the position.

```
PRINT HEX(MEMBLOCK DWORD(1, 4))
```

See also: WRITE MEMBLOCK DWORD


### WRITE MEMBLOCK DWORD

```
WRITE MEMBLOCK DWORD Memblock Number, Position, DWord
```

**Parameters**

- *Memblock Number* (Integer)
- *Position* (Integer): from 0
- *DWord* (Integer): only the low 32 bits are stored

**Returns:** nothing; this is a statement

Writes four bytes, least significant first.

```
WRITE MEMBLOCK DWORD 1, 4, &H12345678
```


### MEMBLOCK BITS

```
result = MEMBLOCK BITS(Memblock Number, Bit Position, Width)
```

**Parameters**

- *Memblock Number* (Integer)
- *Bit Position* (Integer): from 0; bit k is bit k MOD 8 of byte k \ 8
- *Width* (Integer): 1 to 64

**Returns:** Integer

Reads Width bits starting at a bit position. The first bit read becomes bit 0 of the result. kalkülBASIC addition.

```
PRINT BIN(MEMBLOCK BITS(1, 3, 5), 5)
```

See also: WRITE MEMBLOCK BITS


### WRITE MEMBLOCK BITS

```
WRITE MEMBLOCK BITS Memblock Number, Bit Position, Width, Value
```

**Parameters**

- *Memblock Number* (Integer)
- *Bit Position* (Integer): from 0
- *Width* (Integer): 1 to 64
- *Value* (Integer): the low Width bits are stored

**Returns:** nothing; this is a statement

Writes Width bits starting at a bit position, leaving the bits around them unchanged. kalkülBASIC addition.

```
WRITE MEMBLOCK BITS 1, 3, 5, &B10111
```


### COPY MEMBLOCK

```
COPY MEMBLOCK From, To, PosFrom, PosTo, Bytes
```

**Parameters**

- *From* (Integer): source memblock
- *To* (Integer): destination memblock, may be the same
- *PosFrom* (Integer)
- *PosTo* (Integer)
- *Bytes* (Integer): how many bytes

**Returns:** nothing; this is a statement

Copies bytes from one memblock to another. Overlapping ranges in the same memblock are copied correctly.

```
COPY MEMBLOCK 1, 2, 0, 0, MEMBLOCK SIZE(1)
```


---

## Runtime control

Commands for the scheduler, the cleanup stack and the heap checks.


### SCHEDULER START

```
SCHEDULER START
```

**Returns:** nothing; this is a statement

Runs the active scheduler: waits for requests of active objects to complete and calls their RunL methods, highest priority first, until SCHEDULER STOP. May be nested. See the manual, section 10.

```
SCHEDULER START
```

See also: SCHEDULER STOP


### SCHEDULER STOP

```
SCHEDULER STOP
```

**Returns:** nothing; this is a statement

Makes the innermost SCHEDULER START return once the current RunL has finished. Panics with KB-SCHED 9 if no scheduler is running.

```
IF iDone THEN SCHEDULER STOP
```


### HEAP MARK

```
HEAP MARK
```

**Returns:** nothing; this is a statement

Remembers how many C objects are alive. Marks nest, up to 64 deep.

```
HEAP MARK
```

See also: HEAP MARKEND


### HEAP MARKEND

```
HEAP MARKEND [Expected Leaks]
```

**Parameters**

- *Expected Leaks* (Integer): optional; how many more objects may be alive than at HEAP MARK, default 0

**Returns:** nothing; this is a statement

Compares the number of live C objects with the matching HEAP MARK and panics with category ALLOC if the difference is not the expected one. The reason number is the difference.

```
HEAP MARK
DIM s AS CStack = NEWL CStack()
DELETE s
HEAP MARKEND
```
