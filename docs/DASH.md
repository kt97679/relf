# DASH.md — this shell and dash

dash 0.5.12, the Ubuntu package on the development machine, is the
reference this shell is measured against: the differential suite, the
construct matrix and both corpora compare with it, alongside bash. This
file is where the comparison stands (§1), how dash runs a script, read
from its source (§2), and what was taken from it and what was not (§3).

## 1. Where this shell stands (measured at Iterations 1009 and 1011)

### Correctness

| suite | this shell | dash |
|---|---|---|
| yash 2.56.1's POSIX tests | **1761 passed**, 14 failed | 1650 passed, 125 failed |
| busybox's ash tests | **259 passed**, 98 failed | 233 passed, 124 failed |
| differential cases (against bash and dash) | 132 of 132 | - |
| construct matrix | 421 passed, 1 inconclusive | - |
| POSIX, mrsh | 47 and 20, none failed | - |

Every case of yash's that dash passes, this shell passes. Three of
busybox's it does not: `signal1`, a race; `var_leaks`, a deliberate
choice (below); and `subshell`, where `(trap)` lists the traps the parent
has, as XCU trap has it since POSIX.1-2024, and as bash and yash do;
busybox does that in `$(trap)` alone, dash nowhere. Neither corpus shows
a crash or a hang.

### Features

All the POSIX special and regular builtins, including `fg` and `bg` with
real job control. Of dash's `set -o` options this shell has `allexport
errexit ignoreeof monitor notify noclobber noexec noglob nounset verbose
xtrace`, and not `vi`, `emacs`, `privileged`, `nolog` or `debug`
(`interactive` and `stdin` are invocation flags in dash's list).

What it has that dash 0.5.12 does not: from POSIX.1-2024 `$'...'`, `set
-o pipefail` (Iterations 473-474), `;&`, `read -d`, `trap -p`, `cd -e`
and `test`'s `<` `>` (1008); a line editor with history, prompts with
`\j` and `\D{format}`; and `forth`, which drops into the system the shell
is written in.

Where it follows bash rather than dash, deliberately - each is recorded
in GOALS.md with its reason:

- `echo` does not process backslash escapes, as in bash; dash's does.
- `a=b exec 1>&1` exports `a`, as bash does.
- For a special builtin, a function or an external command, prefix
  assignments are expanded before the redirections are performed, as in
  bash; dash follows XCU 2.9.1's order, which this shell follows only
  for a regular builtin (EXPANSION-ORDER.md).
- `return` outside a function, in a loop, reports and carries on.

Where it follows ksh93, mksh, yash and POSIX rather than either:
`command -v ./x`, and a program found in a relative directory of PATH, are
answered with an absolute path (1011). And `printf` has no `%f`, `%e` or
`%g`, which POSIX leaves open and every other shell takes: 12 of 26,000
scripts of 111 public projects use one (QUESTIONS.md, A57).

And one where it follows dash rather than busybox's ash: a
here-document line that joins to exactly the delimiter does not end the
document.

### Speed

`tools/op-bench.py 5`, and `tools/op-bench.py 5 relfsh-native`: each
operation in a loop, CPU time of the shell and its children, per
operation, the empty loop subtracted from the rest.

| operation | dash µs | bytecode (relfsh) µs | native (relfsh-native) µs |
|---|---|---|---|
| an empty loop iteration | 0.92 | 11.7 | 0.56 |
| `x=abc` | 0.02 | - | - |
| `y=$x$x`, x unset | 0.02 | 3.3 | 0.07 |
| `y=$((i*3+7))` | 0.12 | 6.3 | 0.20 |
| `y=${PWD#/}` | 0.08 | 4.5 | 0.12 |
| a function call | 0.11 | 2.6 | 0.08 |
| `true` | 1.11 | 0.49 | 0.42 |
| `echo hello > /dev/null` | 2.6 | 5.1 | 1.7 |
| `/usr/bin/true` | 810 | 872 | 870 |
| `y=$(echo x)` | 157 | 161 | 125 |
| `y=$(/bin/true)` | 918 | 886 | 887 |
| `/bin/true \| /bin/true` | 1,817 | 1,805 | 1,758 |

("-": too small for the subtraction to show.) `tests/bench-vm/realistic.sh`, a
script of the ordinary kind - functions, `case`, parameters trimmed -
takes dash 2.3 ms, relfsh 19 (55 at Iteration 1007), relfsh-native
1.35 (2.0-2.4 until 1021), bash 6.6.

On the bytecode engines, then, what a shell does itself takes 10 to 30
times dash's time - 25 to 120 at Iteration 491, more than half of the
difference made at 1008 and 1009 (PERFORMANCE.md). The native shell is
ahead of dash on whole scripts, at two thirds of its time (NATIVE.md 20):
a loop's turn, a command and a function call take less, an expansion or an
arithmetic by itself up to three times dash's. Whatever starts a process costs the same
everywhere. Cheaper: `while read -r line` over a file of 100,000 lines
takes dash 0.35 s, a call for each byte; relfsh-native 0.08, reading a
block and seeking back to where the line ended (1010).

### Size and startup

    dash                              129,648 bytes, with the C library outside it
    relfshasm64, the assembly engine  117,459
    relfsh64, the C engine            130,515
    relfsh-native                     258,904
    relfsh-jit (NATIVE.md 19)         131,966, its machine code made in memory

    startup, -c :     dash 1.40 ms   relfsh64 0.80   relfsh-native 0.65   bash 1.80
    dirty memory, waiting in `read`:   148 KB         276                 168          388
    resident:                        1,888 KB         308                 400        3,480

All three of this project's are static files that need nothing else.

### What that adds up to

- **Interactive use, and scripts that mostly run programs** - build
  wrappers, init scripts, `configure`: no difference to see.
- **Scripts that do heavy work in the shell itself** - long `while
  read` loops, parsing in pure shell: the bytecode shell is 10 to 30
  times slower than dash there, and the native one takes two thirds of
  dash's time.

Beyond that, what this shell offers is being one you can open: the whole
implementation is readable Forth that rebuilds itself from its own image,
and `forth` drops into it live.

## 2. How dash runs a script

**Input** (`input.c`). The script is read in `BUFSIZ` blocks (8 KB) and
handed to the lexer a character at a time (`pgetc`). Alias values are
pushed in front of the input as strings (`pushstring`). dash reads
standard input in blocks too, so a script fed on stdin whose commands
`read` the same stdin sees a different position than POSIX intends:
`printf 'read x\necho "got [$x]"\nhello\n' | dash` prints `got []`,
while bash and this shell - reading a line at a time - give `read` the
second line, as POSIX says, and run only `hello`.

**The main loop** (`main.c`, `cmdloop`). Set a stack mark, `parsecmd`
one complete command, `evaltree` it, `popstackmark` - the tree and every
temporary string of its expansion are freed at once. This is the loop
`tree.4`'s `TREE-RUN` now has.

**Memory** (`memalloc.c`). A stack allocator: `stalloc` bumps a pointer,
`setstackmark`/`popstackmark` release everything since the mark. Growing
strings are built at the top of the stack (`STARTSTACKSTR`, `stnputs`,
`grabstackstr`). A function's tree is copied into malloc'd memory when it
is defined (`copyfunc`). This shell's arena, offset-addressed and reset per
command, and its per-function copy of the body's range, are the same idea.

**The parser** (`parser.c`, `nodetypes`). Recursive descent into nodes:
`NCMD` (assignments, words, redirections), `NPIPE`, `NREDIR`,
`NBACKGND`, `NSUBSHELL`, `NAND`, `NOR`, `NSEMI`, `NIF`, `NWHILE`,
`NUNTIL`, `NFOR`, `NCASE`/`NCLIST`, `NDEFUN`, `NNOT`, and a word node
`NARG`. Reserved words are recognised only where the grammar asks
(`checkkwd`). So far this is `tree.4`'s parser. The difference is the
word:

**Words are encoded at parse time.** `NARG.text` is not the word as
written. `readtoken1` rewrites it with control bytes (`parser.h`):

| byte | meaning |
|---|---|
| `CTLESC` | the next character is quoted |
| `CTLVAR` *type* *name* `=` ... `CTLENDVAR` | `$name`, `${name-word}`, `${name#pat}`, ...; *type* says which |
| `CTLBACKQ` | a command substitution; its commands are ALREADY PARSED, in `NARG.backquote` |
| `CTLARI` ... `CTLENDARI` | `$((...))` |
| `CTLQUOTEMARK` | a double-quoted region starts or ends |

Quote removal, quoting of pattern characters, the boundaries of every
expansion, and the parse of every `$(...)` are decided once, when the
command is read.

**The expander** (`expand.c`, `expandarg`/`argstr`). One pass over the
encoded word: `strcspn` finds the next control byte, `stnputs` copies the
literal run before it, and a control byte dispatches to `evalvar`,
`expbackq` (which runs the pre-parsed node list) or `expari`. Field
splitting does not look at characters as they are emitted: the expander
records which output regions came from unquoted expansions
(`recordregion`) and `ifsbreakup` splits only those, afterwards.
Pathname expansion (`expandmeta`) works on the result, where `CTLESC`
still marks what was quoted.

**The evaluator** (`eval.c`). `evaltree` switches on the node type.
`evalcommand` expands the words and assignments, finds the command, and:
a builtin runs in-process with buffered output; a function runs its
copied tree; an external command is started with `vforkexec` - vfork and
exec. When the shell is in a child whose only remaining job is this
command (`EV_EXIT`: the last command of `sh -c`, of a subshell, of a
pipeline stage or a command substitution), it execs without forking.

**Lookup.** Variables: a 39-bucket hash table (`var.c`, `hashvar`).
Commands: a 31-bucket table (`exec.c`) holding functions, builtins and
external commands with the index of the `PATH` entry they were found in,
so a command is searched for once. Builtins: `bsearch` in a sorted table.

**Arithmetic** (`arith_yacc.c`). Recursive descent over the text, at
every evaluation - not cached.

**Builtins** (`builtins.def.in`): 38 names - `.`, `:`, `[`, `alias`,
`bg`, `break`, `cd`/`chdir`, `command`, `continue`, `echo`, `eval`,
`exec`, `exit`, `export`, `false`, `fg`, `getopts`, `hash`, `jobs`,
`kill`, `local`, `printf`, `pwd`, `read`, `readonly`, `return`, `set`,
`shift`, `test`, `times`, `trap`, `true`, `type`, `ulimit`, `umask`,
`unalias`, `unset`, `wait`.

At this reading, Iteration 268, this shell had 23 of them; it has them
all now.

## 3. What was taken from dash, and what was not

Iteration 268's reading ended in six recommendations, in order of payoff
for effort. Five were taken:

1. **Builtins** for `echo`, `printf`, `true`, `false` and the rest
   (269): `echo` went from 838 µs, a fork and an exec, to microseconds.
2. **Exec, don't fork, in a child with one command left** - dash's
   `EV_EXIT` - for the last command of a substitution, a pipeline stage,
   a subshell, a background job and `sh -c` (269; the last stage of a
   background pipeline at 449).
3. **A command-location cache**, cleared when `PATH` changes (269).
4. **A hashed variable table** (272).
5. **Words encoded at parse time and expanded in one pass** (273-283):
   the lexer records quoting, references and substitutions, and the
   expander copies literal runs in bulk. Since 1009 words are expanded
   straight from the tree's nodes, as `expandarg` does it, and a character
   that came from an expansion is known by a byte beside it, where dash
   has regions.

Not taken: **`vfork` or `posix_spawn`**, about 75 µs per external
command. A Forth VM cannot safely run in a vfork child, so it would be
an engine primitive that forks, applies the redirections and execs in
C - larger than it looks.

Not worth taking: dash's block reads of standard input, which are wrong
for `read` (§2); its uncached arithmetic; and its stack allocator, whose
job this shell's per-command arena and retired buffers already do.

## PATH: no empty entry means the current directory (A29, Iteration 562)

dash, following POSIX, searches the current directory for an empty PATH
and for every empty entry in one - leading, trailing or doubled colons
(POSIX calls these a legacy feature and asks portable scripts to write
`.`). relf does not: only an explicit `.` searches it. A command in the
current directory shadowing a system one, through a stray colon, is the
danger the user named (A29). A deliberate difference, tested in
tests/shell/run-default-path.

## `\"` inside backquotes in a here-document (Iteration 565)

`` `echo \"x\"` `` in an unquoted here-document: dash prints x - the body
expands as if in double quotes, where a backslash-quote in backquotes
becomes a quote - and bash prints "x". relf follows dash.

## PWD with a . or .. component, from the environment (Iteration 573, A32)

`cd /d; env PWD=/d/. sh -c 'echo $PWD'`: dash and bash print `/d/.`,
this shell `/d`. XCU 2.5.3 keeps the environment's PWD only when it is
absolute, names the current directory, and has no component that is dot
or dot-dot - "Otherwise, the sh utility sets PWD to the pathname that
would be output by pwd -P". Both references check only that it names the
directory. This shell follows the standard's text; such a PWD is rare,
and the choice is one condition in INIT-PWD. tests/shell/run-pwd-startup
holds both checks.

