# kalkülBASIC Runtime Notes

What a compiled program does when it runs: how it stops, what its messages
mean, which error codes exist, and how memory is handled. The runtime is
`src/kbrt/kbrt.c`; kbc compiles it into every program.

## Exit codes

| Code | Meaning |
|---|---|
| 0 | the program ran to its end, or executed `END` |
| n | `END n` |
| 2 | a leave reached the top of the program without a TRAP |
| 3 | a panic |

## Messages

A panic prints its category, its reason number and, for panics raised by the
runtime, a short explanation, followed by the source line of the statement
that was running:

```
Panic KB-ARRAY 1: index 10 outside 0..9
  at game.kb line 42
```

An untrapped leave prints the error code and the line of the LEAVE (or of the
statement whose command left):

```
Leave KErrNotFound (-1) was not trapped
  at notes.kb line 7
```

Both go to standard error, after the terminal has been put back in order
(colours reset, cursor shown, keyboard mode restored). Programs built with
`kbc -nolines` do not track lines and leave out the second line.

## Panic categories

Panics raised with `PANIC` and `ASSERT` use the category and reason the
program gives. `ASSERT` without a category uses `KB-ASSERT`, with the line
number as the reason. The runtime's own panics are:

| Category | Reason | Cause |
|---|---|---|
| KB-ARITH | 1 | INTEGER overflow in `+ - *`, unary minus, or ABS |
| | 2 | INTEGER division or MOD by zero |
| | 3 | INT, FIX or CINT of a REAL too large for an INTEGER |
| | 4 | SQR of a negative number, LOG of zero or less |
| KB-ARRAY | 1 | index outside the array |
| | 2 | negative array size |
| | 3 | REDIM PRESERVE on more than one dimension |
| | 4 | using an array that has no elements yet (`DIM a()` before REDIM) |
| | 5 | wrong number of indexes for the array |
| | 6 | UBOUND of a dimension the array does not have |
| KB-BITS | 1 | bit selection outside the value |
| KB-DESC | 1 | text longer than a TBUF(n) can hold; the message is "max length (n) exceeded (m)" |
| KB-CBASE | 1 | POP or POPANDDESTROY with nothing pushed since the enclosing TRAP |
| | 2 | a routine or TRAP body ended with the cleanup stack deeper or shallower than it started |
| | 3 | an object used after DELETE |
| | 4 | NOTHING used as an object |
| | 5 | an object deleted twice |
| | 6 | an LC function returned without its result on top of the cleanup stack |
| | 7 | an object has no method of that name (an interface call on the wrong object) |
| | 9 | HEAP MARK nested more than 64 deep, or HEAP MARKEND without HEAP MARK |
| KB-PLAN | 1 | a plan ended without assigning one of its results |
| | 2 | THE found no matching element |
| | 3 | THE found more than one matching element |
| KB-SCHED | 1 | stray signal: a request completed for an object that is not active |
| | 2 | RunL left and RunError did not return KErrNone (or there is no RunError) |
| | 3 | the scheduler has nothing to wait for |
| | 4 | an active object was deleted while active |
| | 5 | SetActive() on an object that is already active |
| | 6 | an active object method used on an object that is not one |
| | 7 | a request issued while another is outstanding |
| | 8 | SCHEDULER START nested more than 31 deep |
| | 9 | SCHEDULER STOP while no scheduler is running |
| KB-FILE | 1 | file number not open |
| | 2 | file number outside 1 to 64 |
| | 3 | READ STRING on a file open for writing, or WRITE STRING on one open for reading |
| KB-MEM | 1 | memblock does not exist |
| | 2 | position outside the memblock |
| | 3 | memblock number outside 1 to 1024 |
| | 4 | bit width outside 1 to 64 |
| | 9 | out of memory (for strings, arrays and objects) |
| KB-ARG | 1 | CHR of a value that is not a character |
| | 2 | RND with a negative range |
| ALLOC | n | n C objects left alive: at HEAP MARKEND, or when the program ended |

## System error codes

The leave codes below are the system-wide error codes. All are predefined
constants, and `ERRTEXT` returns their names. A program may leave with any
other number too.

| Code | Name | Code | Name |
|---|---|---|---|
| 0 | KErrNone | -25 | KErrEof |
| -1 | KErrNotFound | -26 | KErrDiskFull |
| -2 | KErrGeneral | -27 | KErrBadDriver |
| -3 | KErrCancel | -28 | KErrBadName |
| -4 | KErrNoMemory | -29 | KErrCommsLineFail |
| -5 | KErrNotSupported | -30 | KErrCommsFrame |
| -6 | KErrArgument | -31 | KErrCommsOverrun |
| -7 | KErrTotalLossOfPrecision | -32 | KErrCommsParity |
| -8 | KErrBadHandle | -33 | KErrTimedOut |
| -9 | KErrOverflow | -34 | KErrCouldNotConnect |
| -10 | KErrUnderflow | -35 | KErrCouldNotDisconnect |
| -11 | KErrAlreadyExists | -36 | KErrDisconnected |
| -12 | KErrPathNotFound | -37 | KErrBadLibraryEntryPoint |
| -13 | KErrDied | -38 | KErrBadDescriptor |
| -14 | KErrInUse | -39 | KErrAbort |
| -15 | KErrServerTerminated | -40 | KErrTooBig |
| -16 | KErrServerBusy | -41 | KErrDivideByZero |
| -17 | KErrCompletion | -42 | KErrBadPower |
| -18 | KErrNotReady | -43 | KErrDirFull |
| -19 | KErrUnknown | -44 | KErrHardwareNotAvailable |
| -20 | KErrCorrupt | -45 | KErrSessionClosed |
| -21 | KErrAccessDenied | -46 | KErrPermissionDenied |
| -22 | KErrLocked | -47 | KErrExtensionNotSupported |
| -23 | KErrWrite | -48 | KErrCommsBreak |
| -24 | KErrDisMounted | | |

`KRequestPending` (-2147483647) is the value of `iStatus` while a request is
outstanding.

The runtime itself leaves with these codes:

| Code | When |
|---|---|
| KErrNotFound | opening or deleting a file that does not exist |
| KErrAccessDenied | the system refuses access to a file |
| KErrAlreadyExists | OPEN TO WRITE on an existing file; MAKE MEMBLOCK on a number in use |
| KErrInUse | opening a file number that is already open |
| KErrDiskFull | no space when opening a file |
| KErrEof | READ STRING with nothing left to read |
| KErrWrite | WRITE STRING failed |
| KErrArgument | PARSEINTL or PARSEREALL of text that is not a number; MAKE MEMBLOCK with a size below 1 |
| KErrOverflow | PARSEINTL of a number too big for an INTEGER |
| KErrNoMemory | MAKE MEMBLOCK could not get the memory |
| KErrGeneral | any other file error |

## Memory

Strings, arrays and objects live on the heap and are reference counted, which
the program never sees: there is nothing to free by hand except C objects.

* **Strings** cannot be changed in place; every operation makes a new string.
* **Arrays and records** behave as values. Assignment copies them, including
  the strings and arrays inside them.
* **C objects** must be deleted with DELETE. A deleted object leaves a small
  marker behind until the last reference to it is gone, which is how the use
  of a deleted object is detected. Objects that are never deleted are counted
  and reported (ALLOC).
* **R handles** go away with their last reference; Close() is where they
  release whatever they stand for.

Temporary values made while evaluating a statement are released at the end of
the statement. A leave releases the temporaries of the statements it
interrupts and cleans up the cleanup stack down to the TRAP. It does not run
the rest of the unwound routines, so strings and references held only in their
local variables are not given back; the amount is small and bounded by the
number of leaves, but a program that leaves millions of times in a loop will
grow.

## Text input and output

Output is buffered and flushed before the program waits for input, sleeps,
waits for a key or ends. `PRINT` writes UTF-8 as it is. On Windows the program
sets the console to UTF-8 and switches on its terminal escape codes, which the
colour and cursor commands use.

`INPUT` reads a whole line for each variable. Keyboard commands (`INKEY`,
`WAIT KEY`, `RequestKey`) put the terminal into a mode without line editing or
echo while the program runs, and restore it at the end, even after a panic.
When standard input is not a terminal they read from it as it is.

## The random number generator

`RND` uses xorshift64*, so the same seed gives the same numbers on every
platform and with every C compiler. Without `RANDOMIZE` the seed is fixed.
