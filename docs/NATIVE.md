# NATIVE.md — a Forth that compiles to native code

Iteration 608 (N0). The user's idea, after the ForthHub announcement:
a Forth design, most likely different from CV8, that compiles into
machine code close to what gcc makes of dash - small words inlined,
bigger words as native functions. dash is the yardstick, not the
target: the question is how close a Forth compiler can come to an
optimizing C compiler's code for the same work.

This document is the design. OPTIMIZATIONS.md S7 ("Native code") points
here.

**Decided (A33, Iteration 609):**

- **Beside CV8, never instead of it.** "cv8 stays as is. We may improve
  it but we are definitely not replacing it." CV8 and the C engine stay
  for every machine.
- **x86-64 only** - an experiment.
- **Speed first, size watched.** The code may grow, but every growth is
  measured, weighed against the speed it buys, and discussed before it
  stays: "+50% in code size and +5% performance probably not worth it."
  Each milestone reports both.
- **The exit targets** (section 5): Forth benchmarks within 3 times of C
  at N2, scripts within 5 times of dash at N3.
- **One source.** Both back ends run the same shell sources and all the
  tests.

## 1. Where things stand

CV8 is a bytecode: one-byte opcodes for 64 primitives, calls by offset
in two or three bytes, interpreted by an engine - relfasm64 (15,768
bytes, assembled by relf itself) or the portable C engine. Both
dispatch at the CPU's rate for one indirect jump after another, about
0.8 ns a dispatch (OPTIMIZATIONS S8): better handler code cannot help.

What that costs, measured (fury; the articles' numbers):

- Forth benchmarks (bench/langs): RelF on its own engine is about 16-17
  times slower than C and Go, 1.2 times slower than gforth 0.7.3, 1.75
  times slower than gforth-fast.
- Shell scripts (tools/bench-vm.py): relfsh is 29-42 times slower than
  dash.

A13 accepted that gap for CV8: no more opcodes or fusions, CV8 stays as
simple as it is. This design does not change CV8. It adds a second way
to compile the same Forth.

What S7 already knew: copying primitives' native code end to end, with
no optimization, was worth about 3% in gforth on these benchmarks. The
gain is not in being native; it is in compiling well - the stack in
registers, inlining, constants folded. So this is an optimizing
compiler, or it is not worth building.

## 2. The yardstick: dash's machine code

dash 0.5.12 built with -Os and symbols (Iteration 608, this container):
268 functions, 56,261 bytes of machine code; its text segment, with
tables and strings, 91,686 bytes; libc on top. By module, code and
data: parser 9.4 KB, jobs 8.2, expand 7.8, eval 6.4, exec 4.6, var 3.7,
options 3.5, miscbltin 3.0, output 2.3, arith 2.1, redir 2.1, trap 2.0,
input 2.0, main 1.6.

relfsh's shell image, for comparison: 125,308 bytes - code 75,324,
headers about 28 KB (kept: the user's decision, 608), data about 21 KB.
By source file: shell.4 69 KB, tree.4 35 KB, edit.4 7 KB, the Forth
extensions about 4 KB, the kernel about 9.5 KB.

The yardstick is used two ways (section 6): whole workloads against
dash, and function against function - a hot dash function and the
relfsh word that does the same job, compiled by this compiler, side by
side: instructions, bytes, time on the same input.

## 3. The design

### 3.1 Words are native functions

A colon definition compiles to a native function. The Forth return
stack is the machine stack: a call is `call rel32`, `EXIT` is `ret`.
x86-64's calls are encoded relative to the call site, and data is
reached rip-relative, so the code is position-independent - "Relative
Forth" keeps its meaning, and the image needs no relocation.

Registers (a first assignment, to be confirmed in N1):

| register | holds |
|---|---|
| `rsp` | the return stack (the machine stack) |
| `rbp` | the data stack pointer |
| `rbx` | the top of the data stack, cached |
| `r14`, `r15` | the innermost DO loop's index and limit |
| the rest | the compiler's to allocate, within a word |

There is no C ABI to honour: the engine's system calls are its own, as
relfasm64's are.

### 3.2 The stack in registers

The compiler keeps a model of the data stack while it compiles a run
of code with no branch into it: which items are in registers, which are
constants, which are still in memory. `DUP @ 1+ SWAP !` becomes register
moves and two memory operations, with no stack traffic at all. At a
call, a branch or a label the model is written back to a fixed state -
the top in `rbx`, the rest in memory - so code on both sides agrees.
This is where most of the speed is, as in VFX Forth and iForth.

### 3.3 Inlining, folding, fusing

- A word whose code is small - a threshold in bytes, about 16 to start
  - with no control flow of its own is inlined at each use; `INLINE`
  and `NOINLINE` override. Recursion and DEFER are never inlined.
- Constants fold: `3 CELLS +` is one `add`.
- A literal becomes an instruction's operand: `5 +` is `add rbx, 5`.
- A comparison followed by `IF`, `WHILE` or `UNTIL` is one compare and a
  conditional jump.

Bigger words stay calls, which keeps the code small: inlining only
tiny words is the lever on size (section 4).

### 3.4 Control flow and the rest of Forth

`IF ELSE THEN`, `BEGIN UNTIL WHILE REPEAT AGAIN`: native jumps. `DO
LOOP`: index and limit in `r14`/`r15`, saved on the machine stack around
a nested loop or a call that needs them. `CATCH`/`THROW`: a frame on the
machine stack with `rsp`, `rbp` and the previous handler, as the kernel's
CATCH keeps them now. `CREATE`, `VARIABLE`, `HERE`, `ALLOT`: data in the
dictionary as now, reached rip-relative.

### 3.5 Compiling at run time

The `forth` builtin defines words while the shell runs, so the compiler
is resident, as now, and writes native code into the dictionary. The
dictionary is mapped readable, writable and executable to start; a W^X
discipline - writing and executing separated - can follow if it is
wanted.

### 3.6 Errors and safety carry over

Everything 582-606 established for CV8 must hold for native code, and
tools/forthfuzz.py and tools/intrfuzz.py check it:

- guard pages below the data stack and the machine stack, and traps -
  a bad address, a zero divisor, a guard - become THROWs (A26), the
  signal handler resuming at the innermost CATCH;
- a forth command's own stack base and the gap below the executor's
  cells (589, 595, 602);
- ^C thrown into Forth from the start, nothing lost in the switch (606).

### 3.7 The image and the engine

The image holds native code; its header names the back end, so a CV8
engine refuses a native image and the other way round. The "engine"
becomes a loader, the system-call layer and the trap handler - most of
relfasm64 without its interpreter. The shell's source stays the same
for both back ends: anything in it that depends on CV8 - the `!XT`
offsets, for one - goes behind a word both back ends define.

### 3.8 Built by relf, then by itself

The native compiler is written in Forth (new files, forth/native*.4),
emitting through forth/asm64.4 - the assembler that already builds
relfasm64, held to GNU as on 456 instruction shapes and random
instructions. It first runs on the CV8 system and compiles a native
image; then the native image compiles itself, and the two builds must be
byte for byte the same - the discipline the kernel's builds already
keep.

## 4. What to expect

From compilers built this way: VFX Forth and iForth come within about
one to two times of C on benchmarks; simpler native compilers that
inline - SwiftForth, SP-Forth - within about two to four. For relf's
Forth benchmarks, a reasonable aim is within 2-3 times of C, against
16-17 now. For scripts, the shell's own algorithms then matter as much
as the code: name hashing, variable lookup, string comparison
(OPTIMIZATIONS S9, S10) - perhaps within a few times of dash, against
29-42 now.

Size: x86-64's calls are 5 bytes against CV8's 2-3, and inlined code is
bigger than one-byte opcodes. The 75 KB of code may grow toward 150 KB;
headers and data do not change. The C engine and CV8 stay for every
other machine.

## 5. Milestones

Each is an iteration or several, with what must be true at its end.

- **N0** (608): this document; the decisions as Q33, answered at 609
  (A33).
- **N1a, the pipeline** (610, done): forth/native.4, the code
  generator, and forth/native-n1a.4, an ELF file of its own with a small
  program - `N: SQUARE DUP * N;`, a recursive `U.` with `/MOD` and `IF`,
  a `MAIN` - that prints 169. `make native-n1a`; tests/verify's
  native:n1a row. The listing is what N1 is - each primitive its fixed
  sequence, `6 7 +` two pushes and an add - and what N2 is for: that is
  one `mov rbx, 13`.
- **N1b-1, the computational core** (611, done): CV8's primitives that
  compute - stack, arithmetic, comparisons, shifts, UM* UM/MOD D+,
  memory, the return stack, DO ?DO LOOP +LOOP I J LEAVE UNLOOP, EXECUTE -
  as fixed native sequences, and the string primitives (MOVE FILL
  COMPARE SCAN CSTRLEN TYPE) as NCODE routines, called. tests/native/
  prims.4, written once in a T: dialect, is compiled by CV8 and by
  native.4; the two print the same, byte for byte - tests/verify's
  native:prims row.
- **N1b-2, what the kernel calls** (612, done): SP@ SP! RP@ RP! and @XT,
  inlined; forth/native-rt.4, the runtime's routines - the string
  primitives, and READ WRITE POLL OPEN-FILE CLOSE-FILE REPOSITION-FILE
  FILE-POSITION SYS-EXIT BYE as raw system calls, with CV8's results
  (ior 200, fid -1). prims.4 grew to 45 lines - an SP@/SP! round trip,
  RP! unwinding a word's pushes, !XT/@XT through EXECUTE, the Makefile
  read back with a seek - and prints the same in both. CV8's locals
  are used by neither the kernel nor the shell; the operating system's
  other primitives - processes, signals, the terminal, directories,
  the environment, the heap - are the shell's, and come with N1d.
- **N1, plain native code.** Primitives inlined as fixed instruction
  sequences, words as native functions, the top of the stack in `rbx`,
  no optimizer. Exit: the CORE tests pass, both cell widths' kernels
  still build on CV8, bench/langs measured - what native calls alone
  buy.
- **N2, the optimizer.** The stack model, inlining, folding, fused
  compare-and-branch. Exit: bench/langs against C, gforth-fast and N1;
  the code of a few chosen words read against dash's.
- **N3, the shell, native.** Exit: the shell suite, the pty suite, both
  fuzzers, the comparison with bash - all as on CV8; scripts against
  dash in tools/bench-vm.py; the function-against-function table.
- **N4, built by itself.** Exit: the native image built by the
  CV8-hosted compiler and by itself, byte for byte the same; in
  tests/verify. **Reached at 670:** forth/native-kernel.4 run by the
  native kernel instead of CV8 writes the same native-kernel, byte for
  byte, and the same map - in 0.12 s, where CV8 takes 0.68.
  tools/native-self-build.sh does it; verify's native:self-built row
  says same. The host's own words share names with the target's - 598
  "Redefining" lines that CV8, which has none of kernel-native.4, never
  prints - and change nothing in the output.

## 6. How it is measured

- bench/langs (Forth: fib, sieve and the rest) - against C, Go, gforth,
  gforth-fast, and CV8.
- tools/bench-vm.py (scripts) - against dash, bash, busybox ash.
- Function against function: dash's lexer (readtoken1 and its syntax
  tables), variable lookup (lookupvar), its allocator (stalloc) and the
  relfsh words that do those jobs - instructions and bytes from the two
  listings, time on the same input.
- tools/image-audit.py, extended for native code: bytes per word, how
  much was inlined.

## 7. Costs and risks

- A third engine to keep green on every change, and a compiler far more
  complex than cross.4 - the opposite of A13's minimalism, by design and
  beside it, not instead of it.
- Debugging generated machine code: SEE has to become a disassembler,
  or the compiler has to explain itself.
- x86-64 only: ARM, for rage, needs an ARMv7 assembler in Forth first.
- The time: N1 alone is several iterations; N2 is the hard part.

## 8. N1c: the kernel, mapped (Iteration 613)

What in forth/kernel.4 depends on CV8's encoding - so what the native
kernel needs written again, and what it takes as it is. A script split
kernel.4 into its definitions and flagged each whose body uses CV8's
encoding words (OP, and the opcodes, the literal and branch forms, the
peephole, DOVAR and DODOES, @XT and START, the call's encoding).

**180 colon definitions; 40 flagged; 140 untouched.** Beside them, 123
primitive declarations: 103 PRIMITIVE lines and 20 OPCODE lines. The 40
fall into five groups:

| group | words | for the native kernel |
|---|---|---|
| A. the cell's width as a token | CELL- J FIND ALIGN | `CELLBYTES-TOK` is cross.4's way of building both widths from one source; natively it is 8 - the source unchanged |
| B. xts as offsets from START | !XT DOES-FETCH? (POSTPONE) POSTPONE (;CODE) COMPILE-ONLY-XT CO? RELOCATE-WORDLIST | the native image keeps START and the offsets (N1b's @XT already does): unchanged, or close |
| C. the compiler proper | NO-PEEP LIT, EXIT, CALL, PEEP-IMM PEEP-VAR COMPILE, CREATE >MARK >RESOLVE BACK, BEGIN UNTIL AGAIN IF THEN ELSE REPEAT DO LEAVE-LINK, ?DO LEAVE RESOLVE-LEAVE LOOP +LOOP RECURSE DOES> | written again: they lay down native code, at run time too - the forth builtin compiles |
| D. the primitives (123) | the PRIMITIVE and OPCODE lines | native.4's sequences and native-rt.4's routines, as dictionary words: an inline word's code copied by COMPILE, up to its `ret`; a routine called |
| E. the start | COLD (with RELOCATE-WORDLIST) | the native runtime's: stacks, guard pages, the trap handler, then the kernel |

So the native kernel is kernel.4's 140 untouched definitions, group B
nearly so, and about 30 words of group C written for native code - not a
second kernel. CREATE and DOES> take the classic native form: a created
word's code is a short fixed stub - push the address of the data that
follows it - so >BODY is the xt plus the stub's length, and DOES>
rewrites the stub's tail into a jump to the DOES> code.

**How N1c goes, then - revised at Iteration 614.** The plan above had
N1c-1 move the compiler words into a file of their own, CV8's images
unchanged to the byte. A look at the range said no: between NO-PEEP and
INTERPRET the back-end words are interleaved with common ones - STATE
[ ], CSP ?CSP ?COMP, ' ['] CHAR [CHAR], S" ." ABORT ABORT", IMMEDIATE,
.( ( \, >BODY, ?STACK. Moving the range would make the native side carry
copies of all of them; moving only the back-end words reorders kernel.4,
and CV8's images change - the bytes could no longer prove the move. So
kernel.4 is not split:

- **The native cross compiler compiles kernel.4 itself**, the one source
  (A33 e). When it meets a definition of one of the back-end words, it
  skips CV8's and compiles the native one from forth/kernel-native.4 in
  its place; a call that reaches a back-end word before its native
  definition is a forward reference, resolved when it comes - as cross.4
  resolves COLD and WARM. CV8's images are untouched by construction:
  "cv8 stays as is" (A33 a).
- **N1c-1a, the shared core** (615, done): cross.4's parts 1-3 - the
  vocabularies, the target dictionary space, creating definitions and
  their headers - moved, as they stood, into forth/cross-core.4, which
  cross.4 includes where they were. The kernels cross.4 builds are the
  same to the byte: both cell widths, built by relf and by gforth, and
  tests/verify's rebuilds and fixpoints. The target space is a buffer
  of offsets from the image's start - what position-independent native
  code wants too.
- **N1c-1b, headers over native code** (616, done): forth/native-cross.4
  - cross-core.4, asm64 pointed at its image (ORG 0, so the code is
  offsets and rel32), `NH: name ... N;` for a native definition with a
  target header, and the ELF writer: a header page, then the image at
  N-BASE, its START. forth/native-n1c.4 defines words so, publishes
  the thread table into the image, and runs a walker - itself such words
  - that decodes the backward links: it prints exactly the six names
  defined. tests/verify's native:headers row.
- **N1c-1c, kernel.4's parts 0-3, native** (618, done): native.4's
  compile-time words moved to NCTRL, searched first, and target shadows
  that lay themselves - so kernel.4's own /MOD and * win over native.4's
  templates, as the newest definition does in Forth. native-cross.4
  reads kernel.4 itself: CROSS-COMPILE runs N-CROSS; PRIMITIVE gives a
  header whose body is the template (flagged inline), a jump to the
  runtime's routine, or a stub that names itself; VARIABLE a 16-byte
  stub and its cell; `:` resolves the calls laid before it to (.") and
  (ABORT"). The first 569 lines of kernel.4, unchanged, compile;
  tests/native/kernel-cut.4 prints the same natively as on CV8's kernel -
  floored and symmetric division, */MOD, M*, FM/MOD, SM/REM, ." through a
  forward call. tests/verify's native:kernel-cut row.
- **N1c-2a, parts 0-8** (619, done): kernel.4 through part 8 - number
  output, memory, files, source input, the interpreter's helpers - 1,267
  lines, compile natively. Two things stood in the way: cross-core.4's
  40,000-byte image buffer, now 512 KB on the heap (CV8's kernels the same
  to the byte, by relf and gforth); and PRIMITIVE storing a shadow's
  second cell after laying ?DUP's template, whose forward local label
  allots a record in the host's dictionary - the cell landed after the
  record, and N-SHADOW executed what it read. The test of parts 4-8's
  words (620-621): three more faults found by it and fixed - see
  PROGRESS - and then 14 lines the same as CV8's kernel: number output
  signed, unsigned, HEX and double, pictured output, SPACES, ROLL 2OVER
  2SWAP, overlapping CMOVE and CMOVE>, NUMBER? good and bad.
- **N1c-2b, part 9 with the back end skipped** (622, done): forty
  back-end names - CV8's helpers, the compiling words, the defining
  words, every control and loop word - are skipped where kernel.4 defines
  them, an IMMEDIATE after one with them; a common word's call to one is
  a forward call; POSTPONE works at cross time - a call for an immediate
  word, else the xt and a call to the target's COMPILE, - by a third
  shadow cell, the header's name field. kernel.4 through part 9 compiles;
  six forward calls wait: COMPILE, (three), CREATE, LIT, and WARM -
  part 10's. kernel-native.4 is to define the back end and resolve them.
- **N1c-2c, the native back end** (623, done): forth/kernel-native.4,
  the target's own compiler for x86-64, in Forth that lays the bytes
  with C, - LIT, CALL, EXIT, COMPILE, (an inline primitive's body begins
  EB 01 len, a jump over its length, and is copied), the control and
  loop words with LEAVE's chain threaded through the jumps' own fields,
  : ; RECURSE, CREATE with a 24-byte body (the ret at 15, where DOES>
  puts a jump; >BODY is 24 +), CONSTANT, (;CODE) DOES> POSTPONE.
  kernel.4 through part 9 with it: only WARM, part 10's, still a forward
  call. tests/native/kernel-rc.4 lays code fragments at HERE with these
  words at run time and EXECUTEs them; the same on CV8's kernel -
  native:compiler, same.
- **N1c-3, the native kernel boots** (624, done - N1c's end): kernel.4's
  part 10 compiles as it is, COLD included - it relocates the thread heads
  and DP by START, offsets in the native image as in CV8's - and the
  build finishes as cross.4's does: the word list published into
  FORTH-WORDLIST, DP at the image's end. The start sets the data stack,
  START as its one cell, and calls COLD. forth/native-kernel.4, `make
  native-kernel`: 39,087 bytes, kernel.4 entire and no forward call
  waiting; it says "Welcome to Forth", interprets, compiles - : ; IF
  RECURSE DO LOOP LEAVE VARIABLE CREATE DOES> ." - at its own prompt.
  Hayes' CORE suite (tests/tester.fr) on it and on CV8's bare kernel:
  the same output, 2,073 lines, byte for byte. native:core, same.
- **N1c-1, the native cross compiler** (forth/native-cross.4): cross.4's
  pattern - TARGET's shadow words compile calls, TRANSIENT's compile-time
  words are native.4's - with the header and dictionary format CV8's, the
  bodies native; the skip-and-substitute; the start.
- **N1c-2, the native back end** (forth/kernel-native.4): the ~30 words
  of group C for native code, CREATE and DOES> as above.
- **N1c-3, the CORE tests,** at the native kernel's prompt, as on CV8.

## 9. N2: the code generator's rules (Iterations 625-630)

*(Until 1021: section 20 is the generator there is now. The stub, the loop's registers and the data's own region stay.)*

The decisions, each with why; the measurements behind them, and the
dead ends, are the log's entries 625-630 (docs/PROGRESS.md). Workloads:
tests/native/bench/*.4 on bare kernels, C twins in tests/native/bench/c/;
tools/native-bench.py times them (the child's CPU, medians) and checks
that every engine prints the same answer.

- **Data written never shares a 64-byte cache line with code** (626).
  A store beside code is self-modifying code to the processor - a
  machine clear, some 750 cycles: 100 million stores to a VARIABLE took
  24.9 s, 0.15 s after. A created word's data begins at the next 64-byte
  boundary after its 24-byte stub, whose mov holds the address (so
  >BODY reads it there); the first definition after data starts on a
  fresh line. Both compilers keep it; it costs some 4 KB of padding.
- **A word that only pushes a constant is pushed inline** (627): a
  CONSTANT, a VARIABLE, a CREATE no DOES> has patched, `: FIVE 5 ;` - by
  its bytes at run time (LIT-WORD?), by a mark in the shadow at cross
  time. A DOES> word has a jump where the ret was and is called.
- **A literal folds into the operation after it** (628): + - AND OR XOR
  as `op rbx,imm32`, = < > as cmp and setcc, @ and C@ as a load from
  the address. Only a literal that is the last thing laid, and only
  where no jump lands inside it (FOLD-BARRIER, set where jumps land).
- **A compare fuses with IF, WHILE, UNTIL; OVER with + - AND OR XOR**
  (629): `DUP SIZE < WHILE` is cmp and jge, no copy and no flag made;
  `OVER +` is `add rbx,[rbp]`. By recorded positions, not by bytes.
- **DO loops in registers** (630): r14 the index, r15 the limit, the
  enclosing pair saved on the return stack; LOOP is inc, cmp, jne. CATCH
  is the kernel's bracketed by routines that keep the pair, so a THROW
  out of a loop leaves the catcher's loop whole. The cross-compiled
  kernel's own loops keep their counters in memory; the two never share
  a register.

Where it stands at 630, medians of 5 (this VM; fury's numbers to come):

    workload     cv8-c   cv8-asm    native         c   native: vs cv8-asm   / c
    fib         0.059s    0.055s    0.011s    0.005s     5.14x faster   2.04x
    interp      0.680s    0.685s    0.208s         -     3.30x faster
    loop        0.574s    0.636s    0.075s    0.064s     8.51x faster   1.17x
    mem         0.037s    0.237s    0.073s         -     3.23x faster
    sieve       0.908s    0.886s    0.102s    0.034s     8.69x faster   2.97x

The three workloads with a C twin are within A33's three times C. The
native kernel: 51,226 bytes - a 4,096-byte ELF header page and a 47,130
byte image.

## 10. N2: the native shell - the operating system's primitives (Iteration 633)

kernel.4 declares 122 primitives; the native kernel has code for 64 -
native.4's templates and native-rt.4's routines - and stubs for 58. The
shell's sources (safety.4, pool.4, shadow.4, save-system.4, shell.4,
edit.4, tree.4) name 43 of the stubs: processes (FORK EXECVE WAITPID
WAIT-NOHANG WAIT-JOB GETPID GETPPID SETPGID TCSETPGRP KILL), descriptors
and files (PIPE DUP2 DUP-FROM FILE-SIZE FILE-KIND FILE-MODE ACCESS UMASK
OPEN-DIR READ-DIR CLOSE-DIR CHDIR GETCWD ISATTY), the environment
(GETENV SETENV UNSETENV ENV-AT SYS-ARGC SYS-ARG GETPWHOME), memory
(ALLOCATE FREE RESIZE), signals (SIGNAL-ACTION SIGNALS-PENDING TRAP-XT!),
the terminal (TERM-RAW TERM-RESTORE), time and limits (LOCAL-TIME
CPU-TIMES GETRLIMIT SETRLIMIT). The other 15 are CV8's own mechanisms
(LIT, BRANCH, (DO)...) or primitives the shell does not name.

**One source for them, as for the kernel.** engine/relfasm64.4, the
assembly engine, implements every one as raw system calls in asm64 - the
assembler the native back end uses - and its conventions are the native
ones renamed: its top of stack in r12 where native has rbx, its data
stack pointer r13 (at the second item) where native has rbp, `NEXT,`
where a native routine returns. So the native routines are not written
again: a generator takes each handler's text from relfasm64.4 and emits
an NCODE routine, the registers renamed, PUSHT a native push, NEXT, a
ret - and a fix to a handler reaches both engines (A33 e's principle,
for the primitives). The handlers that keep to their arguments, the
system call and the result go across this way: most of the list.

Those tied to the asm engine's own machinery need native designs:
- **signals and traps** (SIGNAL-ACTION SIGNALS-PENDING TRAP-XT!) - the
  asm engine's handlers set flags and throw into the VM's state, its ip
  (r14) and return stack (r15); native code's return stack is rsp, and
  r14 r15 are its loop registers;
- **the environment** (GETENV SETENV UNSETENV ENV-AT, SYS-ARGC SYS-ARG) -
  from the process's start, which the native start must capture as the
  asm engine's does;
- **memory** (ALLOCATE FREE RESIZE) and the data areas handlers use
  (scratch, the terminal's saved state) - in the native image's free
  memory, off code's cache lines (section 9);
- **EXECVE** and the rest that build argument vectors from the stack.

Then the shell's Forth compiled by the native cross compiler, as kernel.4
was - it names nothing of CV8's encoding - and the shell's suites run on
the native shell, as on both CV8 engines.

**Where it stands (635).** tools/gen-native-os.py ports 42 of the 43:
each handler with its closure - the engine's subroutines it calls,
thirteen of them (the heap allocator and its lazy reservation, the
environment's, the passwd reader, CPU time, a terminal copy), as
labelled code, and the constants it names, its data chain re-rooted
(BSS_BASE is N-RTDATA, 64 KB below the data stack). The native start
captures what the engine's start does - argc, argv, envp, argbase 1 (no
image file), no raw terminal. A label the code uses as an address - in
[ ], or an immediate - becomes `label ORG @ - N-START @ +`, as 616's
OPEN-FILE. Left: SIGNAL-ACTION, whose trap handler is the asm engine's
VM's - the one native design to make. tests/native/kernel-os.4: native,
CV8's asm engine and CV8's C engine print the same.

**All 43 (636).** SIGNAL-ACTION came last: the asm engine's handler,
generated, with its sig_catch and sig_restorer, and one piece written
natively - forth/native-sig.4, which the generator inlines after the
allocator's code: int_throw, action 4's handler (^C into Forth), as the
engine's - no trap word registered, or the signal inside the allocator
(alloc_block to alloc_end): SIGINT's flag only, so a throw never leaves
the heap half updated; else the saved rip becomes trap_entry and the
saved rax -28, and trap_entry pushes the code and goes to the trap word.
The engine resumes its VM in the trap word; native code goes there.
tests/native/kernel-sig.4 - the throw route through a CATCH, a caught
signal taken once, SIGSEGV refused: the three engines the same.


## 11. N2's result, and N3 (Iterations 641-642)

**N2's shell is complete (641).** relfsh-native passes every suite CV8's
shells pass - the main shell suite, the differential suite, run-forth-
errors, the pseudo-terminal suite, mrsh, posix, forthfuzz, intrfuzz -
from the one source: kernel.4 and the shell's Forth unchanged, the back
end kernel-native.4's, the operating system's primitives the asm
engine's handlers (tools/gen-native-os.py), and four short files written
natively: native-sig.4, native-locals.4, save-system-native.4, the start
in native-kernel.4. tests/verify runs every suite on it.

**What it was for (642).** tools/bench-vm.py, SCALE=10, 3 rounds, this
VM - time relative to dash, the median and its 95% interval:

    config         loop                 fn                   str                  arith                start
    dash           26.0ms               12.1ms               13.5ms               14.7ms               31.5ms
    cv8-asm        38.830 [38.70-39.88] 45.616 [40.66-48.02] 38.277 [36.67-39.81] 55.610 [47.00-56.02] 0.670 [0.665-0.670]
    cv8-c          41.751 [39.81-42.14] 46.435 [41.43-52.24] 40.114 [38.49-41.77] 55.689 [50.67-56.09] 1.152 [1.075-1.167]
    native          4.499 [4.49-4.54]    5.182 [4.82-5.59]    4.488 [4.48-4.58]    6.318 [5.97-6.43]   0.744 [0.675-0.764]

The native shell is 8.5 to 8.8 times CV8's on every shell workload, the
same shell's source; to dash, 4.5 to 6.3 times its time, where CV8 is 38
to 56. A33's exit target for N3, five times dash: loop and str are in
it, fn just over (5.2), arith over (6.3). It starts faster than dash
(0.74), a little slower than CV8's asm engine - its file is 3.9 times
larger. To be confirmed on fury (tools/bench-report.sh has the native
shell since 642), with more rounds; this VM drifted within sessions.

**N3: from here.** fn and arith are the shell's interpreter: variable
lookup, function calls, arithmetic expansion - the shell's Forth, which
the native compiler compiles at the native kernel's prompt. Its levers,
each to be measured alone against this table: inlining small colon
words; keeping the stack's second cell in a register; and what a
profile of fn and arith shows - nothing is to be guessed (section 9).

Done since, each chosen by the profile and an A/B against the build
before it (PROGRESS.md has each): CSTRLEN and SCAN without repne scasb
(644); a VARIABLE's stores folded (645); small words inlined (646), with
internal jumps too (651); COMPARE's tail and short MOVEs as byte loops
(647); SIGNALS-PENDING eight flags at a time (648); an assignment's
environment search once (650); CSTRLEN's short strings in one load
(652); the locals' saves and restores inline, a run as one group (655); a
compare of two cells, or of one with 0, fused with its branch (661); a
VARIABLE's fetch folded into the operation after it (662); S" laid
inline, its string jumped over and its address by a rip-relative lea -
(S")'s return, to the byte after the string, missed the predictor every
time (666: 4-10 % faster here, the shell 2 % bigger). COMPILE, knows
an inlinable body by its first bytes, EB 01 and a length - so no other
code may begin a body with jmp +1 (666 did, for a one-byte string).
Built and reverted: SCAN's one-load path (654).

The profile at 655 (tools/native-prof.py, this VM, the workloads x100) -
shares are ceilings, not prizes (prompts/10): MOVE 3.2-5.3 %, CSTRLEN
3.4-5.1, FIND-SHVAR-SCAN 3.0-5.3, (S") 2.9-3.8 (fn's 3.8), AE-SKIP-WS
5.0 of arith, SCAN 2.6-3.2; (L-SAVE) and (L-RESTORE) are gone. On fury,
the reference (658, the pack's profile at 657, 279-476 samples a
workload): FIND-SHVAR-SCAN 9.0-9.6 % of str and arith - twice its share
here - then EXPAND-WORDS, DEFER, MOVE, CSTRLEN and SCAN, 2.5-4.9 %.

The scan priced (660, done twice, A/B here): native loop 5.5 %, fn 4.7
%, arith 14.5 %; asm 3-6 %. Walking its entries - no slot computed, no
call - left its time where it was. tools/native-prof.py's
NATIVE_PROF_WORD lists a word's instructions with the samples on each:
the time is in reloading VARIABLEs stored the iteration before, and in
compares of two stack cells that make a flag with setcc and neg and then
test it (629 fused only a compare with a literal). The compiler's, then,
everywhere: the next levers are such a compare fused with its branch,
and the stack's second cell in a register.

The first is done (661): = < > U< <> 0= 0< before IF, WHILE or UNTIL
lay cmp or test, two pops by mov and lea, and the jump - 5 instructions
where there were 11. A/B against 660 here: str 0.955, arith 0.953,
realistic 0.960, loop 0.990, fn 0.995; the shell 2 % smaller (536,392
bytes). The second is next.

Priced at 662 with the work it would remove: one more push-and-pop round
trip at every pushing primitive copied - 2,570 sites - cost 11-15 % on
every workload. What pushes most, counted in one instrumented build: a
VARIABLE's fetch, 3,185 of 10,951 compiled pushes, its pushed cell read
back at once by + < - OR = AND > or >R at 831 places. Those now take
[X] as their operand (662): A/B against 661, loop 0.966, fn 0.970,
realistic 0.977, str and arith within 2 %; the shell 522,504 bytes. The
rest of the traffic is the stack model's (3.2), not yet built.

### 11.1 Measured on fury

tools/bench-report.sh on fury (AMD Ryzen 7 PRO 8840HS, governor
powersave), SCALE=25, 7 rounds - CPU time as a ratio to dash's, the
median; arith's 95% interval beside it. The reports are in
bench/reports/ - 648's and 649's too since 658, from fury's first pack,
and their rows, passed on in a message before, match them:

| | loop | fn | str | arith | realistic | start |
|---|---:|---:|---:|---:|---:|---:|
| relfsh, native, 648 (70c2d65) | 4.08 | 4.57 | 3.82 | 5.72 | 5.38 | 0.94 |
| relfsh, native, 649 (the same binary) | 4.17 | 4.59 | 3.88 | 5.79 | 5.18 | 1.00 |
| relfsh, native, 652 (87a5157) | 3.80 | 4.56 | 3.49 | 4.93 [4.81-5.14] | 4.76 | 0.94 |
| relfsh, native, 657 (8ad19f8) | 3.58 | 4.21 | 3.18 | 4.87 [4.59-5.08] | 4.36 | 0.98 |
| relfsh, native, 662 (0ee4740) | 3.34 | 3.74 | 2.99 | 4.30 [4.23-4.45] | 4.20 | 0.90 |
| relfsh, native, 664 (the same code) | 3.22 | 3.91 | 2.98 | 4.48 [4.23-4.54] | 4.01 | 0.92 |
| relfsh, native, 666 (7350a38) | 3.05 | 3.55 | 3.00 | 4.25 [4.14-4.38] | 3.98 | 0.95 |
| relfsh, native, 672 (bacbf45) | 3.01 | 3.51 | 2.82 | 4.15 [4.09-4.23] | 3.91 | 0.80 |
| relfsh, native, 676 (7e8c745) | 2.88 | 3.50 | 2.89 | 3.67 [3.39-3.93] | 3.83 | 0.83 |
| relfsh, native, 691 (c6aaf26) | 2.84 | 3.41 | 2.79 | 3.67 | 3.79 | 0.80 |
| relfsh, native, 702 (1bb2428) | 2.95 | 3.25 | 2.88 | 3.83 [3.66-3.90] | 3.96 | 0.85 |
| relfsh, native, 707 (6e0a543) | 2.84 | 3.27 | 2.83 | 3.69 [3.59-3.75] | 3.89 | 0.82 |
| relfsh, native, 714 (73969a7) | 2.82 | 3.19 | 2.74 | 3.75 | 3.76 | 0.83 |
| relfsh, asm engine, 648 | 31.7 | 34.0 | 29.2 | 40.3 | 41.0 | 0.91 |
| relfsh, asm engine, 652 | 29.3 | 37.9 | 29.9 | 42.1 | 42.1 | 1.01 |
| relfsh, asm engine, 657 | 29.4 | 36.6 | 28.6 | 40.3 | 40.2 | 1.10 |
| relfsh, asm engine, 662 | 30.1 | 35.5 | 30.1 | 39.7 | 41.5 | 0.96 |
| relfsh, asm engine, 672 | 29.3 | 36.6 | 30.2 | 38.7 | 41.9 | 0.86 |
| relfsh, asm engine, 676 | 27.8 | 34.6 | 30.0 | 35.1 | 41.6 | 1.01 |

**After 652, N3's five times dash holds on every workload by the
median** - arith only just: its interval reaches 5.14. The rows for 648
and 649 are one binary measured twice: 2 to 4 % is fury's own noise
between runs. From 649 to 652 fury gave loop 0.91, fn 0.99, str 0.90,
arith 0.85, realistic 0.92; 650-652's A/B ratios on the Intel VM,
compounded, say arith 0.87-0.91 and realistic 0.85-0.91 (the range is
650's, with 19 or 80 environment variables) - a step's A/B chooses the
change, and the report is the claim (649). About 8 times faster than
the asm engine throughout.

**After 655's locals (657's run, 658).** Against 652: loop 0.94, fn
0.92, str 0.91, arith 0.99, realistic 0.92 - five times dash still on
every workload, arith's interval now reaching 5.08. Decomposed: dash's
own medians moved between the two runs, realistic's by 9 % (26.7 to
29.1 ms, the range of its four runs since 648), and the native's times -
ratio times dash's - by 0 to -6 %: fn -6, loop -4, str -3, arith -3,
realistic 0. The paired ratio is the method; but realistic's 0.92 is
mostly dash's run, and fn's gain is the one both measures show.

**After 661 and 662 (662's run, 663).** Against 657: loop 0.94, fn 0.89,
str 0.94, arith 0.88, realistic 0.97 - and here both measures agree: the
native's own times, ratio times dash's, moved by 0.92, 0.93, 0.91, 0.90,
0.89, dash's medians by -8 to +4 %. Fury gained 7-11 % where the VM's A/B
of the two, multiplied, said 4-6.5 %. Every workload now inside 4.3 times
dash, arith's interval to 4.45: N3's five times holds with a margin.
664's run is 662's code again (665): -4 to +4 % on each workload - fury's
noise between two runs, as 648 and 649 showed. A difference smaller than
that, between two of its reports, is not a claim.
666's S" inline, against 664 (667): loop 0.95, fn 0.91, str 1.01, arith
0.95, realistic 0.99; the native's own implied times 0.95, 0.91, 0.96,
0.97, 0.95. fn's 9 % is past the noise; the rest are at its edge, where
the VM's A/B said 4-10 %.
672's run (673), with 669's folds and 672's data region since 666: the
ratios 0.99, 0.99, 0.94, 0.98, 0.98, the implied times 0.99-1.06 - inside
fury's noise, where the VM's A/B said 3-5 % together; no claim. Start-up
0.95 -> 0.80: the smaller image starts faster. Memory there: idle 352 kB
resident (488 at 666), 64 kB written (344). The language benchmarks:
native 0.14 of the asm engine's time (0.17), the loop 48 -> 8 ms - 669's
I + fold.
676's CTABLE-FIND (677): native arith 0.88 against 672's run, its implied
time 0.87 - past the noise; loop 0.96 and 0.93; fn, str and realistic
inside it. And the asm engine's shell, CV8's own, which no native change
had moved: loop 0.95, fn 0.94, arith 0.91 - implied 0.92, 0.88, 0.89 - the
first fury figures in a while to speed up the shell people run.

**Memory.** tools/mem-profile.py, idle: on fury after 652, 484 kB
resident, 412 of it the executable; here, the same binary (539,724
bytes), 592 and 528 - all of the image mapped. This section said after
649 that COLD writes every page; it does not. kernel.4's COLD relocates
only DP and the word lists' thread heads. smaps splits the executable's
528 kB here into 324 kB written (Private_Dirty) and 204 kB only read
(Private_Clean) - private in smaps only because no other process maps
the file: page cache, shared by a second shell. What writes the 324 kB
is the data: a VARIABLE's or CREATE's cell sits on the code's next
64-byte line (626), so the data is spread through the code, and each
cell written at start dirties its page. tools/native-written.py
(Iteration 653): 74 of the image's 132 pages differ from the file once a
shell has started, holding 210 words' data - 23 of those pages for one
word alone (R0 S0 START on one, DP HLD SRC on another, ARGC ARGV on a
third). Fury maps fewer of the unread pages (412 against 528): the read
part is the machine's, the written part is the code's. Measured on fury
at last (658, the pack's native-written.log): of 536 kB mapped, 456
resident - 328 written (Anonymous) and 128 the file's, where here it is
328 and 208. The written part is the code's. At 662, smaller code: 512
kB mapped, 432 resident, 308 written, 124 the file's (663).

So the lever on N3's list is not relocation at start-up: it is where the
data lives. Cells gathered in a region of their own, away from the code,
would leave the code's pages clean, and shared between shells; the cost
is an absolute address per data word, where the stub's mov has one
already. With code size (539 KB, 3.8 times CV8's shell), on N3's list.

The language benchmarks (bench/langs/run.py) have a native row since 649:
the native kernel runs bench.4 with the same input; all seven answers are
CV8's.

### 11.3 dash's functions against relfsh's (Iteration 668)

N3's last exit item. dash 0.5.12 built here with symbols - -O2, not PIE,
from the Ubuntu pool's source, as tools/bench-report.sh fetches it -
and both shells sampled by tools/native-prof.py (NATIVE_PROF_NM=1 for
dash) on the bench-vm workloads x100, on the VM; a sample is about a
millisecond of CPU. Each job's time sums the words that do it, from the
top 25 of each profile, so every sum is a floor:

| arith x100 | dash | relfsh-native | times dash |
|---|---:|---:|---:|
| variables: findvar lookupvar - FIND-SHVAR(-SCAN) NAME-HASH SET-SHVAR CSTR= | 2.9 ms | 36.8 ms | 12.5 |
| expansion: argstr expandarg evalvar ... - EXPAND-WORDS EW-ENTRY XE-* ARGV-ADD ... | 23.9 | 77.0 | 3.2 |
| execution: evaltree evalcommand ... - EXEC-* SPECIAL-BUILTIN? TP-* DEFER | 20.1 | 65.2 | 3.2 |
| the whole run | 128 | 694 | 5.4 |

On realistic: variables 8.0 against 43.4 ms (5.4 times), expansion 32.1
against 93.5 (2.9), execution 10.0 against 62.1 (6.2), the whole run 167
against 668 (4.0). dash spends 38-48 % of its samples in libc - strlen,
memcpy and the like - which its rows leave out; relfsh has no libc, and
its MOVE, CSTRLEN and COMPARE are its own.

The listings, the lookup: dash's lookupvar is 73 instructions in 239
bytes, findvar 46 in 128 - a hash of the name, then a bucket's list;
relfsh's FIND-SHVAR 117, FIND-SHVAR-SCAN 76, NAME-HASH 69, CSTR= 16
(each to the next word, its header and data lines included). Setting:
dash's setvar 71 and setvareq 143, relfsh's SET-SHVAR 557.

So variables are relfsh's furthest-behind job - 12.5 times dash on
arith, where the whole run is 5.4. The index for every lookup, tried
natively (668): arith 0.964, the rest 0.99-1.00, and the asm shell 2-5 %
slower - not taken. The scan's time is the compiler's code (660), which
is the stack model's to fix (3.2).

## 12. The stack model, measured (Iteration 669)

Section 3.2's model - the top items in registers through a run of code,
written back at calls, branches and labels - was priced at 662: one more
push-and-pop at every push costs 11-15 %. But a push is the compiler's
to remove only where an inline word takes the cell straight back; where
a call takes it, it is the calling convention's. So, before building:
what follows each push? One build with the compiler instrumented (not
kept), every pair it compiled, the shell's sources (40,185 pairs):

- DUP 1,556: a literal 564 (DUP lit = is folded, 629), a call 464,
  CSTRLEN 164 (a call), C@ 82, 0= 41, 0< 40, 1+ 38, a branch 36, >R 29;
- OVER 380: a literal 162, a call 50, + 38 and - 13 (folded, 629), = 31;
- R> 227: a call 87, DROP 46, + 11; R@ 75: a call 42, + 9;
- a literal not folded, 3,154: a call 2,021, EXIT 332, another literal 249;
- and in the source, which the count did not see: I + 47, ?DUP IF 103,
  DUP IF 22, DUP WHILE 12, DUP 0= IF 35, DUP 0< IF 24.

Most pushes feed a call. The stages, then:

1. **Peepholes for the frequent pairs** - done: a literal and its
   operation (628, 645), OVER and its operation (629), a compare and its
   branch (629, 661), a VARIABLE's fetch and its operation (662), and at
   669 R> DROP (add rsp,8), DUP >R (push rbx), R@ + (add rbx,[rsp]), I +
   (add rbx,r14), and ?DUP, DUP, DUP 0= and DUP 0< before IF, WHILE or
   UNTIL (test rbx,rbx and the jump). 669's A/B: loop 0.982, fn 0.988,
   str 0.986, arith 0.979, realistic 1.005.
2. **A deferred push** - the second cell in a spare register through a
   run, the general form of stage 1, catching chains as well as pairs.
   What it adds after stage 1 is the pairs the count shows left - small -
   and it would have to be woven through every fold above. Not now.
3. **Arguments in registers across calls** - where most pushes go. A
   change of the native calling convention: every primitive, every
   runtime routine, the routines generated from the asm engine. The
   biggest prize left in the stack, and a back end rewritten; to be
   decided before it is begun.

## 13. What is left, priced (Iteration 671)

Neither has a milestone; each was priced before either is begun.

**Arguments in registers across calls** (12's stage 3). Priced with the
work it removes: one more push-and-pop round trip before every call the
compiler lays - 5,433 in the shell - cost, A/B on the VM, loop 7.6 %, fn
9.7 %, str 7.0 %, arith 3.0 %, realistic 8.6 %. A convention keeping the
second cell in a register as well would take back part of that - not
all: what a call's arguments no longer store, the deeper cells spill -
so 3-6 % is the honest guess. Its cost: every primitive, every runtime
routine, the routines generated from the asm engine, the compiler's
every laid sequence, and SP@ SP! DEPTH PICK CATCH THROW, rewritten.

**Looked at again before beginning (675), and not begun.** A second cell
held in a register does not take a round trip away - it moves one: every
push spills the register to memory and every pop refills it from there,
one instruction more each time. Counted over 669's instrumented build of
the shell, primitive by primitive: instructions +22 %, memory operations
-4 % (SWAP and OVER's). What it would remove is the second cell's
store-to-load latency where a callee reads it soon - priced by storing
the second cell again before every call (behaviour unchanged): loop 2.3
%, fn 2.5, str 4.0, arith 5.0, realistic 5.3. So the prize is at most
that, before the extra instructions take their share - against the whole
back end rewritten. 671's 3-6 % priced a round trip of the top cell,
which this convention leaves where it is: the wrong work. Not begun.

**Data in a region of its own.** 762 CREATE words keep their data in the
image, each on the code's next 64-byte line (626), and 119 more are
BUFFER:s, outside it. From each stub to the next word they take 106,672
bytes: 18,288 of stubs, 22,713 of padding before the data, and 65,671
of data, its padding after, and the next header - 651 of them a cell or
two. Gathered in one region, the image would lose most of the padding,
about 45 kB, 9 %; and a started shell's written pages - 77 of 130 here,
308 kB, every one of them for some word's data (653) - would fall to the
handful the data fills: about 270 kB less private memory a shell. Its
cost: two pointers where there is one - the compiler lays code at one,
CREATE ALLOT , and HERE work at the other - in kernel-native.4, in the
cross compiler for the kernel's own data, and in the native image's
save; N4's byte-for-byte check keeps it honest.

**Done for the shell's data (672).** DP and a second pointer, DDP, trade
places: CREATE lays its stub in the code and points it at DDP's region,
512 KB below the runtime's data, then HERE ALLOT , and C, lay data until
the next definition - :, CONSTANT, another CREATE - swaps them back.
DICT-LIMIT reads a cell the swaps set, so each region has its own limit.
The image is two PT_LOAD segments, the code's and the data's; the native
SAVE-SYSTEM writes the code, a page's padding, and the data. The shell:
530,088 -> 459,232 bytes (-13 %: 440 KB of code, 16.9 KB of data); a
started shell's written pages 77 -> 10, its copied memory 344 -> 64 kB;
A/B, 1.5-3.5 % faster too. The kernel's own variables - DP, R0, POCKET
and the rest, cross-compiled - are still in the code, on the 10 pages
left: the cross compiler's half, next.

**And the kernel's (674).** The cross compiler's DP-T and N-DDP-T trade
places the same way: a VARIABLE's stub in the code, its cell - and the
ALLOT-T after it, TIB POCKET CONTEXT and the rest - in data's region;
N>A and N-HEAD swap back. N-ELF's data segment holds the kernel's 1,880
bytes, WRITE-ELF writes them after the code, the run-time DDP starts past
them, and the native SAVE-SYSTEM copies from START to data's end, so the
scrub and the unrelocation (save-system.4's, START-relative) find the
kernel's variables where they live now. The shell: 452,920 bytes, 18.7
KB of it data; a started shell writes 6 pages, 44 kB - from 77 and 344
at 671. The native kernel still builds itself, byte for byte.


## 14. Where the native shell's bytes go (686)

*(The compiler this measures was replaced at 1021: section 20.)*

GOALS.md 9, the user's: why the native shell is as big as it is, and
what can shrink it at no cost in speed. tools/native-budget.py splits the
image - the dictionary walked for each header's start, the code
disassembled by objdump and each instruction classed, S" strings laid
inline found by their bytes (SLIT,'s jmp, then sub rbp,16, mov
[rbp+8],rbx and a lea back to them) and masked before objdump sees them:

```
relfsh-native: 452912 bytes - the code segment 432728 (from N_BASE: the runtime 7077, headers 28203 in 2381 words, code 393352), the data segment 18736

the words' code by class (391524 bytes classed of 393352):
  stack      164911   42.1 %
  other      116241   29.7 %
  literal     45557   11.6 %
  call        30741    7.9 %
  branch      26346    6.7 %
  data         4428    1.1 %
  return       3300    0.8 %

encodings:
  jcc 2 bytes               599
  jcc 6 bytes              2913
  jmp 2 bytes               462
  jmp 5 bytes              1422
  literal 5 bytes          1155
  literal 7 bytes          5691
saved if:
  [rbp+0] as a register needing none   20117 bytes
  literals at their shortest           16609 bytes
  forward branches that fit rel8, as rel8   10725 bytes
  backward branches that fit rel8, as rel8     594 bytes
```

The data stack in memory is 42 % of the words' code: every push and pop
a cell in rbx costs, 8 bytes a pair. Four ways the bytes could shrink
with the same instructions executed, each priced in bytes by the tool:

1. **Literals at their shortest - 16.6 KB.** 5,691 loads use mov rbx,
   imm32 (7 bytes) where most values are positive and under 2^32 - mov
   ebx, imm32 is 5 and zero-extends - and 0 could be 2 (xor, which sets
   flags: to be checked against the compare-branch fusion). The cheapest:
   one word, LIT,.
2. **Forward branches that fit in rel8 - 10.7 KB.** 2,913 jcc and 1,422
   jmp use rel32; most land within 127 bytes. A forward branch's distance
   is known only at THEN, after the code between is laid: shrinking it
   moves that code, and the relative calls and pending branches in it.
   Medium-hard.
3. **The data stack's register - 20.1 KB.** 20,117 instructions address
   [rbp+0]: rbp as a base always needs a displacement byte; r15, or rsi,
   would need none. Every runtime routine, the compiler and the generated
   OS routines name rbp: a large change for 4.6 %.
4. Backward branches that fit in rel8 - 0.6 KB: most already do.

Not shrinkable without slowing: calls (7.9 %, rel32), the strings' own
bytes (1.1 %), the headers (28 KB, which the forth builtin's interpreter
needs).

**687: literals at their shortest, built and held back.** LIT, laid
mov ebx,imm32 (5 bytes, zero-extended) for 0 to 2^32-1 and kept the
7-byte form for negatives; FRESH-LIT? learned the literal's end
(LIT-END) instead of assuming 15 bytes; LIT-WORD? learned the 5-byte
form, so constants stay inlined. Every native test the same, the
self-build the same. The code segment 432,728 -> 426,706 bytes (the file
-4,088, by whole pages); 2,005 zeros at 5 bytes and 566 negatives at 7
remain, and 1,711 CREATE stubs keep their 7-byte form by design.
Speed, four A/Bs against 686: realistic 1.082, 1.004, 1.034, 0.994;
arith 1.012, 1.036, 1.030, 1.028; fn 1.021, 1.007, 1.015. The
diagnostic: the 5-byte load padded back to 7 with a 2-byte NOP - the old
layout, one more instruction - was 1.058-1.096 slower: so the load itself
is not slow, an executed NOP per literal is, and what moves the others
by a few percent is where the code lands. Arith's +1-4 % in all four
runs fails the user's condition - not slower - so it is not committed.
What it shows for every size change after it: shrinking the code moves
the hot loops, and the VM's A/B cannot tell a 3 % layout effect from a 3
% cost. The next step is a measurement that can - the same change built
over several paddings of the code's start, so layout averages out.

**688: an A/B over layouts.** tools/native-ab-layouts.py BASE builds each
side four times - the native kernel with 0, 16, 32 or 48 bytes of target
space before its runtime, so the routines and every word after them
move, and the shell with as many before its first source
(tools/build-native-shell.sh's NATIVE_LAYOUT_PAD) - and times all eight
together. Per workload: the spread of each side's layouts, and the ratio
of their geometric means. Against itself, 9 rounds: layouts alone moved
a workload up to 4.9 %, and the averaged ratios came out 0.989-1.016 -
the method resolves about 2 %. A first version padded only the shell's
words: the null came out 0.987-1.020, but the change it was for moves the
kernel's words, which that padding left in place - and it was those.

**689: literals at their shortest, kept.** 687's change through 688's
A/B, 13 rounds: loop 0.994, fn 0.998, str 0.985, arith 1.012, realistic
0.998 - inside the method's 2 %; arith's 1-4 % of 687 was where the
kernel's words had landed, 8 bytes further on. The shell 452,912 ->
448,824 bytes (code 432,728 -> 426,706); the kernel +8 bytes (LIT,'s own
growth); the shell's data +8 (LIT-END). Left for later: zeros by xor
ebx,ebx (2,005 loads, 3 bytes each, if the flags allow), -1 by or (566).

**690: 0 by xor and -1 by or, built and held back.** LIT, laid 0 as
xor ebx,ebx (2 bytes; it sets flags, which no fold reads across a
literal - FRESH-CMP? and its kin want the compare laid last) and -1 as
or rbx,-1 (4); LIT-WORD? learned both. Every native test the same, the
self-build the same, the suites passed. Over layouts against 689, 13
rounds, both: fn 1.028, the rest 0.994-1.018 - or reads rbx, so a TRUE
waits on the cell under it, where mov did not: -1 left out. Zero alone,
-3,470 bytes of code: realistic 1.015 and 1.031 (17 rounds), arith
1.009 and 1.008, the rest 0.995-1.029. Realistic slower in every run, by
1-3 %, at the edge of what the method resolves - and the pads move code
by at most 48 bytes, so a change of a page's worth (this one shrinks the
code by most of a page) can still move things the pads do not. Under
"not slower": held back. Those bytes stay.

**691: the method's floor, and the branches priced.** The layout A/B's
null run again, with pads that also move the code by up to 3 KB
(0, 1040, 2080, 3120 - the four 16-byte phases, a page's worth of
shifts): the two sides byte for byte the same, layout by layout (cmp),
and yet 0.979, 1.021, 1.023, 1.019, 1.011 - layouts alone 0.98-1.08.
At 13 rounds over four layouts the VM resolves about 2.3 %, so 690's
zero (realistic 1.015 and 1.031) cannot be called slower or not; the
nulls' realistic came out 1.003, 1.009, 1.011.

Forward branches priced from the disassembly: 2,933 rel32 branches
would fit in rel8 once shrunk - 10,993 bytes. Shrinking one moves the
code it skips back by 3 or 4 bytes, so whatever in that code points out
of it, or is pointed at from outside, must be fixed: of the 2,933, 1,409
skip a call (its rel32 then off by the shrink), 429 a branch that leaves
(the same), 39 something rip-relative. 1,056 skip nothing to fix - 3,851
bytes. The whole needs the compiler to keep, per definition, every
rel32 field and every code address it holds (LIT-AT, CMP-AT, LAST-AT,
the control-flow stack's origins) and move them all; the safe part needs
only to know that the skipped code holds none of them.

**692: the user's ruling, and what it kept.** Inside the layout A/B's
floor counts as not slower (the user, 692). Kept under it: 0 by xor
ebx,ebx (690's half) - the shell 448,824 -> 444,728 bytes, code -3,470.
Then the safe forward branches, built: >RESOLVE laid a branch short when
nothing since its own field needed fixing - REL,, >MARK, LEAVE's link
and S"'s lea recording where the last relative field ended (LAST-REL),
MARK-TARGET where the last jump landed (LAST-LAND) - moved the skipped
code back and rewrote E9 as EB, 0F 8x as 7x. The first shell built
crashed at start: ?DUP IF (669) lays test and a jnz +13 over a drop and
its jmp, landing where the moved code begins, and nothing recorded that
landing; bisected to LOOKUP-VAR by definition, fixed by shrinking the
jnz with the jmp (QDUP-JMP). Then every test passed - and the shell's
code was 180 bytes smaller: 605 branches shrunk, about 2.4 KB, and
SHORTEN and SHORT-OK?, written in Forth and compiled by the native
compiler, 1,780 bytes of the kernel with their variables and headers,
2.2 KB in all. Set aside: the code that saves the bytes costs them.
What would pay: the ELSE case (the IF's branch into the moved code
fixed too), calls inside the skipped code (their rel32s +3 or +4), the
kernel's own branches through the cross compiler - and the shrinker
small, in assembly, not Forth.

**693: forward branches laid short - kept.** Every relative field a
definition lays (calls and backward branches through REL,, resolved
forward branches, ?DUP IF's jnz) goes in a table - field, target, width
- allocated for the definition and freed at `;`. >RESOLVE shortens a
branch whose target is within a signed byte: E9 to EB, 0F 8x to 7x, the
skipped code moved back 3 or 4 bytes, and REL-FIX (native-rt.4, in
assembly) walks the table: a field in the moved code aimed out of it
gains the shrink, one before it aimed into it - the IF of IF ELSE THEN,
?DUP IF's jnz - loses it, and the entries follow the code. Not when a
LEAVE's link is pending in the skipped code (LAST-LEAVE), nor once the
table is full. ELSE lays its jmp before resolving the IF, so a shortened
IF carries ELSE's pending field back with it: ELSE takes SH-MOVED off its
address - found by the new test, whose IF ELSE THEN gave 22 for 20 and
then ran wild. tests/native/kernel-short.4 (native:short): calls in
skipped code, IF ELSE THEN, nesting, ?DUP IF, ?DO and LEAVE, WHILE,
UNTIL, S", EXIT, RECURSE, a body too long for a byte - CV8 the oracle.

Shrunk: 1,951 jcc and 685 jmp, about 9.9 KB; 1,238 bytes of fitting
branches left (LEAVE's, a full table). The shrinker in the kernel
+3.4 KB, so the shell's code 423,236 -> 417,816 (-5,420), the file
444,728 -> 440,696. Over layouts against 692, 13 rounds, pads to 3 KB:
loop 1.002, fn 0.989, str 0.954, arith 0.982, realistic 0.969 - not
slower; denser code may be the faster for it. Next for the bytes: the
kernel's own branches through the cross compiler, whose code is not in
the image, and the shrinker itself in assembly.

**694: the kernel's own literals at their shortest.** The kernel's code
is laid by the cross compiler, and native.4's N-LIT laid every literal
as mov rbx,imm32: the budget of native-kernel showed 1,308 seven-byte
loads, 3.5 KB to save at no cost in the image - the cross compiler's own
code is not in it. N-LIT now lays them as LIT, does at run time: 0 by
xor ebx,ebx, 1 to 2^31-1 by mov ebx,imm32; LIT-WORD? already knows both.
The kernel's code -2,767 bytes, the shell's -2,760 (the file 440,696 ->
436,600). Over layouts against 693: 13 rounds 0.963-1.065 (str 1.065 on
a noisy run, the spreads 0.87-1.15); str, realistic and loop again at 21
rounds, 0.961, 1.018, 0.999 - not slower.

**695: the shrinker in assembly.** SHORTEN's work - the opcode rewritten,
the table's fields fixed, the code moved, the rel8 written - is
SHORT-MOVE now, one routine in native-rt.4 (REL-FIX folded into it), and
SHORT-OK?'s tests SHORT-FITS?, RT+'s store RT-PUT; the Forth words that
remain are wrappers. Two faults on the way: rep movsb advances rsi, which
still held B for the rel8 after it - every IF crashed the kernel - and
imul's third operand wants `#` (24 # imul,), without which it laid a
two-operand imul and RT-PUT stored nowhere sane: IF ELSE THEN's else path
hit an illegal instruction. kernel-short.4 caught both. The kernel's
code 64,491 -> 63,533 (-958), the shell's 415,056 -> 414,096. The
shell's compiled code is what it was, moved by the kernel's shrinking:
over layouts 0.955-1.026, the floor.

**697: the data stack in r15.** rbp as a base always takes a
displacement byte - [rbp+0] is four bytes - where r15 takes none: mov
[r15],rbx is 49 89 1F. 696 moved the counted loop's limit off r15 to
r13 (r12 is gen-native-os.py's scratch); now the data stack is r15:
the assembler sources renamed (native-rt.4, native-locals.4,
native-sig.4, native.4, native-kernel.4), gen-native-os.py's map (the
asm engine's r13 to r15), and kernel-native.4's raw sequences re-encoded
- a push is 7 bytes now, so LIT-WORD? reads a 56-bit pattern and its
offsets move by one, the inline DUP and OVER are 7 and 11, ?DUP IF's
jnz is +12, a CREATE stub's address is at +10 (>BODY, N>BODY,
native-prof.py, native-budget.py) and its ret at +14 ((;CODE)); the
signal path resets the interrupted r15 at the ucontext's offset 96,
where rbp's was 120. Every native test, the self-build, the suites: as
before.

The shell 436,584 -> 424,296 bytes (code 414,096 -> 403,193, -10.9 KB),
the kernel 67,472 -> 63,376. Over layouts against 696, 13 rounds: loop
1.053 - one layout at 1.165 - fn 1.002, str 1.010, arith 1.024,
realistic 1.015; loop, arith, realistic again at 21: 1.008, 1.010,
1.017. Inside the floor. The native shell since 686: 452,912 ->
424,296 bytes, -28.6 KB, -6.3 %.

**698: a CREATE stub in 17 bytes.** 697's budget left 1,547 seven-byte
loads, most of them the stubs of created words - 967 in the shell (769
plain, 198 patched by DOES>), 23 bytes each: push, mov rbx,imm32, ret,
eight nops. Data's region is below 2^31, so the address fits mov
ebx,imm32 (5 bytes); DOES> needs only five bytes from the ret for its
jmp, so four nops. Now push, mov ebx,data, ret, four nops: >BODY reads
+8, (;CODE) patches +12, and LIT-WORD? already took the mov ebx form, so
a VARIABLE's push is still inlined. CREATE, N-STUB24 (the cross
compiler's), N>BODY, native-prof.py and native-budget.py moved together.
The shell's code 403,193 -> 397,347 (-5,846), the file 424,296 ->
420,200. Over layouts against 697: 0.972-1.006.

**699: backward branches short - built, set aside.** BACK, knows its
distance as it lays the branch, so UNTIL, AGAIN, LOOP and +LOOP could
take rel8 at once (not after ?DUP's fused test, whose jnz lands past the
field - the table's last entry shows it). It worked - loops, the
short-branch test, every native test - and shortened all but 37 bytes'
worth; but those branches were only 611 bytes, and the new BACK,, Forth
through the native compiler, cost more: the shell's code came out 232
bytes larger. The same lesson as 692's first shrinker, at a smaller
scale: a saving smaller than the code that makes it is not one.

**Idea 9's account (686-698).** The native shell 452,912 -> 420,200
bytes (-32.7 KB, -7.2 %), its code 432,728 -> 397,347 (-35.4 KB, -8.2 %):
literals at their shortest (689, 692, 694), forward branches short
(693, 695), the data stack in r15 (696, 697), CREATE stubs in 17 bytes
(698). Every step kept under the user's ruling - the layout A/B inside
its floor, which several of them beat. Left: what is not cheap - the
stack traffic itself (41 % of the code; a deferred push would cut it and
might be faster, a compiler change), and the headers (28 KB, which the
forth builtin needs).

## 15. Searching the compilers' choices (GOALS.md 10, from 700)

The user's idea 10: a genetic or randomized search over the compilers'
choices - CV8 faster without a larger image, the native shell smaller
without being slower. What bounds it here is the measurement: each
candidate is a build and an A/B over layouts, 1-2.5 minutes, resolving
about 2.3 %; a search over many knobs at once could not tell its
candidates apart. So one knob at a time, swept, the winners re-measured.

**700: the native inliner's limit.** INLINE-MARK copied bodies of 1 to
64 bytes into their callers (646, 651); the limit is INL-LIMIT now. Each
value against HEAD (64) over four layouts, 9 rounds, the candidates again
at 21 (the second figure):

| limit | code bytes | loop | fn | str | arith | realistic |
|---:|---:|---:|---:|---:|---:|---:|
| 8 | 386,403 | 1.092 | 1.061 | 1.073 | 1.064 | 1.080 |
| 16 | 387,923 | 1.034, 1.051 | 0.978, 1.067 | 1.007, 1.010 | 1.037, 0.994 | 0.976, 1.052 |
| 24 | 389,859 | 1.036 | 1.011 | 0.994 | 1.096 | 1.033 |
| **32** | **394,075** | 1.025, 0.988 | 1.010, 1.033 | 0.938, 1.023 | 0.986, 1.040 | 0.957, 1.010 |
| 64, the control | 397,379 | 0.975 | 0.980 | 1.033 | 0.998 | 0.995 |
| 128 | 403,243 | 1.093 | 0.968 | 1.074 | 0.995 | 1.014 |

128 is larger and slower: copies past 64 bytes cost more in the cache
than the calls they save. 8 is clearly slower, 16 and 24 too by the
longer runs. 32 saves 3,272 bytes and its two runs average 0.980-1.021 -
inside the floor: kept. The control's own 0.975-1.033 is the floor at 9
rounds.

**703: fury on the size work (686-702).** Native against dash at 702:
loop 2.95, fn 3.25, str 2.88, arith 3.83, realistic 3.96; against 681's
run 1.02, 0.95, 1.01, 1.06, 1.06 by the ratios, and by the implied times
1.023, 0.952, 0.970, 1.021, 1.007 - inside fury's noise: the native shell
32.7 KB smaller and as fast. Idle 328 kB resident (340 at 681), the
executable 260 of it, 44 kB written as before; its file's code segment
384 kB.

**704: the deferred push, priced, built, measured - and set aside.** The
user chose it. Priced from the shell as compiled: of 10,611 pushes, 803
have their cell read straight back with only register code between
(3,089 by a looser count, which ran through objdump's continuation
lines); 366 of the 803 are in the kernel's own words - laid by the cross
compiler, which folds nothing, so `push; mov ebx,3; add rbx,[r15]` where
the run-time compiler lays `add rbx,3` - and 437 in the shell's words.
Built for the run-time compiler: at +, -, AND, OR and XOR, if the last
push (PUSH, or an inline DUP) is followed only by code on rbx alone -
checked byte by byte by SAFE-LEN, so no emitter need know - the push
becomes mov rcx,rbx and the operation takes rcx. Right on every test
tried. But it fired 4 times in the whole shell: the run-time compiler's
folds (628-669) already take the literal, variable, OVER and pair cases,
and what is left mostly ends in a compare, a store or a branch. And
SAFE-LEN, DEFER-OP?, DEFER-OK? and DEFER-CODE, Forth through the native
compiler, were 4.9 KB of kernel. Set aside; the shells are 703's.

What the pricing points at instead: the kernel's own code. The cross
compiler lays literals and their operations unfolded - 209 literal and
operation pairs, the kernel's PICK, J, # and the file words among them -
and folding them there costs the image nothing, the cross compiler's
code not being in it.

**705: the kernel's own code folded.** 704's pricing pointed here: the
cross compiler laid every literal and its operation as they came - push,
load, operate on the memory cell, pop - where the run-time compiler has
folded them since 628. native.4 now does what the run-time compiler
does: N-LIT records where it laid a literal; +, -, AND, OR, XOR take it
as an immediate, the comparisons as cmp rbx,imm, and !, C! and +! to a
literal address as one store - unless a jump has landed since (N-RESOLVE,
BEGIN, DO and ?DO set N-BARRIER). The cross compiler's code is not in
the image, so the folding costs it nothing. The kernel's code 59,667 ->
54,540 (-5,127, 8.6 %); the shell's 394,075 -> 388,787, the file 416,104
-> 407,912. Both hosts fold alike: the self-build the same. Over layouts
against 704: 0.998-1.013. The native shell since 686: 452,912 -> 407,912
bytes, -45 KB, -9.9 %.

**706: the kernel's comparisons fused with their branches.** The cross
compiler's IF, WHILE and UNTIL took a comparison's flag as any other:
setcc, neg, then mov, pop, test and jz. Now a comparison records where
its flag's making began and its condition (N-SET); IF, WHILE and UNTIL
straight after one, no landing between, undo the setcc and neg, pop by
mov and lea - which keep the flags - and jump on the compare's own
condition, inverted (N-FUSE?): the run-time compiler's 629, for the
kernel's code. Its code 54,540 -> 52,856 (-1,684); the shell's 388,787
-> 387,099. The self-build the same; over layouts against 705: 0.989,
0.991, 0.998, 0.998, 1.006.

**707: DUP before a branch, and a variable's fetch, for the kernel.** A
census of what was left in the kernel's code after 706: 30 DUPs straight
before IF, WHILE or UNTIL, 29 fetches from a literal address followed by
an operation on the pair, 128 such fetches alone, 6 OVERs before an
operation, and 862 bytes of branches that would fit rel8. The first two,
as the run-time compiler has them (669, 662): N-DUP? undoes a DUP laid
last, and the branch tests the top where it stands; @ of a literal
address is one load from it, recorded, and +, -, AND, OR, XOR and the
comparisons straight after take the address as their operand (N-LOAD?).
The kernel's code 52,856 -> 51,840 (-1,016); the files whole pages,
unchanged. Over layouts against 706, 13 and 21 rounds: 1.008-1.020 and
1.006-1.017 - inside the floor, every figure on the slow side of 1 in
both runs, so perhaps a percent: kept under the ruling, noted here.
The kernel's branches, 862 bytes, would need 693's fix-ups in the cross
compiler, and its forward calls patched by address: left.

**708: fury on the kernel's folds (705-707).** Native against dash at
707: 2.84, 3.27, 2.83, 3.69, 3.89; against 702's run by implied times
0.960, 0.969, 1.011, 0.958, 0.978 - a little faster if anything, inside
fury's noise; the VM's one-percent lean at 707 is not there. Idle 332 kB
resident, 48 kB written. bench.4's loop went 7 -> 15 ms on fury, the rest
of its row unchanged - and on the VM the same benchmark is 14 or 21 ms by
where LOOPSUM lands: with the 707 kernel 21 ms at 0 or 8 bytes of padding
before bench.4 and 14 at 16 to 48; with 706's, 14 at 0, 20 at 16, 14 at
32. A loop of three instructions that crosses a 16-byte line runs half
as fast, and the kernel's shrinking moved bench.4's code by a few bytes:
alignment, not the folds. Aligning a loop's start - BEGIN, DO - to 16
bytes would steady such loops, at a few bytes each: a size-for-speed
trade, not taken here.

**714: loop starts padded to 16 bytes.** BEGIN, DO and ?DO lay nops to
the next 16-byte line (ALIGN-LOOP, up to LOOP-ALIGN-MAX = 15 bytes); the
pad is a width-0 entry in the relative-field table, a forward branch
laid before a padded start stays long, and a body inlined without its
pads loses them (STRIP-PADS). Shell code +5,129 bytes (1.5 %), the file
and the kernel one page each. On the VM, over layouts: inside the floor.

**715: fury on 714.** bench.4's loop 15 -> 8 ms - back where it was
before 707, and level with gcc -O2's 8 and Go's 7 in the languages
table; fannkuch 35 -> 32, sieve 22 -> 21, matrix 21 -> 20, fib, bubble
and collatz unchanged. The shell's workloads against dash 2.82, 3.19,
2.74, 3.75, 3.76: against 707's ratios -0.8, -2.3, -3.2, +1.7, -3.3 %,
fury's noise (dash itself ran 3-8 % slower in this run, so ratios, not
implied times). Idle 344 kB resident, the executable's pages 272 kB.
The trade is kept: 5 KB for loops that no longer run at half speed by
where the code before them ends.

## 16. Why the native shell is four times dash (Iteration 717)

The user's question: dash and busybox's ash do roughly what relfsh does,
in a fraction of the bytes. Measured on the VM at 716 (raw figures in
bench/reports/native-size-research-717.txt; the scripts in
tools/size-research/):

| | file | machine code | instructions |
|---|---:|---:|---:|
| dash 0.5.12 (gcc -O2, as Ubuntu builds it; no line editor) | 129,784 | 76,277 | 19,083 |
| busybox 1.36.1, ash only, with line editing (-Os) | 108,656 | 71,480 | - |
| relfsh-native at 716 | 412,096 | 357,341 in words, 7,293 runtime | about 98,000 |
| relfsh's CV8 image, the same words as bytecode | 127,172 | 99,560 of colon code | - |

**Where the native bytes are.** The shell's own sources are 281.7 KB of
the 357 KB: shell.4 180.9 KB (1,124 words), tree.4 100.8 KB (573). The
rest is what dash does not carry: the Forth system - the kernel's 430
words 38.0 KB, the runtime 7.3 KB, the libraries 10.9 KB - and the line
editor, edit.4, 19.5 KB (ash's lineedit.o is 8.0 KB). Beside the code,
28.5 KB of headers name 2,414 words for the interpreter and the forth
builtin - dash keeps no names at run time - and 18.9 KB of data, about
dash's (its .data and .bss, 17 KB).

**The main cause: five times the instructions, not longer ones.** The
native shell's instructions average 3.59 bytes, dash's 3.92 - the size is
in their number: about 98,000 against 19,083. Of the native ones, 23,000
are sub and add moving the data stack's pointer and most of 36,550 movs
are the stack's loads and stores; dash's code keeps its values in
registers and touches the stack only at a call's edges. The budget's
classes say the same (NATIVE.md 14): 40.7 % of the words' bytes are
data-stack traffic, 8.0 % literal pushes, 8.9 % calls. Like for like,
NAME-HASH - FNV-1a and a final mix, four lines of Forth - is 211 native
bytes, 131 of them stack traffic; the same function in C is 81 bytes at
-O2 and 59 at -Os. The compiler gives a stack machine's code a fixed
pattern for each word, and a stack machine needs more words than a
register machine needs instructions: `ROT XOR 16777619 * SWAP 1+` is six
words, three pushes and pops among them, where gcc's loop is xor, imul,
inc on registers.

**Not more logic.** shell.4 and tree.4 are 8,158 lines that are not
comment or blank, 41,661 words; dash's .c files 13,329 such lines. As
bytecode the whole system - shell, kernel, editor - is 99.6 KB of code,
near dash's 76 KB of machine code: in CV8's one-byte tokens the logic is
dash's size, and the native back end turns each token into 3.6 bytes.

**Feature by feature,** native bytes against dash's .text for the same
job: variable lookup (NAME-HASH, FIND-SHVAR 625 / lookupvar, findvar
351) 1.8x; printf and echo (5,550 / 2,950) 1.9x; getopts (2,010 / 926)
2.2x; test (8,155 / 3,310) 2.5x; the parser and tokenizer (37.4 KB /
parser.o 10.5 KB) 3.6x; printing a tree (6,074 / cmdtxt and cmdputs
1,649) 3.7x; arithmetic (13.0 KB / 2.4 KB) 5.4x; a word's expansion
(tree.4's 43.1 KB / argstr, evalvar, subevalvar 5.4 KB, expand.o 9.8 KB
whole) 4.4x or more. The low ratios are code that calls; the high ones
are stack arithmetic and the code-driven expansion and tokenizer, where
dash uses tables (mksyntax's character classes, the node size tables)
and big switch statements.

**What would change it.** Corrected at 718 (NATIVE.md 17): 717 said here
that a register allocator for the native compiler goes at the 40 %. Most
of that traffic sits at calls - 669 found most pushes feeding one - and
inside a word the peepholes have taken the common pairs; registers
through a run inside a word (17.3 B) go at the straight code's third and
part of the branches' quarter, and the calls' share needs a new calling
convention (17.3 C, D), a rewrite. The shell's names dropped from a build
without the forth builtin (28.5 KB); the Forth system's 56 KB is the
price of the forth builtin itself. Each would go through the layout A/B
and fury like 686-714.

## 17. Argument passing with Forth kept: what the code says (Iteration 718)

The user's question: keep Forth, but pass arguments better - more than
the top of the stack in registers, perhaps - and would that map onto
32-bit code, with fewer registers. Measured on the shell's sources and
the native shell at 717 (raw figures: bench/reports/argument-passing-718.txt;
the scripts in tools/size-research/).

### 17.1 The convention now

Every native word is entered and left the same way: the top cell in
rbx, the rest in memory under r15, the return stack on rsp, a DO loop's
index and limit in r14 and r13. A call is `call rel32` and nothing else -
no prologue, no saved registers. Inside a word the peepholes (628-669,
705-707) fold the frequent pairs. This is the convention of the native
Forths in use - SwiftForth and VFX Forth also keep the top in ebx and the
rest in memory between words, and do their work inside a definition.

### 17.2 What the calls ask for

- **Most calls pass one argument or none.** 1,109 of the 1,182 colon
  words have a stack comment that reads as `( ins --- outs )`. Of the
  13,442 call sites in the sources whose callee has one, the callee takes
  0 cells at 5,224 (38.9 %), 1 at 6,697 (49.8 %), 2 at 1,188 (8.8 %), 3
  or more at 333 (2.5 %). A one-argument call already passes it in rbx:
  passing more in registers would change 11 % of the call sites.
- **Few cells live across a call.** Simulating each body's depth (687
  words simulated to their end; 1,343 call sites): the cells under the
  callee's arguments, which must survive the call, number 0 at 35.6 %, 1
  at 28.5 %, 2 at 14.7 %, 3 at 7.2 %, 4 or more at 13.9 %. They live in
  memory now, which is what the data stack is: the save area, written
  once and read once.
- **Where the stack traffic sits.** 40,924 instructions naming r15,
  143,343 bytes (the budget's 40.7 %): 33.7 % in straight code, 24.1 %
  beside a branch, 20.7 % in the three instructions before a call, 13.5 %
  in the three after, 8.0 % beside a return. Before a call the commonest
  shape by far - 2,363 times in its variants - is `sub r15,8; mov
  [r15],rbx; mov ebx,imm`: the old top saved, a literal made the top.

### 17.3 The options

**A. More cells in the fixed convention** (top two in rbx and rcx at
every call and return). Worse, not better: with the second cell also
fixed, every push must also spill the second and move the first into
it - `x lit call` becomes a store, a move and a load where it is a store
and a load now - and every word that takes one cell must refill the
second. Fixed caching of more than one cell pays only for words that take
two; 11 % of the calls. Ertl's work on stack caching (PLDI 1995, for
interpreters) found the same shape: one cached cell takes most of the
memory traffic, and a second pays only with several cache states, not
one fixed one.

**B. More cells in registers inside a definition, the convention kept.**
The compiler keeps a model of the top few cells in registers through a
run of code - a basic block - and writes them back to the convention
(rbx and memory, r15 exact) only at a call, a branch, a label or a
return. This is what VFX Forth's analytic compiler does, and 669's stage
2, which the deferred push (704) only began. It goes at the 33.7 % in
straight code and part of the 24.1 % beside branches; it cannot touch
the calls' share, which the convention fixes. A word between calls is
short - a call every 57 bytes of code on average - so the runs are
short, which is why 704's narrow form fired four times. Its price is to
be measured before it is built.

**C. Fast entries by arity, the convention kept for everything else.**
A word whose stack effect is known and takes two or three cells gets a
second entry that takes them in registers (rbx, rcx, rdx) and leaves its
results there; its usual entry loads the second and third from memory
and falls into the fast one. EXECUTE, DEFER, ' and anything compiled
before the callee's effect is known keep using the usual entry, so
nothing else changes. A caller that has the arguments in registers -
with B, often - calls the fast entry, and `sub r15,8; mov [r15],rbx`
becomes `mov rcx,rbx`. It needs every such word's effect proved, not
read from a comment. Its reach is the 11 % of calls with two or more
arguments.

**D. Arguments and results in registers everywhere, cells kept across
calls in callee-saved registers** - a C compiler's convention, the
interprocedural register allocation Ertl's RAFTS compiler explored for
Forth. The largest prize and a back end rewritten (675): every
primitive, the runtime, CATCH and THROW, the return stack's words, the
locals. It also moves cost rather than removing it - a callee then saves
the registers it uses, where today the caller's cells are already in
memory.

### 17.4 On 32-bit code

There is no 32-bit native back end; the 32-bit shells are CV8's
(relf32, the C engine on i386). If there were one, i386 has eight
registers: esp the return stack, one the data stack (ebp or esi), ebx
the top, and eax, ecx, edx taken by multiply, divide and the string
instructions - one free, maybe two, and the loop index back in memory.
Of the options, B and C are written over a register list, so a target
with fewer registers gets a shorter list and less gain but the same
compiler; A and D are not - they fix registers in the convention, and a
convention that needs four registers does not port to a machine that has
one to spare. The same holds for CV8's engines: caching a second cell
in the 64-bit asm engine has registers to use (r12 holds the top now),
while the 32-bit C engine already keeps the instruction pointer, both
stack pointers, the top and the dispatch base in its seven - a second
cached cell there would be spilled by the compiler, so an engine per
target, the instruction set the same.

### 17.5 What to do first, if anything

1. **A stack-effect checker** - effects inferred through each body,
   compared with its comment. C and D need proved effects; on its own it
   finds wrong comments. The simulation above stopped in 469 of 1,156
   words (EXECUTE, words without a usable comment, branches), which is
   the checker's real work.
2. **Price B before building it** - the compiler instrumented, not
   changed: for each run between calls, branches and labels, the stack
   instructions laid against what a model of the top cells would need.
   The project's method: the bytes and the A/B's floor decide.
3. **C after B**, priced the same way, where B leaves the arguments in
   registers.

A and D are not recommended: A costs more than it saves, and D is a
rewrite whose gain the calls' own shape - one argument or none at 89 %
of them - does not promise.

## 18. Hybrid-native: the knee, priced (Iteration 950)

The subproject after 949: CV8 bytecode and native code in one image, the
words that hold the time native and the rest bytecode - the native back end
beside CV8, as A33 decided, but in one program rather than two. The owner's
choices at its start (QUESTIONS.md A47): price the knee before building
anything, and host the native code on the assembly engine only.

### 18.1 What was counted, and the model

tools/native-knee.py runs tools/pair-corpus.py's workloads - the four
families, each weighed alike: nine Forth programs, the system (CORE,
parse.fth), rill3's three, the shell's five - on a counting engine that
also records every call executed (direct, EXECUTE - so DEFER and CATCH -
and DOES> tails) as a caller and a callee. For each word: its own
dispatches (a call's dispatch is the caller's, its EXIT the callee's), its
calls in and out, its CV8 bytes, and its native bytes in the native build
of the same sources (relfsh-native for the shell's image, rill3-native for
rill3's, native-kernel for the kernel; the median native/CV8 ratio over the
3,040 words found in both is 3.00, and the 77 words no native build has -
the Forth programs' own - are estimated by it). The raw report is
bench/reports/native-knee-950.txt.

A workload's time with the set S native, as a fraction of its CV8 time:

    1 - (1 - R) * self(S) / D  +  C * X(S) / D

D its dispatches, self(S) those of S's own code, X(S) the calls that cross
between S and CV8 code, either way. Neither constant is measured yet:
R, a native word's time per CV8 dispatch it replaces, is given 0.10, 0.15
and 0.25 - the native shell runs at 0.11 of relfshasm64 (941's table: 0.106
and 0.972 of relfsh64), rill3-native at 0.28 with its scripts native too;
C, a crossing in dispatches, 2 (one dispatch and a call and return beyond
the CV8 call it replaces, 18.6) and 8 (pessimistic). Sets are chosen
greedily by modelled gain per net byte (native bytes less the CV8 body they
replace), crossings counted against the set as it stands.

### 18.2 How concentrated the time is

Words holding 50, 80 and 90 % of a workload's dispatches:

| family | workloads | 50 % | 80 % | 90 % |
| --- | --- | --- | --- | --- |
| forth | the lab's five, bench.4's four | 1-3 | 1-6 | 1-9 (fannkuch) |
| system | CORE, parse.fth | 5-7 | 15-17 | 20-25 |
| rill3 | loop, calls, for | 5-9 | 9-31 | 46-53 |
| shell | bench-vm's five | 19-23 | 57-61 | 85-91 |

- **The Forth programs** are their own one to three words (FIB 100 %,
  fannkuch's REV, PP! and PP@ 57 %). But in real use those words are
  compiled when the program is loaded: here each was saved in an image
  first. 50-100 % of each program's dispatches are in words no image ahead
  of time has; an ahead-of-time hybrid reaches only the kernel's share (2/,
  2@, 2!).
- **The system** is the outer interpreter: PREV-NFA, SEARCH-NAMEBUF,
  ACCEPT, NAME>BUF, PK-CHAR, FIND, NAME=?, WORD - 949's packed names among
  them.
- **rill3** spends 21.0, 5.6 and 9.6 % in the scripts' own code, compiled
  at run time and out of reach ahead of time: loop.cm's 80 % cannot be
  covered at all. Its runtime's top words: D+, LS@, BOTH#, DIGITS#, N-TYPE,
  C-FOR-PLAIN, R-PUSH.
- **The shell is flat**, as GOALS.md 7 found by profile: its top word holds
  4-6 % (ARGV-ADD, EXPAND-WORDS, EW-ENTRY, NAME-HASH), and the five scripts
  share their top words.

### 18.3 The curve

The generic set (the four families weighed alike), R 0.15, each family's
modelled time (the mean of its workloads); "native" is the native code of
every word chosen, over all images; "net" less the CV8 bodies replaced;
the last column the shell's crossings per 1,000 dispatches:

| C | native B | words | net B | forth | system | rill3 | shell | X/1000 |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 2 | 4,053 | 35 | 3,121 | 0.189 | 0.516 | 0.703 | 0.992 | 5.7 |
| 2 | 8,145 | 66 | 6,417 | 0.189 | 0.328 | 0.499 | 0.943 | 14.5 |
| 2 | 16,352 | 109 | 12,775 | 0.180 | 0.264 | 0.412 | 0.726 | 17.0 |
| 2 | 31,047 | 176 | 24,236 | 0.180 | 0.225 | 0.352 | 0.504 | 17.4 |
| 2 | 65,128 | 281 | 50,734 | 0.175 | 0.212 | 0.342 | 0.250 | 7.7 |
| 2 | 130,990 | 566 | 101,879 | 0.175 | 0.206 | 0.339 | 0.211 | 6.1 |
| 8 | 4,035 | 22 | 3,243 | 0.349 | 0.492 | 0.876 | 1.000 | 0.0 |
| 8 | 8,125 | 40 | 6,497 | 0.349 | 0.406 | 0.863 | 0.902 | 3.8 |
| 8 | 14,896 | 60 | 11,830 | 0.348 | 0.376 | 0.854 | 0.820 | 6.0 |
| 8 | 32,430 | 122 | 25,438 | 0.348 | 0.372 | 0.808 | 0.546 | 6.1 |
| 8 | 64,425 | 208 | 50,737 | 0.348 | 0.370 | 0.806 | 0.282 | 4.2 |
| 8 | 130,487 | 433 | 102,504 | 0.346 | 0.367 | 0.802 | 0.253 | 3.8 |

Per image, chosen on that image's own family (R 0.15, C 2), against
A33's rule ("+50 % in code size and +5 % performance probably not worth
it"):
- **the shell** (image 118,883 bytes): 12.7 KB net, 70 words, 0.504; 25.5
  KB net (+21 % of the image), 106 words, 0.314; 51.1 KB net (+43 %), 186
  words, 0.218 - the whole native shell, for comparison, is 0.11 at 409 KB;
- **rill3** (79,405): 3.1 KB net, 26 words, 0.439; 6.0 KB net (+7.5 %), 56
  words, 0.348, near its ceiling of 0.339 - the scripts' own code;
- **the system** (the kernel, 10,882 bytes, in every image): 3.2 KB net,
  22 words, 0.313; 6.2 KB net, 56 words, 0.214.

If R and C hold, these are three to five times the speed for a fifth to
two fifths more bytes - far from A33's bad case. R and C are the
model's, not measurements: 18.5.

### 18.4 How stable the choice is

A set chosen on one family does nothing for another's own words - the
shell's set leaves rill3 and the system at 1.00 - and shares only the
kernel's: rill3's set brings the system to 0.54 at 64 KB. And weighing the
families alike costs each image: at equal bytes the generic set gives the
shell 0.726 at 16 KB and 0.504 at 32 KB where the shell's own set gives
0.504 and 0.314, and rill3 0.499 at 8 KB against 0.348 - the generic set
spends its first bytes on the families whose time is concentrated. Since
most native bytes are words of one image only, the equal weight matters
only where images share words, the kernel. Hence Q48: the kernel's native
words chosen over the four families alike, the owner's condition for the
Forth underneath, and each image's own words by its own workloads.

### 18.5 Crossings decide the small budgets

The shell's crossings rise to 17 per 1,000 dispatches at 16-32 KB of
native code, where the set's edge cuts through its call graph, and fall to
6-8 at 64-128 KB, as more of each path is native. At C 8, 17 crossings
are 14 % of the CV8 time: most of the gap between the C 2 and C 8 curves
is there. So the first build measures C, and R with it.

### 18.6 What stays CV8, and the design this points to

Ten of the words run here reach their caller's frame - an R> or R@ with
nothing of their own pushed on some path, or a jump to a pushed address -
and stay CV8, never chosen: DEFER (0.78 % of the families' mean), (ABORT")
0.42, (S") 0.33, (DO) 0.32, R-ADD 0.08, (.") 0.03, UNLOOP, C-FOR,
(POSTPONE), (;CODE). A native word never calls them: the native compiler
lays their work in its own forms - S" inline, DO in registers, DEFER as an
indirect call. Data words (variables, constants, DOES> children) are
addresses in native code: no crossing.

On the assembly engine (A47), in outline, each point to be settled by the
build:
- **A native body**: `[NATIVE][pad][machine code]`. A CV8 call to it
  dispatches NATIVE, whose handler calls the code after it and then does
  EXIT's work - one dispatch and a call and return beyond the CV8 call.
  EXECUTE and DEFER reach it the same way, so no caller knows which kind
  it calls.
- **The registers**: native code compiled to the engine's own - the top in
  r12, the data stack under it at r13 (the same model as native.4's rbx and
  r15), CV8's return stack r15 left to CV8 - and its own calls, >R and DO
  on rsp, which the engine leaves free between dispatches. native.4's
  register names become parameters; its DO registers move (r14 is CV8's
  ip). Nothing is translated at a crossing.
- **Native to CV8**: `call` a routine that pushes ip on r15, points ip at an
  `[NRET]` stub, and dispatches the callee; NRET pops ip and returns into
  the native caller.
- **Addresses**: image data rbx-relative (rbx is the image base the engine
  keeps), other native words by rel32 - position-independent, nothing
  relocated at load.
- **W^X** (523: the image is never executed): native code copied at load
  into a region mapped read-execute, a NATIVE body holding its offset, or
  the image's code pages mapped so - the first keeps the image data and
  W^X as it is.
- **The C engine** runs the plain CV8 image; a hybrid image is the
  assembly engine's alone (A47). One source: the builder makes both.

### 18.7 Next

1. The smallest hybrid: NATIVE and NRET in relfasm64, native.4 retargeted
   to the engine's registers, one word made native by hand; R and C
   measured - crossings both ways in a loop, and the word itself.
2. The words 18.3 chooses, built, measured with bench-vm and the layout
   A/B against the plain image, and the curve corrected by the measured R
   and C.
3. Q48's second part: native code for what is compiled after load - the
   Forth programs' words, rill3's scripts - which an ahead-of-time hybrid
   cannot reach.

Caveats: the native sizes of the compiler's own words (CALL,, EXIT,,
NO-PEEP) are the native kernel's versions, which lay machine code; a
hybrid's would compile CV8's. A word's native bytes include what the
native compiler inlined into it.

### 18.8 R measured, and the portable shape (Iteration 951)

**R** - a native word's time per CV8 dispatch it replaces - measured by
tools/native-r.py (bench/reports/native-r-951.txt): each of the knee's
workloads on the native build of its sources against the assembly engine,
20 rounds interleaved, CPU time, the ratio per round, each side less its
own start (about 1 ms either way):

| family | R | range of the workloads' medians |
| --- | ---: | --- |
| forth | 0.197 | 0.111 (the lab's sieve) - 0.309 (ackermann) |
| system | 0.422 | 0.377 (parse.fth) - 0.473 (CORE) |
| rill3 | 0.259 | 0.226 (loop) - 0.280 (calls) |
| shell | 0.088 | 0.081 (loop) - 0.097 (realistic) |

950 guessed 0.15 everywhere: pessimistic for the shell, optimistic for
rill3 and the system. The system's is high in part because the native
kernel's compiler lays machine code where CV8's lays bytecode - CORE
compiles throughout; parse.fth, which mostly interprets, is 0.377. Every
workload's output agreed between the two builds.

Each image's own set with R as measured (native bytes, net of the CV8
bodies replaced, the modelled time):

| image | C 2 | C 8 |
| --- | --- | --- |
| shell | 31.9 KB (net 24.9): 0.268; 65.1 KB (net 51.3): 0.159 | 32.6 KB: 0.438; 64.8 KB: 0.189 |
| rill3 | 4.0 KB (net 3.1): 0.522; 8.0 KB (net 6.0): 0.441; ceiling 0.433 | 7.6 KB: 0.870 |
| system | 4.1 KB (net 3.3): 0.536; 7.7 KB (net 6.1): 0.469 | 7.3 KB: 0.584 |
| forth | 2.0 KB: 0.220 | 2.1 KB: 0.382 |

So C now decides more than R does: rill3's hot words are small and called
constantly - from the scripts' own code too, which stays CV8 - and at a
crossing of 8 dispatches a rill3 hybrid gains an eighth where at 2 it
halves the time. Measuring C is the next step, as 18.7 had it.

**The portable shape** (A48: "keep in mind we want this to run on
different platforms/architectures in the future"). Four rules for the
hybrid, from here on:
1. *The choice is the same everywhere.* Words are chosen by CV8 dispatch
   counts, which are the bytecode's and so every machine's; only the
   native bytes differ by architecture.
2. *A hybrid image stays a CV8 image.* Every native word keeps its CV8
   body, and its native code is carried beside it, per architecture; an
   engine with no native code for its machine - the C engine, any
   engine elsewhere - runs the image as it runs it now. The price: the
   image grows by the native bytes, not the net (the shell's 0.268 costs
   31.9 KB, not 24.9).
3. *NATIVE's contract is the engine's, not x86-64's*: "run this word's
   machine code with the stacks as the engine holds them, then go on as
   EXIT does". An assembly engine for AArch64, or the C engine with a
   per-architecture trampoline, can keep it; the crossing's convention
   belongs to each engine.
4. *The back end is x86-64's alone for now* (A33 b). Another machine's
   needs its own templates and its own R and C measured.

How native code reaches memory - a per-architecture section of the image
built ahead of time, or made at load by a compiler the image carries - is
decided after C is known. The measurement build (18.7, step 1) installs
hand-laid native code at run time over a plain CV8 image, which needs
neither.

### 18.9 The crossing, built and measured (Iteration 952)

*Removed at 957*, the hybrid stopped by the owner's choice (953-955: a complicated and specialized answer
to a flat profile): NATIVE, NRET, CODE-MAP, CODE-SEAL, tests/native/hybrid.4 and its rows are out, the
engine 18,400 bytes again and the kernels the bytes they were at 951. Commit e8227b1 has the mechanism
as described here; tools/native-c.py runs on that tree. The measurements below stand.

**The mechanism**, in relfasm64 (engine/opcodes.tab, engine/relfasm64.4):
- `NATIVE` (0x7A) and a 4-byte distance, written over a word's CV8 body in
  memory - never in an image file (18.8, rule 2). Its handler:
  `movsxd rax,[r14]; add r14,4; add rax,r14; call rax` - the target is
  the operand's end plus the distance - then EXIT's work. The native code
  runs on the engine's own registers - the top in r12, the rest from r13,
  rbx the image base - and returns with rbx, r14 and r15 as it found
  them, so nothing is translated at the crossing.
- Native code runs a CV8 word by calling `cv8_call` with its xt in rax:
  r14 is pushed on the machine stack, the CV8 return stack is given the
  address of a one-byte stub holding `NRET` (0x7C), and the word is
  dispatched. When it returns into the stub, NRET's handler is `pop r14;
  ret`. rax, rcx, rdx, rsi, rdi and r8-r11 are the CV8 code's to change,
  as they are any handler's.
- `CODE-MAP ( u --- a-addr xt ior )` maps u bytes read-write, asked for at
  256 MB so that a rel32 reaches the engine and the image (anything placed
  out of reach is given back, -12); xt is cv8_call. `CODE-SEAL ( a-addr u
  --- ior )` makes them read-execute for good - W^X as 523 has it. The C
  engine answers -21, unsupported, to both, and refuses NATIVE and NRET
  as unknown opcodes.

The inliner never copies a native body - 0x7A is no opcode INL-PLAIN?
or INL-OP accepts. tests/native/hybrid.4 lays native words by hand with
asm64.4: calls both ways, nested both ways (CV8 -> native -> CV8 ->
native -> CV8), by EXECUTE, inside a DO loop, and native code calling
native code through CV8's entry - `asm:hybrid` in the verify, and
`core:hybrid-refused` (-21) on the C engine, which runs everywhere.
Not handled yet: a THROW out of CV8 code that native code called leaves
the native frames on the machine stack, and a ^C (A31's restart) inside
native code; the first hybrid with compiled words must handle both.

**C**, tools/native-c.py (bench/reports/native-c-952.txt): loops of 50
million turns, 20 rounds interleaved, CPU time, differences per round:

| | ns |
| --- | ---: |
| a CV8 call and EXIT, in a loop of one word | 0.43 |
| CV8 -> native and back, one native word | 1.05 |
| a native call and ret | 0.27 |
| native -> CV8 and back (cv8_call, NRET) | 1.04 |
| eight CV8 words in turn: a call and EXIT | 1.18 |
| eight native words in turn: CV8 -> native and back | 2.84 |

A loop of one word hides what costs most: NATIVE's one `call` is shared by
every native word, and with eight in turn its target changes at every
call - 1.67 ns more a crossing than eight CV8 calls. (A loop's own marginal
dispatch is no unit: it is work the processor overlaps, and C divided by
it read 3.0 in one run and 4.0 in the next; the figures here are from the
second, on the committed build, the first within 0.02 ns of them.) In the model's units
- each family's own time per dispatch, 951's CPU times over 950's counts
on the workloads both measured at one size: the Forth programs 0.74 ns,
rill3 0.79, the shell 3.47, the system 4.32 (the last two spend more per
dispatch in their primitives and system calls) - C is 2.26 dispatches for
the Forth programs, 2.12 for rill3, 0.48 for the shell and 0.39 for the
system: 950's C 2, nowhere near its 8 (the curve below took 2.27 and 2.13,
from the first run).

**The curve with both measured** (bench/reports/native-knee-952.txt), each
image's own set; native bytes, which a portable hybrid adds whole (18.8):

| image | native bytes | modelled time |
| --- | --- | --- |
| shell (118,915) | 16.4 KB: 0.432; 32.0 KB (+27 %): 0.247; 65.2 KB (+55 %): 0.148 | the native shell 0.088 |
| rill3 (79,429) | 4.0 KB: 0.527; 8.0 KB (+10 %): 0.446 | ceiling 0.438 |
| system (the kernel, 10,906) | 4.0 KB: 0.527; 8.1 KB: 0.461 | |
| Forth programs | 2.0 KB: 0.221 | their own words |

The generic set, the four families alike, at 32 KB: the Forth programs
0.226, the system 0.478, rill3 0.464, the shell 0.399. A33's bad case was
+50 % for +5 %; these are about +27 % of the shell's image for four times
its speed, if the compiled words cost what the native builds' do.

**Next**: native.4 retargeted to the engine's registers (r12, r13; its
absolute addresses inside an image become rbx-relative, 18.6), a set of
real words compiled and installed at run time over a plain image, THROW
and ^C across native frames handled, and the model checked against the
hybrid's own A/B - the shell first, the words 18.3 chooses. The shared
`call` is a lever if the A/B finds it: a per-word entry would give each
native word its own prediction.

## 19. Machine code made from bytecode as it runs: relfjit64 (Iteration 1018)

Decided by the owner (A59) on 1017's prototype. A third way beside the engines and the native build: a program is
an image of CV8 bytecode, as everywhere, on an engine that can also call machine code, and a translator in Forth
that makes x86-64 code from a word's finished bytecode. `make jit` builds three programs:

| | what it is | what is translated, and when |
| --- | --- | --- |
| `relf-jit` | the Forth system | all of it at the start, then each word as its `;` ends it |
| `relfsh-jit` | the shell | all of it, once 500 simple commands have run |
| `rill3-jit` | rill3 | all of it, the script's own words too, once its loops have turned 1,024 times |

`RELF_JIT` in the environment says otherwise: 0, never; 1, at the start (the tests); for relf-jit 2, new words
alone; for the other two any other n, after n commands or turns (rill3: 1,024 at most). The programs wait
because translating everything takes 7 ms, five times what starting one takes: a short script never pays it.

### 19.1 The parts

- **The engine**: `relfjit64` is engine/relfasm64.4 assembled with JIT-BUILD defined; the lines from `JIT{` to `}JIT`
  are read for it alone, so relfasm64 is to the byte what it was. 464 bytes more. What was added is 952's
  crossing (18.9), mended: `NATIVE` (0x7A) and a distance over a word's first five bytes, `NRET` (0x7C) where
  bytecode returns to machine code, and two escaped primitives - `CODE-MAP ( u --- a-addr ior )`, address space
  for code, `CODE-PUT ( src dst u --- ior )`, code copied into it. No image file holds any of the four.
- **The translator**: forth/jit.4, 13,342 bytes of dictionary, which nothing else needs: a Forth without it is as it
  was. Public words: `JIT`, `TRANSLATE-ALL`, `TRANSLATE ( xt --- )`, `;`, `JIT-ENV`, `>BYTECODE`. Loaded on another
  engine it lies idle: `JIT` does nothing there (the engine is known by where its data stack starts, a cell lower).
- **What starts it**: forth/jit-boot.4, shell/jit-main.4, rill/jit-main.4 with rill/jit-hooks.4, a few lines each. forth/jit-save.4
  has `SAVE-SYSTEM` put the five bytes back first: **a saved image is bytecode, and runs on every engine**.

### 19.2 The code

The machine's return stack is the engine's: `rsp` is its return stack pointer while machine code runs, the
dispatch loop's own kept in a variable. So the guard page under it, THROW, `RP@` and rill3's search for a line
number by return addresses hold as they were, and nothing is translated at a crossing. (952's ran on the C stack,
and a THROW or endless recursion was not handled.) The signal handlers have a stack of their own for it.

- Between calls and jumps the top six items are kept in registers, as numbers or as conditions still in the flags;
  at a call and where a jump lands the top is in r12 and the rest from r13, the bytecode's own convention.
- A DO loop's limit and index are in rbp and r14. Short straight words are laid in line; a jump is two bytes where that
  reaches. shadow.4's locals are saved and restored in runs, one check for each.
- A word that takes its caller's return address (`R>` before any `>R`), or moves a stack, stays bytecode, and so do
  the words that call it; the shell has seven such. An opcode with no case in the translator is run by the engine,
  the word round it still machine code.
- A word that is running as it is translated is changed too: each call it waits for is made to return into the
  code, through a stub that moves what it has on the return stack into the registers. Without that a script's
  own loop would stay bytecode for as long as it runs.
- Where rill3 needs a line number, each call's return address is kept beside the bytecode's (`>BYTECODE`).
- The order: this file's own words first, forty at a time, each lot used to make the next; then the rest. Everything
  in the shell is 944 words of machine code, 225,600 bytes, in 7.5 ms; 460 more words are short enough to be laid in
  line where they are called, or stay bytecode.
- W^X as 523 has it: the code's memory is writable while CODE-PUT copies, executable otherwise, never both.
  Where the system refuses such memory, or there is none left, the programs run on as bytecode.

### 19.3 What it gives

bench/reports/jit-1018.txt; CPU time, medians of twelve interleaved rounds, the start taken off, relfasm64 = 1:

| | C engine | relfasm64 | native build | jit |
| --- | ---: | ---: | ---: | ---: |
| twelve Forth programs | 0.958 | 1 | 0.196 | **0.131** |
| Forth source read and compiled, and CORE | 0.973 | 1 | 0.350 | 0.461 |
| the shell, five scripts of 0.1 s | 1.008 | 1 | 0.085 | **0.225** |
| the same ten times as long | 1.014 | 1 | 0.086 | **0.115** |
| the shell, translated at the start | | 1 | | 0.102 |
| rill3, three scripts of 0.1 to 0.2 s | 1.047 | 1 | 0.233 | **0.183** |
| rill3, translated at the start | | 1 | | 0.125 |

dash is 0.069 on the shell's rows, bash 0.238.

| bytes | C engine | relfasm64 | native build | jit |
| --- | ---: | ---: | ---: | ---: |
| the engine alone | 32,200 | 18,720 | none | 19,184 |
| Forth, engine and image | 43,249 | 29,769 | 59,584 | 46,457 |
| the shell | 130,435 | 116,955 | 336,824 | 131,462 |
| rill3 | 121,725 | 108,245 | 302,800 | 123,175 |

(relf-jit's image has extend.4, pool.4 and save-system.4 besides the kernel and the translator; the others' is the kernel.)

| KB resident, at the start / in use | C engine | relfasm64 | native build | jit |
| --- | ---: | ---: | ---: | ---: |
| Forth | 132 / 148 | 80 / 96 | 112 / 152 | 168 / 220 |
| the shell | 308 / 320 | 256 / 264 | 464 / 476 | 272 / 516 |
| rill3 | 264 / 444 | 208 / 388 | 400 / 584 | 228 / 628 |

*(The native build in these tables is 1018's. Since 1021 it is ahead of the jit on every row: section 20.)*

- **It beats the native build on Forth programs and rill3 and not on the shell.** The native build keeps one item in a
  register, this one six, and loops in registers; but the native shell's kernel is written for it (its own MOVE,
  SCAN and the like), and it has the shell's words chosen for in-lining over many iterations.
- rill3 gains most against its native build because there a script's own words, made as it runs, are translated too.
- Reading Forth source is slower than native: short words that end at once, and a translation for each `;`.

- *(1022)* **The shell takes 0.84 of the time it did**, a script of a second an eleventh of relfasm64's: SIGNALS-PENDING, asked
  at every command, looked through 64 flags to find none - one flag says so now (0.93) - and MOVE FILL COMPARE SCAN CTABLE-FIND
  CSTRLEN are the native build's (engine/strings64.4, one source for the three). What the engine does for the jit's shell now is a third
  crossings between bytecode and machine code. The engine is 19,672 bytes, relfsh-jit 131,966.

### 19.4 How it is checked

`make verify`, the jit: rows: the shell's suite translated at the start and again after three commands (a running shell
changed under itself), the differential cases, the pty transcripts, mrsh, POSIX, both fuzzers of the shell; rill3's suite at the start
and after two turns; the terminal's; tests/jit/run - CORE and what CORE does not ask, in the three modes against
the C engine, an image saved with machine code running, run on the three engines, no memory writable and executable;
and tools/jit-fuzz.py - programs of random words (stack, loops, jumps, calls, CATCH, locals, strings), the same
output wanted from the C engine and from relf-jit's modes. `sh tools/gen-opcodes.sh --check` compares
the translator's tables with engine/opcodes.tab. By hand: tools/cm-fuzz.py has rill3-jit among the engines it compares, and
`RELF_JIT=2 python3 tools/shfuzz.py N SEED ./relfsh-jit` sets the shell against dash and bash (6,700 and 2,900 programs at
1018, nothing found).

### 19.5 What it is not

x86-64 alone: elsewhere the same images run as bytecode. The stacks' overflow is caught as on relfasm64, by the guard
pages; an underflow inside a word is not, as there. An opcode added or changed must be taught to forth/jit.4: the check
above fails until it is.

### 19.6 Beside the lab's JITs (Iteration 1019)

forth-vm-evolution searched for Forth virtual machines, and four of its ten winning designs translate at run time too. Here
they are as of its 779, each its own engine in C and its image; relfsh and rill3 on them through port/. CPU time, relfasm64 =
1, all in one session; the engines' bytes stripped. The native build is 1019's, before section 20.

| | relf-jit | native build | best-all-round | fastest-x86-64 | fastest-x86-32 | small-jit |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forth programs (the eleven all run) | **0.151** | 0.210 | 0.283 | 0.282 | 0.277 | 0.348 |
| of them the six the lab did not select on | **0.136** | 0.201 | 0.298 | 0.295 | 0.277 | 0.366 |
| Forth source read and compiled, CORE | 0.458 | 0.350 | **0.098** | 0.110 | 0.105 | 0.259 |
| the shell, scripts of 0.1 s | 0.223 | **0.087** | 0.237 | 0.245 | 0.243 | 1.395 |
| the shell, of a second | 0.119 | **0.086** | 0.233 | 0.235 | 0.234 | 1.398 |
| rill3 | **0.180** | 0.232 | 1.180 | 1.327 | 1.386 | 1.503 |
| Forth, bytes | 46,457 | 59,584 | 45,180 | 41,745 | 35,655 | **27,793** |
| the shell, bytes | **131,462** | 336,824 | 208,360 | 204,928 | 198,856 | 177,064 |
| the shell in use, KB resident | 516 | 484 | 828 | 824 | 680 | **456** |

(The Forth programs' rows keep each system's start in, as 1003's did: relf-jit's is 4 ms longer.) The idea is the same: bytecode in the image,
machine code in memory. The lab's translator is C, in the engine, and copies a piece the C compiler made for each operation, with
variants for up to three stack items in registers; it translates a word at its first call, all or nothing. relf's is Forth, beside the engine, and makes each instruction for what it knows of the stack
there: six items and a loop's counters in registers, numbers and conditions carried on, short words in line; and it takes a whole
image, running words included. The lab's reads source four times as fast, by primitives relf has chosen not to have (A58).

## 20. A code generator that sees the whole definition (Iteration 1021)

At 1018 the translator of section 19 beat the native build on Forth programs and rill3, with code made in milliseconds against
code built ahead. The owner asked why it uses the registers better, and whether the native build could. The audit (1020,
notebook drafts/native-audit-1020/) found the answer in how the two compiled, not in what they knew: the native compiler laid
each primitive's instructions as it was read, one cell in a register, and mended what was behind it with folds,
where the translator keeps what it knows of the stack and lays an instruction only when it must. So the native
build now has a generator of that kind in place of its compiler, and the kernel's own words are made by it too.

### 20.1 How it works

forth/native-gen.4, one file compiled twice: on the host for the cross compiler (forth/native.4), and into the kernel
(forth/kernel-native.4 is what calls it there).

- **A definition is a list until its `;`.** COMPILE, LITERAL and the compiling words add tokens to it. `;` makes the list
  machine code, two or three times over: the first pass lays every jump long and tells which are short, and which loops are.
- **The top of the stack is a model**: up to six items, each a register with an offset, a number, a condition still in the
  flags, or a cell of memory not read yet. An operation works on the items; the code is written only where one has to be in a
  register. At a call, and where jumps land, the model is written back to the convention: the top in rbx, the rest from r15.
  A loop's index and limit are in r14 and r13, as since 630.
- **A call in last position is a jump**, but for RECURSE - endless recursion must run out of stack and say so - and where
  a script's lines are looked up by return address (rill3).
- **A word of at most twelve cells of list is copied** where it is called, its list and not its code, so it is made for what is on the
  stack there. Twelve is the knee, measured on the prototype: at four the shell is 12 KB smaller and 24 % slower, at twenty-four 12 KB larger and 5 %
  faster. The lists live as long as the process: a saved system keeps none.
- **A primitive's body begins with its token** (EB 08, eight bytes, then code for who EXECUTEs it), which COMPILE, lays; there
  is no table. The folds, the templates and the table of relative fields are gone.
- Strings are in the data's region, their address and length two numbers to the model. A loop of at most 64 bytes begins at a multiple of
  16; others are not padded.
- MOVE, FILL, SCAN, CTABLE-FIND and CSTRLEN (native-rt.4) work on 16 or 8 bytes at a time, and none starts with a `rep`
  instruction for a short string. They are about a third of what the shell gains.

### 20.2 No memory both writable and executable

Until 1021 the image was one segment to read, write and execute; under PR_SET_MDWE, which some hardened systems set, the
native shell died at its first instruction. Now the file asks for the code to be read and executed, the room behind it and the data
to be read and written.

- **HERE is the data's, always.** `,` ALLOT WORD PAD write there. Only headers and finished code go where code is, through
  the compiler's words (DATA-OFF, DATA-ON). Shared sources that want the address of the next definition's code say CODE-HERE.
- **A page of code laid at run time changes sides when it is used.** It is writable first; the first jump into it faults, and
  native-sig.4's trap handler makes it executable; laying more code on it faults, and it is writable again. All of CORE
  changes pages 300 times. A program that writes into the page of code it is
  running on gets that page both ways, where the system allows it.
- **Words defined at run time run where the system forbids making memory executable, too** (1022; at 1021 they did not, and
  rill3-native, which compiles its scripts, ran none there). When the change is refused - by PR_SET_MDWE, or by a filter of system calls, as
  systemd's MemoryDenyWriteExecute has done - the handler writes the page into a file in memory (memfd_create) and maps that
  in its place, to read and execute: still never writable and executable at once, and private, so a forked subshell has
  its own. CORE, the shell's and rill3's suites and the fuzzers pass under both. An ordinary system never gets that far.
- systemd's manual advises who wants no generated code at all to refuse memfd_create as well. There the shell still runs, and a
  word made at run time does not: it says `this system does not let a program run code that it makes`, and the command
  fails. The bytecode programs - relf64, relfasm64, relf-jit, which then stays bytecode - are whole there: they need no such memory.
- The headers are 288 bytes with the code right behind them; they had a page. What is left of padding is what the file needs for
  the data to begin on a page: 2 KB on average.

### 20.3 What it gives

CPU time on x86-64 in one session, start-up taken off; the native build of 1019 = 1.

| | native, 1019 | **native, 1021** | jit (19) | dash | bash |
| --- | ---: | ---: | ---: | ---: | ---: |
| the shell, five scripts of tests/bench-vm run ten times as long | 1 | **0.54** | 1.91 | 0.80 | 2.79 |
| twelve Forth programs | 1 | **0.64** | 0.68 | | |
| Forth source read and compiled | 1 | **0.85** | 1.32 | | |
| CORE | 1 | **0.85** | 1.16 | | |
| rill3, three scripts | 1 | **0.53** | 0.78 | | |

| bytes | 1019 | **1021** |
| --- | ---: | ---: |
| the kernel, native-kernel | 59,584 | **56,336** |
| relfsh-native | 336,824 | **258,904** |
| rill3-native | 302,800 | **234,394** (238,490 since 1022) |

| KB resident, at the start / in use | 1019 | **1021** |
| --- | ---: | ---: |
| Forth, a benchmark compiled | 112 / 148 | 112 / 196 |
| the shell | 468 / 488 | **396 / 408** |
| rill3 | 400 / 584 | **384 / 576** |

A short script gains too: 100 turns of a loop with a function and a `case` in it take 1.0 ms (dash 1.9), 10,000 turns 14 ms
(dash 18). Forth takes more memory while it compiles: the list, the labels and the code in the making, and the
lists kept for copying. They are given back before a system is saved.

### 20.4 How it is checked

The native: rows of `make verify`, as before, and two new ones: native:fuzz, 1,000 programs of random words (tools/jit-fuzz.py with a
kernel named) whose output must be the C engine's; and native:wx (tests/native/run-wx), the segments' flags, the process's own
map after words are defined and run, and the shell, CORE and rill3 where the system forbids such memory, three ways (1022). The kernel built by itself is still, to the byte, the
kernel built by CV8 (native:self-built) - a strict test of the generator, since it compiles itself there. At 1021 besides: 15,000
random programs, 700 random scripts against dash and bash, 2,000 arithmetic expressions, 400 mutated rill3 scripts on
four engines - nothing found.

### 20.5 What was tried and left out

Longer copying (above). The data stack's pointer in rsi and the top in rax, for shorter instructions: 9.5 KB by estimate,
for every assembly routine rewritten. Equal strings laid once: 0.8 KB. The code mapped twice, writable at one address and executable at another, so that
no page changes sides: such memory is shared by a forked child, and a subshell's definitions would write over its parent's.
