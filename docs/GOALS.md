# GOALS.md — RelF self-hosting project

Stable reference document. Changes rarely, and only when the project's
actual direction changes — not a log. For "what happened and when," see
`PROGRESS.md` instead. Read this file first when starting a new session;
it's meant to make that possible without re-reading full chat history.

## What this is

A refactor of RelF (Kirill Timofeev's SOD32-derived Forth VM,
https://github.com/kt97679/relf) working toward:

1. **Full self-hosting** — eliminating every external dependency until
   the system compiles itself, including its own engine, not just its
   own Forth-level dictionary/image (which it already does, via
   `cross.4th`/`extend.4`).
2. **Eventually, JIT/AOT native-code generation** for speed, built as a
   natural extension of the same self-hosted compiler machinery, not a
   separate C-based subsystem.
3. **Minimalism and simplicity as the top priority** — above raw
   performance, when the two trade off against each other. In Unix's
   words and suckless's: each thing does one job and does it well; what
   crosses to a person or another program is text that reads back; less
   code, its size a budget; nothing added that something already does.
   kit/prompts/32 is the table that checks it before anything is added
   (Iteration 982, at the owner's word).

## How this file is kept

Questions to the user live in QUESTIONS.md, not here and not only in a
reply: when a reply asks something, the question is written there in
the same iteration, and an answer moves it to "Answered" with where
the decision went (the user's request, Iteration 514).

This file is the PRESENT: what the project is for, what is open now,
what was decided and why, and what has been tried and rejected. How it
is built is `README.md`; how it is checked, `CHECKING.md`. The past is
`PROGRESS.md`, one entry per iteration, append-only. When a section here
stops describing the present - a snapshot of where things stood, a
"next" list that is done - it is deleted, not kept: the history is
`PROGRESS.md` and git. (Such sections used to move to
`attic/docs/GOALS-HISTORY.md`; the attic went at Iteration 489, and 493
removed the last of them from here, two-thirds of the file.) How the log
and the register below are used, and why, is
`kit/prompts/12-progress-log.md`.

## Open now

The one current queue. Worked in order of severity
(`kit/prompts/13-severity-first.md`): crashes and hangs, then wrong results
ordinary scripts hit, then edge cases and wording.

1. **No known crashes.** The fuzzer's last findings - `printf` and
   `kill` with no arguments, and the job table past 64 jobs - were fixed
   in Iteration 426. Run `tools/crashfuzz.py` after any change to the
   parser, the expander or the job code. (950: rill3's compiler read the
   cell before its node block after a `\` continued a script's first
   command - SET-FIRST? - and faulted in 5-7 % of runs on relfasm64 and
   rill3-native, where randomization left the page below unmapped; fixed,
   and tests/cm's `# repeat N` runs such a script again and again.)
1c. **The order of a simple command's expansions**: stages 1 and 2 done
   (480, 482) - both yash cases pass. For a special builtin, a function
   and an external command this shell still expands assignments before
   redirections, as bash does and dash does not; the measurement and the
   costs are in EXPANSION-ORDER.md. Worth doing only if something asks.

   (Resolved and removed in 469: line continuation in yash's torture
   cases - 456, 457, 460; `export NAME` with no value - 469; `${#a}`
   split by IFS - 450. PROGRESS.md has each.)
5. **`a=b exec 1>&1` exports `a`**, as bash does and dash does not
   (424). Behaves like bash; low priority.
5b. **`return` outside a function, in a loop, repeats its error forever**
   (found by the fuzzer, 426). POSIX leaves it unspecified; bash reports
   and carries on, as this shell does, and dash leaves the script. The
   owner's choice, 1011 (QUESTIONS.md, A57): it stays.
   (5c, a script descriptor in the shell's spare range overwritten, is
   fixed in 486 with the DUP-FROM primitive: F_DUPFD_CLOEXEC.)

6. **Prompt escapes**: `\D{format}` and `\j` came in 476. `\v` and
   `\V` stay as written on purpose - they are bash's version - and so
   does `\l`, which would need a readlink primitive in the engine.
6b. **`$-` shows no `i` in an interactive shell** - done in 713: s, m
   and i as dash shows them ([si] for -i on a pipe, [smi] at a terminal),
   tested in run-options and the interactive suite.
7. **Speed on busybox's many_ifs**: 12 s against dash's 7.5 (423),
   profiled in 451 and FLAT - `(LOOP)` 5.6%, EXPAND-WORDS 4.8%, nothing
   else above 2.6%. No cheap win; it is the interpreter, which is
   PERFORMANCE.md's standing question. Do not re-profile this workload
   expecting a hot spot. But see the next paragraph.
   **In-process work has drifted about 1.8x slower** since Iteration 268:
   an empty loop iteration is 61 µs where it was 34.5, on a machine
   where dash still measures 1.4 (DASH.md §1, found at 492). Bisected at
   495 (PERFORMANCE.md): steps between 268 and 360, flat since; the
   largest, 341's scan of literal words for pattern marks, is cheaper
   now, and there is no single cause left to remove - that much is the
   price of those iterations' correctness, as with many_ifs.
   **Two levers were never tried** (found at 496, in PERFORMANCE.md's
   list from 292): `I`, `(LOOP)`, `(+LOOP)` and `(?DO)` are colon
   definitions, 7.6% of an empty loop iteration's dispatches, and could
   be engine opcodes like the tiny words of CV8.md 6.4; the tree's field
   reads `X@`/`XF@`, 4.1%, could be primitives. Price each first
   (`kit/prompts/10-price-before-refactor.md`): a direct opcode moves the
   map by one (CV8.md 2.2).
8. **`intr-at-prompt` loses a race under full-suite load** (406, again
   in 423): passes alone, fails about one verify in five on one CPU.
   (8b, the intermittent `wait-job-status-345.sh`, is resolved in 470:
   the varying shell was BASH, which drops a finished job and answers
   127 when it reaps before `wait %%` runs. The case's named jobs sleep
   a moment now; the finished-job reading is asserted on its own.)
8c. **intrfuzz case 4 (seed 598) gave no answer once, on fury** - closed
   in 715: tools/intrfuzz-stress.sh on fury at 714, sixteen fuzzers at
   once on sixteen cores, 4,800 cases across the three shells (case 4's
   seed 15 times): 0 failures (bench/reports/intrfuzz-stress-fury-
   20261006T1228Z.txt). Not reproduced; the fuzzer reports the failed
   line's status if it ever comes back. (711-712:
   a ^C waiting at the prompt is the editor's first look, and probes that
   send one there - from another process, and during the prompt's own
   $(...) - find it taken; the survival 711 described would need a wait in
   the prompt path setting it aside, not found; prompt-probe.py now guards
   both routes; tools/intrfuzz-stress.sh, 713, is the run to make on
   fury's cores) (658,
   its first pack's verify, on relfsh - the C engine). After ^Cs into an
   include whose file loops, the prompt came back each time and `echo`
   answered, but `forth 'DEPTH . CR'` printed nothing - as if a ^C held
   from before threw at its start (606's route; 617's hold). Not
   reproduced on the one-CPU VM: five runs of the 20 cases, 0 failures;
   fury's sixteen cores let the shell and the fuzzer overlap. Its rate
   (659): on fury, ten runs alone, 0 failures - the one was inside a
   full verify; here five more under two CPU hogs, 0. Rare, and so far
   only inside verify. The report could not say whether the line was
   stopped or ran silent: intrfuzz now asks the shell for the failed
   line's status (130, a ^C stopped it; 0, it ran and printed nothing),
   so the next occurrence names which. Fury's next pack (663, at 662)
   passed it: 1 failure in 12 runs there.

**The user's ideas, to try (recorded at 682, in the user's order).** Each
is measured as CV8's items are: tools/cv8-ledger.py for CV8's speed and
bytes against a base, the native A/B (tools/bench-vm.py) and
tools/native-written.py for the native shell, and docs/CV8-LEDGER.md for
the account of what each gained and cost.

9. **Why the native shell is as big as it is, and what can shrink it
   without costing speed.** The native shell is 452,912 bytes - 432 KB of
   code and 18.7 KB of data - where CV8's asm shell is 141,572 with its
   engine. Known contributors, none yet measured on their own: x86 code is
   wider than CV8's one-byte tokens (a push is 8 bytes, a call 5, a
   literal 5-10); inlining (646, 651) copies bodies into callers; S"
   inline (666) lays the string at each use; a CREATE's 24-byte stub;
   locals' save and restore sequences. First, a native image-budget -
   tools/image-budget.py's split for the native image: per word, and by
   kind (inlined copies, calls, literals, stubs, headers) - then each
   shrinking priced with the A/B: shorter encodings, outlining cold
   paths, an inlining threshold that weighs size. **686:** the budget
   exists (tools/native-budget.py, NATIVE.md 14) - the stack traffic is
   42 % of the code; literals at their shortest would save 16.6 KB,
   forward branches in rel8 10.7 KB, a stack register needing no
   displacement 20.1 KB. Literals first: one word. **689:** literals
   at their shortest kept - judged by tools/native-ab-layouts.py (688),
   which builds each side over four layouts, since a smaller image moves
   the hot code and a one-layout A/B cannot tell that from a cost. **692:**
   the user's ruling - inside the A/B's floor (about 2.3 % here) counts
   as not slower. 0 by xor kept under it (-3.5 KB of code); the safe
   forward branches built and set aside - 605 shrunk, 2.4 KB, but the
   shrinker in Forth is 2.2 KB of the kernel (NATIVE.md 14). **693:** the
   whole of them: a table of every relative field, REL-FIX in assembly -
   2,636 branches shrunk, the shell's code -5.4 KB net of the shrinker's
   3.4 KB; over layouts 0.954-1.002. **694-697:** the kernel's own
   literals by the cross compiler (-2.8 KB), the shrinker in assembly
   (-1 KB), and the data stack in r15, which needs no displacement byte
   (-10.9 KB); 698 a CREATE stub in 17 bytes (-5.8 KB). The native shell
   452,912 -> 420,200 bytes since 686.
10. **Genetic programming or randomized search over the compilers'
   choices** - for CV8, faster without a larger image; for the native
   shell, smaller without being slower. The compilers' choices made
   knobs first (inlining thresholds, which peepholes fire, encodings,
   the order of words), then a search over them with the hard limits as
   constraints. The cost to plan for: each candidate is a build and a
   benchmark (a ledger run is 2-3 minutes here), and the VM's noise is
   about 5 % at 5-7 rounds - so the search needs few, well-chosen knobs
   and its winners confirmed by an A/B with more rounds, then by fury. **700:**
   one knob at a time - a search over many could not tell its candidates
   apart at a 2.3 % floor. The native inliner's limit swept 8-128:
   32 kept (-3.3 KB, inside the floor), 128 larger and slower, 8-24
   slower. NATIVE.md 15. **701:** CV8's inliner limits swept the same
   way (CV8-LEDGER.md): nothing faster at equal size; 3 instructions and
   6 bytes kept, the CV8 shells 1,648 bytes smaller at the same speed. What
   is left to sweep is mostly on/off switches for folds already measured
   to pay; each would cost a run to learn what is known.
11. **The Forth sources reviewed for words that can be simpler or
   shorter** - kernel.4, extend.4, the shell's sources - with speed not
   lower and the image not larger. Tools that exist: dead-words.py
   (unused words), dup-scan.py (logic repeated across definitions,
   509's audit), image-budget.py (where CV8's bytes go), PROFILE_CALLS
   (681: which words are called most - simplifying a hot word pays twice).
   Each change through the ledger, its bytes and its A/B. **700-702,
   where it stands:** dead-words.py finds nothing truly dead; dup-scan.py's
   73 shared runs are pairs, and factoring one pays natively (a dozen
   words are 150-300 bytes of machine code) but barely or not at all in
   CV8, whose bytecode is so dense that a header and two calls outweigh a
   short run - 702 factored three on cold paths (CV8 -32 bytes, native
   -160) and took out a fourth that grew CV8. The hottest words by CV8's
   profile - NAME-HASH, ARGV-ADD (eight parallel arrays filled per
   argument), EXPAND-WORDS, EW-ENTRY, FIND-SHVAR - cost what their data
   structures ask: shortening them is a redesign, not a simplification.
12. **The native back end's improvements CV8 does not have yet** (716,
   captured; CV8-LEDGER.md 716 has the whole list, with each one's share
   of the realistic script's 18.4 million dispatches). New instructions,
   waiting for forth-vm-evolution's results, since they are the
   instruction set it searches: XF@ and XV@ (4.9 %, priced at 710), DEFER
   (2.5 %), (+LOOP) (1.7 %), PICK (1.5 %), fused pairs - a compare with
   its branch, OVER with an op, DUP 0= IF, more ops taking a literal
   (about 8 %, given up at 536, QUESTIONS.md A15). Outside the instruction
   set, free to go when chosen, each priced first by doing its work
   twice: 681's constants and 683's inlining in the cross compiler, for
   the kernel's own words; a CREATE'd word's address as a literal; `LIT n
   -` as ADD-IMM8 with -n; the asm engine's handlers aligned (714's
   analogue); a separate data region for CV8 (memory, not speed).
   From forth-vm-evolution's c4-family note (728): Ertl and Paysan
   (EuroForth 2025) measured VFX Forth - register allocation within basic
   blocks and aggressive inlining - about twice as fast as Gforth's code
   copying, which runs at SwiftForth's speed: outside evidence for
   NATIVE.md 17's option B. Cheap to try: a count of what the native
   code leaves redundant - register-to-register moves, a store reloaded
   at once, a jump to the next instruction - before any peephole pass
   (above ~10 % would pay); `-fno-tree-vectorize` for cv8.c (Ertl: it
   removed GCC's register shuffling at Gforth's dispatch), an A/B on the
   C engine; Gforth's application benchmarks (benchgc, brainless,
   cd16sim, lexex, fcp, siev, bubble, matrix, fib) as Forth workloads
   beside bench.4.

13. **Deep nesting and recursion stop early** - *done in 956 and 958*: a
   function nests 1,000 levels, as dash allows, and the 1,001st fails with
   "function recursion too deep", status 1, the script going on; `.` with
   arguments the same 1,000 ("nested too deep" - 958: it reached only 793,
   when the data stack ran out first); loops nest past 6,000. The engines'
   return stack is 1 MB and their data stack 512 KB, the native kernel's
   too; untouched, they are resident in nothing. rill3's R-DEEP? allows
   1 MB less 64 KB since 961 (R-ROOM): 16 times the depth of its 60,000.
   What 721 found:
   tests/shell/run-nesting goes 8 deep (256 iterations) and 60 wide; no
   test goes deeper. Probed: `for` loops nested N deep, one iteration
   each - relf runs 452-453 levels (asm, C, native alike), then stops
   cleanly with "relf: return stack overflow or data stack underflow"
   (exit 70; parsing alone, -n, gets through 1,000); dash ran 20,000;
   bash 1,000, and at 5,000 its parser gave a syntax error. A recursive
   function: relf stops at 32 levels ("shell: function recursion too
   deep" - MAX-POS-PARAM-DEPTH's guard, which Iteration 90 made fire
   before the return stack overflowed); dash allows 1,000 (its own
   limit), bash 5,000 and segfaults by 20,000. The function limit is the
   one a real script meets - a recursive walk or a recursive algorithm
   past 32 levels. Raising it needs the positional-parameter frames
   deeper and the return stack larger (about a dozen Forth calls a
   level, cv8.c's comment); loop nesting is the return stack alone.

14. **The editor splits a character from its combining marks** - done
   in 725: ED-PREV and ED-NEXT step a base and the zero-width code
   points after it as one, as readline does, and the zero-width table is
   generated whole from the Unicode database (it missed 1,993 code
   points - Devanagari's vowel signs among them). Nine scripts' cases
   match bash's readline; four are in the interactive suite.

15. **The command model** - working name rill3 (918) - the work now (the language: docs/COMMAND-MODEL.md - its
   rules and "One way"; the design's study: SYNTAX-STUDY.md, SYNTAX-GENES.md). Chosen at
   867 by the owner's criteria - the smallest binary and image, good speed, short
   scripts, a consistent and friendly syntax, exactly one way to do each thing - over
   A.4; Rill (729-833) and Rill 2 (834-862), the attempts before it, retired at 871,
   their sources, tools, tests and docs out (git keeps them; docs/progress has how
   they went). The image: tools/build-cm-image.sh, kernel64-cm.img - the kernel, the
   Forth libraries, Rill's runtime (rill/rt.4, kept: the command model is built on
   it), relfsh's line editor, cm/*.4; `bin/cm script.cm`, or the prompt with none.
   The language for script writers: docs/REFERENCE.md (900), every example run by the suite.
   Since 888, by the owner's choices: source (890); no size with a most but memory (891);
   $( ) text and @( ) values (896); words read by their first character, operators words
   of their own (899); del, wait $job, backslash continuation, case, trap, slice, upper
   and lower, TAB completion, an index after any value (904-914). Open (docs/progress/
   0900-0999.md, the last handoff): more whole scripts - each round had found something (960's
   seven: three defects - @( ) in "...", @( ) of `a && prog`, return in `|| { }`), until 962's six,
   written where 961 reached, found none, nor 971's six, written where 967-970 reached;
   docs/SIMILAR-PROJECTS.md (921): projects like kbool, and eleven action items from them;
   the deferred items, offered again at 961, all done: heredocs at 963, at the owner's word (910's no
   reversed) - sh's `<< END` and `<< 'END'`, an indented END taking its indent off each line; $( ) of a
   def's number at 964 - an operand's $( ) in (( )) holds a number put before any byte, calls.cm 2.5
   times as fast, faster than `var x @(f)`. At 967, the owner's choice: a value is the command and its
   operation the subcommand - `$l count`, `$m has $k`, `$t split ,` - one way to call builtins and
   programs alike; `run` runs the program a text names; tools/cm-migrate-ops.py rewrites a 966 script.
   From 966's audit, the owner's choices: at 968 every stage of a pipeline counts for its status, `!`
   `&&` `||` in `$(( ))` take true or false only, and `return` outside a function is an error; at 969 a
   heredoc reads as "..." does, and `$env` is a map as any, with `get` for a default; at 970 a `\` before
   a character that is no escape is an error in both, where it had been dropped; at 972 TAB offers a
   value's operations after it; at 973 two maps alike are == - by their entries, in any order; at 974
   the docs audited against the implementation, claim by claim, and three defects found on the way
   fixed ($args at the prompt, a trap's $status, a trapped signal in the last command); at 975 `return`
   at a sourced file's top level stays an error (Q50), and a map's key may be quoted, `["a b": 1]`, so
   a list's or a map's printed form reads back - pasted into a script, an equal value; at 976 an
   element changes by its value's operation, `$m set k v`, `$l append x`, `$m del k` - `set` gives a
   variable another value, and `set m[k]`, `append` and `del` say where they went - and `echo {a,b}`
   is an error (QUESTIONS.md A52: `=`, `$name set`, no `var`, one of `var` and `set`, `$[ ]` and `${ }`
   weighed and not taken); at 977, after a review of every construct against `command subcommand ...`
   (A53), `each x { body }` a loop as `for` is - over a stage's input, or stdin's lines where there is
   none, where it had read nothing - and `true` and `false` no builtins: booleans, as rule 4 has them;
   at 978 a first word with a `/` is a program's path, and a text holding one runs that program -
   `var cmd /bin/date; $cmd` (A54); at 979, after the owner's friend's review (A55), an operation is
   marked, `$l :count`, and a value first without one is invoked as a shell's first word is - a text
   the program it names, `$EDITOR f`, a list a command line, a block called - so `run` is gone, and a
   value's stage in a pipeline is a program's or the shell's as it runs: `$y | head -1` streams; at 980
   a map's `:with` gives a function's named options their defaults and refuses a misspelt one (A56); at
   981 the docs audited again, and two defects found fixed: a condition's `|` and redirections are its
   own (`if a | b { }` had split at the `|`), and a program's capture failing untested stops the script,
   as a function's did. Recursion's depth done at 961 - the 1 MB stack, 16 times as deep - and found by it: the collector
   recursed a call a level of a value's nesting (a list 42,000 deep left the heap half moved), `==` on
   lists faulted, and after an error in a redirected function stdout stayed the file. The front end smaller - begun at 959: cm/cmc.4 is 21,282 of the image's 79,045
   bytes, 27 %; its repeated runs merged (336 bytes, the code made of every test script the same,
   tools/cm-code-diff.py); what is left is mostly its 79 error messages, about 2,960 bytes, kept by the
   owner's choice - the friendly syntax - and distinct logic.
   Checks: `sh tests/cm/run` - the runtime's tests, the scripts (whole ones among
   them), the prompt's sessions - and again with RILL_GC_STRESS=1; in make verify as cm:passed.

16. **forth-vm-evolution's copy of the prompts** lacked this library's
   15-22. *Done*: both projects take `kit/` from one shared branch since
   988, and `kit/README.md` says how a change travels.

17. **Hybrid-native** - the subproject from 950: CV8 bytecode and native
   code in one image, the words that hold the time native, on the assembly
   engine only (A47). *Stopped*: paused after 952, the owner at 953 wary
   of a complicated and specialized answer to a flat profile, which is
   where a hybrid pays least (954-955); its engine code removed at 957
   (commit e8227b1 keeps it), the measurements and tools kept. *Back at 1018 (A59)*, as machine code made in memory from the
   whole of an image's bytecode, once a script has run a while - relfjit64, NATIVE.md 19 - which answers the flat profile. Priced at 950 (NATIVE.md 18, tools/native-knee.py):
   the shell is flat - 19-23 words for half its dispatches, 85-91 for nine
   tenths - and its own set, modelled, gives 0.31 of its time for 25.5 KB
   net (+21 % of its image) and 0.22 for 51 KB; rill3 0.35 for 6 KB,
   near its ceiling (its scripts' code, compiled at run time); the outer
   interpreter 0.21 for 6 KB. 951 measured the first of the model's two
   constants, a native word's cost per CV8 dispatch (tools/native-r.py):
   shell 0.088, Forth programs 0.197, rill3 0.259, system 0.422 - the
   shell's own set then 0.27 for 32 KB, rill3's 0.44 for 8 KB at a crossing
   of 2 dispatches, but 0.87 at 8. 952 built the crossing - NATIVE and
   NRET in relfasm64, CODE-MAP and CODE-SEAL (W^X kept), tests/native/
   hybrid.4 - and measured it: 1.04 ns a round trip either way, 2.84 with
   eight native words in turn (NATIVE's one call shared), so C is 2.1-2.3
   dispatches for the Forth programs and rill3, 0.5 for the shell, 0.4 for
   the system. With both measured: the shell 0.25 of its time for 32 KB
   of native code (+27 %), rill3 0.45 for 8 KB. Next: native.4 on the
   engine's registers, real words compiled and installed, THROW and ^C
   across native frames, the model checked by the hybrid's own A/B. A48:
   portable by design (NATIVE.md 18.8) - a hybrid image stays a CV8 image,
   its native code per architecture beside the bodies. *1021 (A60)*: the
   jit's way of making code taken into the native build, forth/native-gen.4
   in place of its compiler (NATIVE.md 20) - the shell in 0.54 of its time,
   two thirds of dash's, a quarter smaller, its code never writable while
   it runs.

18. **Test coverage** (958, tools/coverage.py over every suite): 95 % of
   the shell image's instructions run - 31,089 of 32,609, from 92 % - and
   of its 1,167 colon words 60 are never entered: 58 inlined into callers
   that run, CMP-ESCAPED? (completion of a word with a backslash in it,
   through the pty) and INT-NOW (a ^C landing between the check and a
   loaded builtin's start: a race, intrfuzz's). 1,354 instructions inside
   words that run are not reached, by kind: the line editor and completion
   (edit.4, the pty suite's to extend); job control at a terminal (fg,
   job reports, stopped jobs); interrupt races (RUN-CAUGHT, WAIT-SIGNAL-
   CASE, INT-PENDING-TAKE); failures of the system (a write or read that
   fails, ALLOCATE refused, an exec that fails, no /proc/self/cmdline);
   and expansion and parser internals (COPY-LITERAL, EW-ENTRY, EMIT-RUN,
   SCAN-WORD) - reachable, each needing a script found by reading its
   branch. `tools/coverage.py --show WORD` marks what is missing,
   `--probe SCRIPT WORD` what a candidate adds. Known differences kept:
   `cd //` is `/` (dash and bash keep `//`; POSIX leaves it to the
   system); `$'\c'` before the closing quote is refused, as mksh does
   (bash keeps `\c`; unspecified); with no trap word registered - the
   bare kernel - relfasm64 exits 70 without cv8.c's message (the message
   is TRAPPED's, by design), and the native kernel's ?STACK says "Stack
   error" first.

## The second end state, reached (Iteration 548)

GOALS.md item 6, "the assembly engine, self-hosted": relf assembles the
x86-64 engine from its Forth source, byte for byte what GNU as and ld
make of relfasm64.S, and that engine, run on the same program, writes
itself again - SELF-HOSTING.md M3 and M4, checked by `make verify`
(asm:self-assembled, asm:fixpoint). **And since 549 the engine's only
source is Forth** (M5, A19): relfasm64.4, assembled by relf; GNU as is no
longer part of the build.

## Before the announcement (recorded at Iteration 552)

The user's order: relfsh's memory (551: a third less), then polish -
compile-only words checked, `.(`, `make clean`, README; a directory
structure that separates engines, Forth and shell; and new kinds of
tests, TESTING-IDEAS.md. JIT/AOT and Rill after the announcement.

## After self-hosting: to revisit (recorded at Iteration 546)

Decisions deferred on purpose until relf assembles its own engine
(SELF-HOSTING.md M4-M5), so that nothing is tuned twice:

- **Minimize relfsh's memory** - the user (546): "ideally I would like
  to minimize relfsh RAM usage as well". Where it stands (FINDINGS.md 8):
  the assembly-engine shell is 308 kB resident and private at idle, 356
  after the realistic workload - its region 132 kB (the 118 KB image and
  the stacks' touched pages), its heap 152-200 kB; dash is 100-116 kB
  private, busybox ash 248-388, bash ~1,650. Where it could go: stop
  zero-filling memory that is fresh from the system (the ~140 buffers
  are all made resident by the fill), allocate rarely used buffers on
  first use, share the image between processes by mapping it instead of
  copying it - OPTIMIZATIONS.md M1-M3, and whatever measuring then
  finds. tools/mem-profile.py measures it.
- **JIT/AOT, native code** (A14 d) - built on the self-hosted assembler.
- **Speed**: OPTIMIZATIONS.md, first S1 - `+LOOP`, `J`, `2/` as
  primitives, the gforth finding.

## What comes next: the user's list (recorded at Iteration 499)

The user's notes for the project's next phase, in their order, each
with what is already known and what is still to be settled. Nothing
here is started; an item's open questions are answered before its
work begins.

1. **Folded `primitive;EXIT` opcodes behind the escape** - measure what
   it costs. Today they are 23 one-byte opcodes at `0x28`-`0x3E`, plus
   `LIT8;EXIT`, `ADDI;EXIT` and `EQI;EXIT` (CV8.md 2.2). Behind `ESC`
   each would cost one byte more and one more indirect jump - `L_esc`
   reads a selector and dispatches again - and folding is frequent:
   `EXIT` was 17% of all dispatches, 80% of them after a primitive
   (CV8.md 9). The measurement: image size, dispatches and time on
   `tests/bench-vm` and the shell suite, with both layouts. It is what
   item 2 would need.
2. **A two-bit selector**: `00` an opcode (64 of them), `01` a call
   with a 14-bit offset (6 bits and one byte), `10` 22 bits, `11` 30
   bits - a 1 GB code space, where today's three-byte call reaches 4 MB
   and one-byte opcodes number 128. 95 of those 128 are in use
   (CV8.md 2.2), so about 31 would move behind `ESC` - item 1 decides
   which. Slot operands (`VAR@`, `VAR!`, the locals) reach ±4 MB with
   the same trick and would want the same widening. An alternative to
   weigh: keep 128 opcodes and spend the free `0x7F` on a rare
   five-byte far call. Open: what the 1 GB is for (see the questions
   below).
3. **Profile the shell: what affects performance most.** A study across
   workloads rather than the one empty loop: `tests/bench-vm`, the
   corpora, real scripts; by subsystem - expansion, parsing, variable
   lookup, the tree walk, builtins, process creation. Starting points:
   `tools/profile.py` (working again since 495), PERFORMANCE.md, and the
   two untried levers in item 7 of "Open now" above.
4. **An alternative shell language** with better performance and
   shorter code, keeping the shell's features. Open: whether it replaces
   POSIX sh as the language users write, or is an internal form the
   shell compiles sh into (see the questions below).
   `kit/prompts/02-escape-recall.md` applies before any candidate is named.
5. **An assembly engine on raw syscalls: no libc** - GOALS' first end
   state, deferred since phase 5 traded it for portability. `cv8.c`
   uses libc for `malloc` (`ALLOCATE`), stdio-free I/O wrappers, `fork`,
   `execve`, signals, `fcntl`, `localtime_r` and the terminal. Open:
   which architecture first. **Decided at 514**: x86-64 only for now,
   and every primitive keeps its contract, the environment included.
   **Designed at 513** (ASM-ENGINE.md): 63 libc
   functions, 41 of them one system call each; Milestone 0 makes every
   primitive thin in C first - the environment into the shell, `~user`
   and the time zone into Forth - and three questions wait for the user.
6. **The assembly engine, self-hosted**: a Forth-hosted assembler
   (`CODE ... END-CODE`) that emits the engine itself, as `cross.4`
   emits the kernel - the second end state. Implies writing an
   executable (an ELF file) from Forth.
7. **`relfsh` not a shell script.** Today it is a POSIX `sh` wrapper:
   it costs about 2 ms of each start (DASH.md 1), and where `/bin/sh` is
   bash it loses `PS1` from the environment (CHECKING.md). The engine
   could recognise that it is the shell - by its name, or by an image
   it carries. **Done at 506**, with item 8.
8. **`relfsh` as a single binary** - does it make sense? The shell image
   appended to the engine, found through `/proc/self/exe` or `argv[0]`,
   would make one file, drop the wrapper and its 2 ms, and remove the
   `PS1` problem. Costs: one binary per cell width, and the wrapper's
   rebuild-when-stale logic moves wholly into `make`. With item 5 the
   loader would be assembly too. **Done at 506**: `relfsh` is the
   engine with the shell image appended and a 16-byte trailer; `make`
   builds it (`tools/build-shell-image.sh`, `tools/embed.sh`), and the
   login name, `PS1` and the 2 ms of every start all arrive intact.
9. **A thorough audit of all the sources**: dead code (`tools/dead-words.py`
   says none, but it sees only unreachable words), duplicated logic
   (FORTH-STYLE.md 11), and performance on the way. **Three passes, 510-512**:
   coverage (90% of instructions run; four untested paths now tested),
   seven duplicates merged, `[`'s error found on stdout. **And two more,
   1008-1009**, by scripts of a line each against six shells: what the
   suites had not asked. The expander's repeats that 512 had left on
   purpose, `XE-LIT-RUN` beside `XE-QUOTED-RUN` and the rest, went with the
   expander itself at 1009, and the shell got smaller and faster by it.
10. **A smaller image**: no buffers in the image - 142 are already
    `BUFFER:`s, allocated on first use, and 7 fixed ones remain, some of
    them tables that need their contents; no full-cell offsets where a
    narrower field would do - `BUFFER:` descriptors, deferred xts and
    the header's 32 thread heads are cells; and branches (see the
    questions below).
11. **A startup file.** This shell reads none today: not `$ENV` for an
    interactive shell and not `~/.profile` for a login shell, both
    checked at 499 - dash reads `.profile` as a login shell, and POSIX
    specifies both. The likely shape is dash's: a login shell (`-l`, or
    `argv[0]` beginning with `-`) reads `/etc/profile` and
    `$HOME/.profile`, an interactive shell then the file `$ENV` names.
    **Done at 504**, as dash does it, `-l` and a name beginning with `-`
    both. Through the `relfsh` script the second reaches the engine only
    as `RELF_ARGV0` - `/bin/sh` replaces `argv[0]` with the script's
    path - which item 7 would fix.
12. **Examples of the `forth` builtin**: a network server,
    `PROMPT_COMMAND`, or others. A server needs socket primitives the
    engine does not have (`socket`, `bind`, `listen`, `accept`) -
    escaped, so they move nothing (CV8.md 2.2); a prompt hook needs a
    point in the prompt loop that calls a Forth word. **Done at 505**:
    `examples/` - `seq`, `PROMPT_COMMAND` through a new
    `PROMPT-HOOK`, a TCP echo server and an HTTP server - with
    `TCP-LISTEN`, `TCP-ACCEPT` and `TCP-CONNECT` in the engine.

**Decisions** (the user's answers, recorded at 500):

- **Item 2 - measure, don't adopt.** 16 MB is plenty for this project
  and many others, but a large project could hit 4 MB easily, and this
  Forth's speed is not yet what JIT or AOT could make it. So: an
  experiment estimating the performance loss of two-bit tagging with
  six-bit opcodes. Method, as agreed: count each opcode's executions on
  the shell's workloads and its occurrences in the images (the
  profiler's `PROF` hook); keep the 64 most executed as one-byte
  opcodes; measure time with a variant engine that sends the other
  ~31 through a second dispatch, as `ESC` would - real code, no format
  change - and size from the static counts, a byte each. Calls under
  4 MB keep their size in either scheme, so those two numbers are the
  price of the 1 GB. A synthetic loop of nothing but moved opcodes
  bounds the worst case. **Done at 501** (CV8.md 13): real workloads
  0-0.7% slower, the worst case 18%, the image 255 bytes larger - and
  with every operation ranked together, fewer second dispatches than
  today. The 1 GB costs nothing measurable; whether to take it is now a
  format decision only.
- **Item 4 - analysis first, then a language of our own.** First: which
  shell features cause the most parsing and implementation complexity;
  if dropping some would halve the shell's source, that is a finding in
  itself. Then a shell language designed from scratch - "completely
  different from what is used so far", convenient and expressive, more
  testable, simpler to implement, better formalized - the user asked
  for imagination here, not a variation on sh, csh or any other known
  pattern. It is a design with examples before it is code. **Analysis done at
  502** (SHELL-LANGUAGE.md, Part 1): no set of features halves the
  source - the largest is the parser at 12.6% - and the trouble is
  concentrated where POSIX re-reads text: quoting, field splitting,
  redirections, command substitution. **Designed at 503**: Rill
  (SHELL-LANGUAGE.md, Part 2) - text never re-read, commands as values
  until used, the world as an interface a test can replace, failure that
  stops, and a grammar context-free at the token level. A design; its
  "about half the source" is a guess to be measured by building it.
  **Scope settled at 726**: a shell and a scripting language, designed
  together - expressive, not cryptic, and never longer than the script it
  replaces; every feature weighed in RILL-LEDGER.md, the default no.
  **One language, at 729**: Rill supersedes Fern (forth-vm-evolution's
  design for a scripting language on Forth), taking its compiler and
  runtime; SHELL-LANGUAGE.md Part 5 is how Rill compiles into Forth.
- **Item 10 - no two-pass compiler**: the complexity is not worth the
  gain. The task is to find what else still stores a full cell where a
  compact offset would do. **Audited at 509** (`tools/image-budget.py`):
  on the 64-bit shell image, buffer descriptors' size and link (~150),
  builtin entries' three fields (~50), DEFER cells (57), the header's
  thread heads and the locals cell (five until 517) could be 4-byte fields - about 2 KB,
  under 2% of the image, and nothing at 32-bit, where cells are 4 bytes
  already. Larger, and not about cells: every DOVAR word carries three
  unused bytes, kept so one rule finds a parameter field (~2 KB, but the
  rule is FORTH-STYLE.md's "compute it one way everywhere"); and
  **headers are 21.6% of the 64-bit image, 23.1% of the 32-bit** - an
  image keeping names only for a documented extension API could be a
  sixth smaller. Which of these to do is the user's to choose. (949:
  the names packed, kept for every word - headers 22.0% to 16.7% of the
  64-bit image, 23.5% to 17.9% of the 32-bit; CV8.md 4.2.)
- **Items 5 and 6 - x86-64 first.** The debugging loop has to run where
  the code is written; on x86-64 it runs here, without relaying every
  attempt through the user's machines.
- **Item 12 - yes**: add whatever primitives the examples need, sockets
  included (escaped, so nothing moves), and put the examples in
  `examples/`.

## Known shortcuts to revisit

Deliberate compromises that work today and are wrong in general. Each
is implemented, tested and *incorrect in a way that will not show up
locally* — which is exactly why they need to be written down rather
than remembered.

- **The Locals word set is not provided.** This is CONFORMANT: Locals
  is optional and CORE stands at 133 of 133 without it. Recorded
  because the system HAS a facility that looks like it and is not -
  `SHADOW{ ... }`, which is dynamic scoping over existing VARIABLEs
  (see `shadow.4`). Iteration 236 renamed it off the standard's `{: :}`
  spelling so that standard code fails loudly rather than computing
  address arithmetic. If real locals are ever wanted, `{: :}` is free
  and the two can coexist.

  The COST of converting `SHADOW{` itself to value semantics, measured
  at Iteration 235 so it does not have to be guessed at again: 71 words
  in `shell.4` declare them, 192 distinct names, appearing as **784
  `NAME @`**, **279 `NAME !`**, and **456 other occurrences** that each
  need reading rather than rewriting. Plus the dictionary machinery -
  standard locals are new names bound by splicing temporary headers,
  which `shadow.4` deliberately avoids. That is a decision about
  `shell.4`, not a fix to `shadow.4`.

- **`relf.c` was retired in Iteration 243**, and what it took is in
  `PROGRESS.md`. Two things from the plan that was here are worth
  keeping. The dead ends on getting `cv8.4` into the cross-compiled
  kernel (Iterations 239-242) were real, and they stopped mattering
  once `cross.4` emitted CV8 itself rather than cells for a translator.
  And the plan missed the obstacle that mattered most: the shell image
  was only fast because the translator added opcodes the compiler did
  not emit, so retiring the translator without teaching the compiler
  would have cost 2.4x.

- ~~**`KEY` exits the shell if descriptor 0 is non-blocking and
  idle.**~~ **Fixed in Iteration 246.** A failed read now waits once,
  with `FD-WAIT`, for descriptor 0 to become readable and tries again;
  a second failure exits. That handles `EAGAIN` without knowing its
  value (11 on Linux, 35 on the BSDs), and a real error - stdin a
  directory, a terminal gone - leaves the descriptor readable, so the
  retry fails at once and `KEY` exits instead of spinning.
  `tests/io/run` covers it with a non-blocking pipe; the engine before
  246 fails that case. One corner is accepted: if another process
  sharing descriptor 0 takes the byte between the poll and the retry,
  `KEY` exits. Reading a shared terminal concurrently is a race in any
  case.

## Deliberate divergences

From busybox's ash:

- **`echo` does not process escape sequences** (466). dash turns `\t`
  into a tab in `echo 'a\tb'`; bash prints it as written and takes
  `-e` to do otherwise. This shell is bash's. Several busybox tests
  expect dash's answer, ash-heredoc/heredoc_backslash1's last line
  among them; they stay failing.
- **A here-document line that joins to exactly the delimiter** (464):
  busybox ends the document on it, dash does not, and this follows
  dash (ash-heredoc/heredoc_bkslash_newline2).
- **`a=b exec 1>&1` exports a**, which is bash's behaviour and was
  chosen deliberately (ash-vars/var_leaks).

### Where bash and POSIX disagree, and this shell follows POSIX

Deliberate divergences from the differential oracle. Each was checked
against a second reference (`dash`) before being recorded, because
"bash does X" and "X is correct" are not the same claim.

- **Aliases are not expanded by bash in non-interactive shells.** POSIX
  says alias substitution applies; this shell applies it, and so does
  `dash`. Cost two mrsh tests while bash was the reference shell;
  costs none since Iteration 124 moved the harness to `sh`, upstream's
  own default. bash is the outlier here, which is why the reference
  shell mattered more than it looked.
- **OPTARG is unset after an option without an argument** (Iteration
  432) - here dash is the outlier: POSIX says unset, bash unsets it, and
  yash's suite tests for it (getopts-p.tst:66), while dash leaves it
  empty. The one place in this list where the second reference, not the
  first, disagrees with POSIX.
- **An arithmetic error ends a non-interactive shell** (Iteration 427).
  `echo $((1/0)); echo after`: bash reports it and carries on; POSIX
  makes an expansion error fatal in a non-interactive shell (XCU 2.8.1),
  dash exits with status 2, and so does this shell. Iteration 257 had
  chosen bash's behaviour while fixing a crash - its entry says so and
  names dash's - and 427 reversed it on new evidence: the POSIX table,
  this list's own rule, and a fuzzer case where carrying on led into an
  infinite loop. The checks moved from the bash-differential cases to
  `tests/shell/run-special-error`.
- **Tilde after `=` in a non-assignment word.** `echo other=~/y`:
  bash expands the tilde, dash does not, and neither do we. POSIX
  applies tilde-after-`=` to assignment *words*; an argument to `echo`
  is not one. bash is being permissive with any `name=value`-shaped
  word. (Iteration 98.)

## Tools for finding the next bug

- `tools/crashfuzz.py` (421) mutates existing scripts and reports only
  crashes and hangs.
- `tools/difffuzz.py` (471) generates well-formed scripts and reports a
  difference from dash AND bash where they agree with each other. Run it
  after any change to expansion, splitting, quoting or the parser:
  `python3 tools/difffuzz.py --seconds 300`. Its first hour found three
  bugs behind 365 scripts; a clean run of a few minutes is the bar.

### Crashes: how they are looked for here (Iteration 421)

The method is `kit/prompts/13-severity-first.md`. This project's tools for
it: `tools/crashfuzz.py [--seconds N]` (mutated snippets, both widths,
crash and hang only, shrunk); `make busybox` and `make yash` print
CRASH / HANG / wrong per failure, `YASH_KEEP=DIR` keeping yash's result
files; and gdb with `tools/image-where.py` for a Forth-level backtrace
(`FORTH-STYLE.md` section 13). Reproducers live in `tests/crashers/`.

## Tried and rejected - do not retry without new evidence

One line each: what, the number that decided it, and where the evidence
is. Add to this list whenever an attempt is reverted or priced out; read
it before starting anything it could cover.

- **Headerless words** - 16,400 bytes saved, but extending the shell in
  Forth needs `FIND`, which needs headers. A decision (131).
- **A register VM** - 26% larger bytecode for 46% fewer instructions
  elsewhere, the wrong trade for size (research, Iteration 189; the survey
  is in git: `git show 9513df0:attic/docs/VM-RESEARCH.md`).
- **Replicating the dispatch site** - GCC merged 68 sites into 5;
  forcing 66 apart changed the benchmark by nothing here (140). Devalues
  a tail-call interpreter for the same reason.
- **Byte-granular offsets; variable-length branch offsets** - the width
  an offset needs; relaxation. Rejected twice (GOALS history, 131-149).
- **Iteration 137's locals rewrite** - reverted in 149. If re-applied,
  `SS-SCRUB` must scrub `LE-A LE-N LE-ARGS LE-P LE-Q LX-N` or images
  stop reproducing.
- **Compiling `$((...))` once** - the whole arithmetic evaluator is 10% of
  the arithmetic benchmark and compiling removes only the reading half
  (284).
- **A variable-lookup cache** - built: 4.9% fewer dispatches, 0.75% less
  time; reverted (373). The profile that suggests it never changes.
- **Refactoring per-word expansion bookkeeping** - priced at ~1% by doing
  the work twice, not done (374; the method is
  `kit/prompts/10-price-before-refactor.md`).
- **A field-level quoting flag for an empty quoted field** - changed
  nothing, reverted; the case is still open (359).
- **Splitting a braced word's literal text as a region, alone** - fixes
  field order but breaks two quoted-empty cases (430). Done in 431 with
  the two changes it needed - see PROGRESS.md - so this line records why
  the first attempt alone was not enough.

- **SCAN's one-load path**, on CSTRLEN's pattern (652) - A/B against 652
  0.98-1.03 on every workload, SCAN's profile share unchanged; reverted
  (654). Its page-end cases stay in tests/native/kernel-str.4.

- **Walking the variable scan's entries** (FIND-SHVAR-SCAN without
  SHVAR-NAME-SLOT's three calls an entry, natively) - the scan's own
  samples 57 -> 54, A/B mixed; reverted (660). Its time is the
  compiler's: VARIABLEs reloaded right after their store, and stack-to-
  stack compares that make a flag, then test it.

- **The variable index for every lookup, natively** (the scan's threshold 8
  -> 0, 668) - native arith 0.964, the rest 0.99-1.00; the asm shell
  1.02-1.05 slower, as in the 290s. A per-engine threshold would buy
  3.6 % of one workload; not taken.

- **FNV-HASH as an engine primitive** - NAME-HASH's and BI-NAME-HASH's
  loop, 4 % of CV8's dispatches on the realistic script, second only to
  ARGV-ADD. Built in all three engines, the same hashes as the Forth's;
  A/B against 677: 0.97-1.04 on every engine and workload, nothing -
  as the price, by hashing twice, had nearly said. Reverted (678): a
  dispatch share counts a cheap XOR like a costly call.

## Method, and the evidence for it

**Prompt overrides** (as `kit/prompts/USAGE.md` asks a project to record
them): `04-expert-review` and `05-reader-review` wait for the article
about the Forth shell (End state); until it is written, nothing is
published from this repository. `01-problem-framing`,
`02-escape-recall` and `06-handling-review` apply as written: `01` to
any benchmark, `02` to any design choice, and `06` to review feedback of
any kind, the user's included.

Each rule is stated once, in `kit/prompts/`; this project's instances stay
here as the evidence for it.

- Measure before proposing, and measure the HARNESS -
  `kit/prompts/03-audit-tooling.md`. Here: three wrong conclusions came
  from a broken oracle - the mrsh reference shell (124), the token
  decoder (135, 141), two flattering benchmarks (140, 141).
- Compare against something that is not this system -
  `kit/prompts/02-escape-recall.md`. Here: a 4x regression in the outer
  interpreter survived 200 iterations of RelF-against-RelF measurement
  and was found in an afternoon by running SOD32 on the same input.
- Check why a test passes, not just that it does -
  `kit/prompts/03-audit-tooling.md`. Here: `ulimit.sh` passed while `ulimit`
  did not exist (122).
- One feature per test case. Here: a case exercising two attributes
  the fault to whichever one you were thinking about (147).
- A session that picks up the work starts with
  `kit/prompts/27-session-start.md`: the baseline verify first, the
  environment's gaps found by looking, the start message reconciled with
  the repository, and what only the message held committed (656). A
  start message points at `kit/prompts/INDEX.md`, not the directory: the
  library is fetched when a prompt fires.
- What only the user's machine can give comes back through one script,
  `tools/pack-results.sh` (`kit/prompts/28-round-trip.md`; its template,
  `kit/prompts/28-round-trip.sh`, for other projects): it applies the newest
  bundle from ~/Downloads by fast-forward, runs itself again if that
  changed it, cleans into a trash kept one run, measures, verifies, and
  packs one file. A question for that machine becomes a step in it (664).
- A fix and `tests/verify --update` go in the same commit, and a changed
  line is explained before it is recorded -
  `kit/prompts/09-baseline-discipline.md`.

## End state (what "done" looks like)

- **No libraries.** The engine talks to the OS via raw syscalls only —
  no libc. **Done in phase 2 and deliberately undone in phase 5**,
  which traded it for portability: the engine uses libc, and the
  primitives are thin wrappers over it (`READ`, `WRITE`, `POLL`, ...).
  The goal stands; phase 5 explains why it waits. **Met again at 945
  without giving up portability**: `cv8.c` links `engine/rt-linux.c`, its
  calls over raw system calls for x86-64, i386, AArch64 and RISC-V 64,
  and the library only elsewhere (`ENGINE_RT=libc`) - the assembly engine
  had been the one way to it. This applies to the
  *engine's runtime*, not to build-time bootstrap tooling: `gcc`/`as`/`ld`
  remain fine to use for building the engine until phase 3 below (a
  self-hosted assembler) replaces them.
- **Fully self-hosted.** Forth already compiles the Forth image:
  `cross.4`, running on the CV8 engine, compiles `kernel.4` into the
  CV8 `kernel64.img` it runs on, byte for byte (Iteration 243). The remaining piece is Forth compiling the
  *engine itself* (currently `cv8.c`, built by `gcc`) — a Forth-hosted
  native-code assembler, in the tradition of the classic Forth
  `ASSEMBLER` wordset / `CODE ... END-CODE` facility.
- **Eventually, JIT/AOT.** Once the self-hosted assembler exists, extend
  it to compile hot colon-word bodies to native code, including
  unwinding (inlining) non-recursive calls. Prior exploratory
  benchmarking found dispatch removal alone gives ~4-4.75x, with a
  further ~2-2.2x from inlining non-recursive calls on top of that — this
  is the single biggest performance lever identified across everything
  tried, larger than any interpreter-level tuning.


- **Then, an article about the Forth shell**, written when the project
  is judged complete (the user's plan, recorded at 497). Its material is
  already here: `PROGRESS.md`, the log of every attempt with its
  deciding number; the measurements in `CV8.md`, `DASH.md` and
  `PERFORMANCE.md`; and the corpus results. Keep them honest with that
  reader in mind - an article can only be as true as its sources.
  Prompts `04` and `05` apply to it. (The earlier article, about the
  VM's evolution, lives in its own repository; `ARTICLE.md`, its working
  notes, left this one at 489.)
  **And an announcement** (the user, 549): for ForthHub and Habr, once
  the project settles. Its facts - sizes, speed and memory against other
  shells, languages and Forths, self-hosting, the tests - are kept in
  ANNOUNCEMENT.md, current, with how to re-measure each.
## Why RelF specifically, not SOD32 or a hybrid design

This was decided after directly benchmarking multiple VM designs (SOD32,
RelF, and a hand-built hybrid combining SOD32's opcode-packing with
RelF's stack mechanism) in prior exploratory work. Three reasons, in
order of how directly they matter to *this* project's actual goal:

1. **RelF is the fastest of the designs measured**, at both 32-bit and
   64-bit, including after crediting SOD32 with maximally dense opcode
   packing (SOD32 still 27-51% slower across benchmarks). Working
   hypothesis for why (not confirmed by disassembly/profiling): RelF's
   primitive bodies use the real x86 `push`/`pop` stack directly, which
   gets near-free pointer tracking from the CPU's own stack engine;
   SOD32's manual array-indexed `sp`/`rp` arithmetic pays a real,
   measurable ALU cost that its opcode-packing advantage doesn't fully
   offset. **Caveat added 2026-09-01**: this specific advantage was
   measured against the old assembly engines (`vm.asm`/`vm_tos.asm`,
   removed in phase 2), which used the real CPU stack directly for the
   data stack. The current portable C engine (phase 2 onward) manages
   the data stack manually via a `dsp` variable instead - architecturally
   closer to SOD32's approach than to what was actually benchmarked
   here. The other two reasons below (JIT-template reusability,
   metacompiler simplicity) still hold for the portable engine; this
   specific speed reason may not, and hasn't been re-measured since the
   asm engines were removed. Phase 5's own computed-goto measurement
   (~1.30x, see below) came in well under an earlier ~4-4.75x estimate
   for dispatch-overhead removal alone - consistent with, though not
   proof of, this gap actually mattering.
2. **RelF's primitive bodies are individually reusable as JIT code
   templates with no rewriting** — each one only assumes "TOS in one
   register, everything else on the real stack," no shared dispatch
   state. SOD32/hybrid's primitive bodies are coupled to shared
   packed-dispatch machinery (`PREPARE`/`NEXTINSTR`-style macros in the
   asm engine) and would need a *second*, separate set of bodies just
   for JIT purposes. This matters a lot for goal 2 above.
3. **RelF's bytecode format is simpler for a Forth-hosted metacompiler
   to emit** — one token or one relative offset per cell, versus SOD32's
   packed 5-bit-fields-per-cell format, which needs cell-boundary and
   ret-flag bookkeeping the metacompiler has to get right. Matters for
   goal 1.

## Non-goals (at least for now — revisit if this changes)

- **Non-POSIX shell extensions**, including here-strings (`<<<`),
  `[[ ]]`, arrays, and process substitution. The mrsh suite is the
  acceptance criterion for goal 8 and uses none of them (checked:
  zero occurrences of `<<<` in the vendored tests). They are cheap to
  add on top of what exists — `<<<` in particular is one more
  redirection op reusing the here-document's pipe — but they are
  additions to make deliberately once POSIX conformance is reached,
  not while it is still the goal.

- Full ANS/Forth-2012 compliance (see test suite strategy above).
- Preserving support for the old 32-bit-only build path — single
  supported target as of phase 2 (**done**: no `-m32`, no BIG_ENDIAN
  switch, no `relfgcc.c`/`vm.asm`/`vm_tos.asm`). Superseded by the
  multi-architecture direction below — "single supported target" no
  longer applies going forward, kept here only as the historical record
  of what phase 2 itself did.
- gforth (or any other non-RelF Forth) as an alternative cross-compile
  host. `cross.4`/`extend.4`/`kernel.4` rely on RelF-kernel-specific
  search-order words (`CONTEXT`, `#ORDER`, `CURRENT`) that gforth
  doesn't provide — confirmed by trying, see `PROGRESS.md`, 2026-09-01.
  The README's older claim that gforth works is no longer accurate for
  the current kernel source and hasn't been re-verified; don't assume
  it without testing.
- Big-endian hosts. Images are native host endianness as of phase 5
  (**done**) rather than SOD32's portable-on-disk big-endian format,
  since there's no current need for one image to run unmodified on
  hosts of differing endianness. Little-endian only, documented as
  such, not configurable - a mismatched image's magic header will at
  least fail cleanly rather than silently misbehave, but there's no
  attempt to actually support big-endian hosts.
- ~~32-bit-cell hosts (ARM32, i386, etc.), for now.~~ **Done as of
  phase 6** (i386 specifically - see below and `PROGRESS.md`'s
  2026-09-03 entry). ARM32 not yet tried; see phase 6's own notes.

## Phases

**Status only.** How each phase was done, and every bug found getting
there, is in `PROGRESS.md` — find the entry through its Index rather
than reading the log. This section went stale twice by trying to be
both, so it no longer carries accounts.

1. **Scaffolding** — repo structure, test runner, process log.
   **Done** (Iteration 1).
2. **No-libc, syscalls-only x86-64 engine.** **Done** (2), and
   **deliberately superseded by phase 5**, which traded no-libc back
   for portability. `relfgcc.c`, `vm.asm` and `vm_tos.asm` are gone
   and are not coming back; `relf.c` was retired in Iteration 243,
   replaced by `cv8.c`.
3. **Forth-hosted assembler** — a `CODE`/`END-CODE` facility so the
   engine itself can be assembled by the running Forth system rather
   than by `gcc`/`as`. **Not started.** This is the last piece of
   goal 1 and the only phase never begun.
4. **JIT/AOT** — extend the phase-3 assembler to compile hot
   colon-word bodies to native code, including non-recursive call
   inlining. **Not started**; needs phase 3 first.
5. **Portability + performance without JIT.** **Done except
   call-flattening** (3). libc as the portability layer,
   native-endianness images with a magic header, computed-goto
   dispatch measured at ~1.30x. Verified on x86-64 and ARM64 running
   the identical `kernel64.img`. Call-flattening and the rejected
   byte-granular opcode encoding are covered in the phase 5 section
   below.
6. **32-bit-cell targets.** **Done**, verified on i386 (4). Cell
   width is a compile-time parameter of the engine and a
   `TARGET-CELL-BYTES` parameter of the cross-compiler. ARM32 should
   work by the same mechanism but has not been attempted. Details in
   the phase 6 section below.
7. **Userland: a POSIX-flavored shell on RelF.** **Done and
   continuing.** Fourteen process-control primitives in the engine
   plus `shell.4`, `relfsh`, and the test suites. For the
   user-facing feature set, read `README.md` §4 — it is the
   description of what the shell does today, and this file does not
   duplicate it. Iterations 5-13 built v0.1 through v0.8; everything
   since has been driven by phase 8.
8. **Goal: pass the whole mrsh test suite.** **Done** (Iteration
   125): 20 of 21, and the one failure is a test upstream itself does
   not run. See below.

## Known limits of the 4-byte-cell build (Iteration 397)

A limit, a file size or an arithmetic value that does not fit a CELL
cannot be represented in the 4-byte build. `ulimit -l` on a machine with
3.4 GB of lockable memory reads back wrapped, where dash - which keeps
limits in a 64-bit `rlim_t` whatever the pointer width - reads them
exactly. The fix, if it is ever wanted, is for the engine to return such
values as a double cell rather than one; the test suite compares only
where the value fits, and says so.

rill3's whole numbers are a cell too (1012): 32 bits there, -2147483648 to
2147483647, and past them an error, as past 64 bits on a 64-bit machine -
never a wrapped value. A file's size over 2 GB, or an epoch time after
January 2038, is beyond them.

## Repository conventions

- **A session's standing rules** (the owner's start messages, written here
  at 950 so no message has to carry them): forth-vm-evolution, the lab, is
  reference only - read it, never change it, and say what relf should take;
  commits are made as Claude; a "push" is a new bundle in
  /mnt/user-data/outputs/ (`sh notebook/tools/make-bundle.sh /mnt/user-data/outputs`),
  never GitHub unless the owner asks. A session starts as
  kit/prompts/27-session-start.md says: build, the verify detached, then read.

- **`FORTH-STYLE.md` is the coding-practice reference.** Read it
  before writing Forth here. Every rule in it is paired with the
  incident that produced it, and most of the recurring defect classes
  in this project are covered: stack-parameter limits, position
  independence, sentinel values, keeping flags with their data,
  reentrancy of globals, this kernel's specific hazards
  (`DO`/`LOOP` at `start = limit`, multi-line `( )` comments,
  inherited `BASE`), the three testing layers, and when a small
  facility is worth building versus a language layer.

- **The build is reproducible, and that is checked.** A rebuilt image
  must equal the committed one byte for byte. It did not until
  Iteration 148: `SS-SCRUB` did not know about `shadow.4`'s scratch
  variables (added in 137) or about `#TIB`, so the image recorded
  leftover addresses and the length of the builder's last command
  line. Every test run dirtied the working tree, which meant no diff
  of a tracked artifact could be trusted. If a rebuild stops
  reproducing, something is saving transient state - look at
  `SS-SCRUB` first.

- **Read `PROGRESS.md` through its Index, never end to end.** It is
  about 222 entries and roughly 183k tokens (Iteration 243) — most of a
  context window, and reading it whole is not a thorough start, it is most of the
  budget spent before any work begins. The Index at the top lists
  every entry in one screen (~2k tokens); find the one you need and
  read that entry (~700). A citation elsewhere in this repository
  always gives an iteration number, which is what to search for.

- **Every document but `PROGRESS.md` can go stale.** `PROGRESS.md`
  only makes claims about the past and cannot rot; every other document
  makes claims about the present tense, and they rot silently and in
  the worst direction — describing
  finished work as unfinished, in the file a new session is told to
  trust first. Iteration 122 found five such claims, some eighty
  iterations old, each of which could have sent a session to rebuild
  something that already worked, and the cleanup of 489-493 found more:
  the engine reference listed the specialised opcodes one position low,
  and the comparison with dash listed as missing five features present
  for a hundred iterations. **When an iteration finishes an item
  named here, update this file in the same commit**, and audit the
  open items whenever the shape of the work changes rather than
  waiting to notice.

- **Periodically audit for duplication and refactor.** Not only when
  adding a feature: look over the codebase for repeated shapes and
  collapse them, keeping it simple, minimal and orthogonal. This has
  repeatedly turned out to *fix bugs*, not just shorten files —
  merging the four prefix/suffix searchers (Iteration 39) and the two
  group splitters (Iteration 50) each removed a latent defect that
  existed in one copy and not the other. A duplicated shape is a place
  where two copies can disagree.
- **Mine the bash maintainers' experience.** Chet Ramey's chapter on
  bash in *The Architecture of Open Source Applications*
  (https://aosabook.org/en/v1/bash.html) has already named three bugs this
  project actually had, before they were found here. When a design
  question comes up, check what bash does and why, rather than
  deriving it from scratch — and record the finding.
- **`kit/prompts/` is a library that outlives this project.** The user
  extends it and uses it in other projects, so nothing in it is removed
  here - not even a prompt this project does not cite (recorded at 497,
  after 496 audited it). When a failure here teaches something a prompt
  would have prevented, add to the library, as `kit/prompts/USAGE.md`'s
  "Growing the library" says.
- **Watch for development-process wins, and raise them.** Alongside
  feature work, actively look for ways the *process* of working on
  this project could be faster or more reliable, and discuss them
  rather than just absorbing the friction. Measure before proposing:
  the point is to find real costs, not plausible-sounding ones.
  Iteration 40 is the model - `relfsh` had been recompiling
  `shell.4` from source on every single invocation, ~253ms of every
  ~254ms, which made the shell test suite take a minute and hid a
  hard blocker in the acceptance criterion. A prebuilt image cut the
  suite from 59.3s to 1.2s. That had been true and unnoticed since
  Iteration 5. Slow feedback loops compound: they discourage running
  the full suite, which is exactly when regressions slip through.
- **Single branch: `master`.** Linear history, no feature branches.

  This held for 160 iterations, lapsed for about 70, and is restored.
  The engine work ran on `cv8` from Iteration 162, with `token16`
  branched off it; by 217 `master` was 72 commits behind and nothing
  was merging back. `cv8` fast-forwarded into `master` cleanly - there
  was never any divergence, only neglect - and both `cv8` and
  `token16` were to go. They did not, upstream: the Iteration 243
  handover still carried `origin/cv8` (as the default branch) and
  `origin/token16`. Checked at Iteration 258: both, and the old
  `origin/master`, are ancestors of `master`, so `master`
  fast-forwards over them and both branches can be deleted with
  nothing lost. The bundles carry `master` only. If a branch appears
  again, merge it back or delete it; do not let it run for seventy
  iterations.

  Some of the work also lives in a SEPARATE repository,
  `kt97679/forth-vm-evolution`, which is the article's working code.
  It is a fork of this system's engine and Forth sources, and
  improvements have flowed back from it - see "Integrated from the
  article repository" below. When the two disagree about a shared
  file, this tree is not automatically right.
- **Code must always build and run, with all tests passing, at every
  commit** — not just at the end of a session.
- **Git bundle handed off at the end of each iteration.** Always bundle
  with both `HEAD` and `master` (`git bundle create f.bundle HEAD
  master`) so a plain `git pull f.bundle` works on the receiving end
  without needing the branch name specified - and `article-2026` too,
  the version the articles describe, while it exists (Iteration 581).
- **Bundle filename convention**: `relf-claude-iterN-YYYYMMDD-HHMMSS.bundle`
  (UTC). `N` is the iteration number (increments each handoff, not each
  commit; a handoff of several iterations takes the last). Example:
  `relf-claude-iter1-20260831-085821.bundle`.
- **Make it with `sh tools/make-bundle.sh DIR`** (Iteration 584): it
  names the bundle so, puts those refs in it, clones it and checks the
  clone's HEAD, and prints its path. Iterations 582-583 went out as
  `relf-583.bundle` - the handoff prompt's generic example followed,
  this convention unread; the script is what makes it hard to miss.
- **Target: push back to upstream** `https://github.com/kt97679/relf`
  eventually.
- **License: GPLv2**, matching both upstream `relf.c` and SOD32 (which
  RelF is derived from).

  **GPLv2-only, and it cannot be changed here.** The headers in
  `cv8.c` (from `relf.c`), `kernel.4` and `cross.4` say "released under the GNU
  General Public License version 2" with no "or any later version",
  and GPLv2-only is incompatible with GPLv3. Relicensing would need
  the copyright holders' permission — Kirill Timofeev for the RelF
  sources and L.C. Benschop for SOD32, which `relf.c` derives from —
  and would work against the push-back-to-upstream target above,
  since a GPLv3 fork could not be merged back.

  Practical consequence, and the reason this came up: **bash's own
  test files cannot be vendored** (bash is GPLv3). That is no loss.
  Its tests encode bash behaviour including extensions this shell
  deliberately does not have, so they would import failures that are
  not bugs. Using bash as a *live oracle* instead — `tests/diff/` —
  has the same authority, no licence entanglement, and no bash-isms.

## External references (potentially reusable ideas, not yet mined)

**Read in Iteration 280: pForth** (https://github.com/philburk/pforth),
reached by way of gitlab.com/mschwartz/mykesforth and its sibling
nixforth ("Phil Burk's pForth reimagined"), neither of which can be read
from here - GitLab renders its pages in the browser, and the container's
proxy does not allow gitlab.com. pForth is the closest published cousin
of this engine: portable C, a token dispatch, a saved dictionary image.
What it says about our choices, and the one thing worth taking:

- **A headerless image** - `ffSaveForth(file, entry, NameSize, CodeSize)`
  writes the names as their own chunk, and `NameSize` of 0 leaves them
  out entirely. Measured here: 21% of `kernel64-shell.img` is headers
  (17.5 KB of 80.8 KB, 13.2 KB of it names). **Settled: not wanted.**
  It would cost the `forth` builtin and any runtime lookup, and that
  builtin - a Forth prompt inside the shell, on the shell's own
  dictionary - is a main reason this shell exists. 17 KB is not worth
  it. Left here so it is not re-proposed.
- **Code-relative tokens** (`LOCAL_CODEREL_TO_ABS`): pForth stores
  secondaries as offsets from the code base, as Iterations 258-259 made
  this engine do, and reaches absolute addresses the same way. Nothing
  to take; it does confirm the choice was not exotic.
- **A chunked image file** (P4DI/P4NM/P4CD: info, names, code). Ours is
  one block with a fixpoint check. Chunks would only buy the optional
  name space above.
- Not applicable: pForth refuses an image whose cell size differs from
  the running engine's; this project cross-builds a separate image per
  width, which is the same answer.

Not read/evaluated in depth yet — listed here so a future session knows
where to look before reinventing something, rather than as an endorsement
of any specific approach. Update this list with findings (useful or not)
in `PROGRESS.md` once actually looked at.

- https://github.com/certik/bcompiler — incremental compiler/bootstrap
  ideas. Possibly relevant to phase 3 (self-hosted assembler) and the
  general bootstrapping-a-compiler-from-nothing problem this project
  keeps running into (see the cross-compile-host discussion above).
- https://github.com/gerryjackson/forth2012-test-suite — Forth semantic
  tests. Already the source of `tests/core-extra.fth`'s cases (see test
  suite strategy above); may have more directly-applicable cases to pull
  in the same way.
- https://github.com/larsbrinkhoff/lbForth — self-hosting/metacompiled
  Forth. Relevant to phases 3-4 (self-hosted assembler, JIT/AOT) as a
  reference for how another project structured metacompilation.
- https://github.com/rufig/spf — mature Forth implementation reference.
  Appears (unconfirmed) to be the same `spf` benchmarked in `README.md`'s
  historical numbers.
- https://github.com/lennart-benschop/sod32 — minimal Forth/kernel
  ideas. The SOD32 this project is derived from/compared against (see
  "Why RelF specifically" above) — this may be the canonical upstream
  rather than the mirror originally benchmarked against.
- https://github.com/kragen/stoneknifeforth — small/self-hosting Forth
  reference. Relevant to the "full self-hosting" end-state goal and
  phase 3 in particular: a from-nothing bootstrap is exactly the kind of
  problem this repository is working toward.
- https://github.com/tehologist/forthkit — eForth-derived Forth in a
  single ~440-line C file (`forth.c`), stdio.h only, outer and inner
  interpreter both in that one file. Relevant to goal 3 (minimalism) as
  a comparison point on kernel-construction philosophy: forthkit builds
  its ~24-word primitive kernel by calling a C-level `int_create()`
  directly for each word, rather than through a separate Forth-level
  cross-compiler script the way `cross.4`/`kernel.4` do — a notably
  different (smaller engine, less flexible/self-hosting for the kernel
  build step itself) tradeoff worth being aware of. Its own opcode
  dispatch is a plain `switch` over a full-cell (2-byte, in its case)
  opcode read from memory via offset arithmetic (SOD32-style indexed
  addressing, not RelF's direct-pointer addressing) — not itself prior
  art for the byte-granular-opcode idea in phase 5 above, but relevant
  to phases 1/3 (self-hosting, minimal bootstrap).
