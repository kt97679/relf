/*
 *  cv8.c - the RelF engine: a CV8 byte-stream interpreter.
 *
 *  RelF - Relative Forth
 *  Based on SOD32 by L.C. Benschop
 *  Copyright 2001 - 2005, Kirill Timofeev, kt97679@gmail.com
 *  The program is released under the GNU General Public License version 2.
 *  There is NO WARRANTY.
 *
 *  The only engine since Iteration 243, when it replaced relf.c (the
 *  cell engine). CV8.md describes the format and this engine in detail,
 *  and the measurements behind the design.
 *
 *  Code is a byte stream: one-byte opcodes, two- or three-byte calls
 *  to a byte offset from the image base, and a band of specialised
 *  opcodes for the kernel's hottest patterns. Dictionary headers are
 *  byte-granular and bodies unaligned, which is why the offset is not
 *  scaled; the engine never reads a header. Every reference in an
 *  image is relative, so an image loads anywhere with no relocation.
 *
 *  Cell width is the host's pointer width, chosen at compile time, and
 *  an image records the width it was built for. Images are native host
 *  endianness (little-endian only). Dispatch is computed-goto threaded
 *  code (GCC/Clang "labels as values").
 *
 *  Build:  cc -O2 -Wall -o relf64 cv8.c    (-m32 ... -o relf32 for 4-byte cells)
 *          cc -m32 -O2 -Wall -fno-pie -no-pie -o relf32 cv8.c
 *  The i386 build is non-PIE because PIE spends ebx on the GOT, which
 *  costs the TOS cache more than it saves (CV8.md 5.1). Those link the
 *  C library; the Makefile, on Linux on x86-64, i386, AArch64 and
 *  RISC-V, links engine/rt-linux.c instead - static, no library, 288 KB
 *  resident at start rather than 1.9 MB (Iteration 945; that file and
 *  the Makefile have the flags). This file is the same for both.
 *
 *  HISTORY OF THIS FILE. It was tools/lab/vm-lab.c, a lab engine with
 *  a dozen build-time knobs for measuring encodings, run through
 *  tools/lab/gen-tos.py (TOS caching) and gen-fold.py (the folded
 *  primitive;EXIT band). This file is that output, specialised to the
 *  one configuration that was measured best and the fold table
 *  inlined. The lab sources were removed with the attic at Iteration
 *  489; `git show 9513df0:attic/tools/lab/vm-lab.c` still has them,
 *  and nothing here depends on them.
 *
 *  ADDING A PRIMITIVE. An OS/libc one is escaped: append its PRIMITIVE
 *  line at the end of kernel.4's list, append its handler to
 *  escaped_prims[] and raise NESC. Nothing else moves; there are 256
 *  selectors. A hot one is direct: add it before ESCAPED in kernel.4,
 *  to direct_prims[] in the same position, and raise NDIRECT - which
 *  moves the synthetic opcodes and the folded band up by one. They must
 *  stay below the specialised band at 0x61; both cross.4 and this file
 *  check that.
 */

#include <unistd.h>
#include <termios.h>
#include <pwd.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <dirent.h>
#include <time.h>          /* LOCAL-TIME: time, gmtime_r - UTC since 544 (A16) */
#include <sys/resource.h>
#include <sys/stat.h>
#include <poll.h>
#include <stddef.h>
#include <sys/socket.h>   /* TCP-LISTEN, -ACCEPT, -CONNECT (Iteration 505) */
#include <netinet/in.h>
#include <arpa/inet.h>

/*  kernel.4's FD-POLL lays a struct pollfd out by hand, in two cells on
 *  the data stack: a 32-bit fd, then 16-bit events and revents, eight
 *  bytes in all. Refuse to build anywhere that is not the layout.  */
_Static_assert(sizeof(struct pollfd) == 8
               && offsetof(struct pollfd, events) == 4
               && offsetof(struct pollfd, revents) == 6
               && POLLIN == 1,
               "struct pollfd is not the layout kernel.4's FD-POLL assumes");

extern char **environ;

/* Process argv, exposed to Forth via SYS-ARGC/SYS-ARG below - argv[0]
 * and argv[1] (the program name and kernel-image path) are not part
 * of this; SYS-ARG(0) is argv[2], the first argument after the image
 * path, matching a shell's own convention of not exposing its own
 * name via the primitives that expose *its* arguments. */
static struct termios term_save;
static int term_saved;

static int g_argc;
static char **g_argv;
static int g_argbase = 2;   /* argv[g_argbase] is the program's first argument:
                               2 after an image's path, 1 when the image is
                               the executable's own (Iteration 506) */


/*  Call and slot operands name a BYTE offset from the image base: the
 *  scale is 0, because dictionary headers are byte-granular and bodies
 *  are not aligned (Iteration 243). It was 3 or 2 - the cell shift -
 *  while bodies were cell-aligned.  */
#define SCALE 0

/*  kernel.4's primitives, in PRIMITIVE order. The first NDIRECT have
 *  one-byte opcodes 0..NDIRECT-1; the NESC declared after ESCAPED - the
 *  OS/libc interface - are reached as ESC + a selector byte, and use no
 *  opcode of their own. Everything synthetic (LIT32, DOVAR, DODOES, the
 *  literal forms and the folded band) is numbered from NSYN = NDIRECT,
 *  so adding an escaped primitive moves nothing (Iteration 247). Until
 *  then it was numbered from the TOTAL, which left NESC opcodes unused
 *  and let every escaped primitive push the map towards the fixed
 *  specialised band. Both counts are checked against the tables in
 *  virtual_machine().  */
#include "cv8-ops.h"   /* NDIRECT, NESC and the dispatch tables: generated
                          from opcodes.tab (Iteration 518; CV8.md 2.2) */
#define NSYN    NDIRECT
#define VMPUSH PUSH
#define UNS8 unsigned char /* byte access; width-independent */

#if UINTPTR_MAX == 0xFFFFFFFFFFFFFFFFULL
typedef uint64_t UNS64; /* the VM's cell type - 8 bytes on this host */
typedef int64_t  INT64;
#define CELL_BYTES 8
#define CELL_SHIFT 3     /* log2(CELL_BYTES): primitive dispatch stride */
#elif UINTPTR_MAX == 0xFFFFFFFFUL
typedef uint32_t UNS64; /* the VM's cell type - 4 bytes on this host */
typedef int32_t  INT64;
#define CELL_BYTES 4
#define CELL_SHIFT 2
#else
#error "relf: unsupported pointer size (only 32-bit and 64-bit hosts are supported)"
#endif

/*  How much memory the VM gets: dictionary at the bottom, return and
 *  data stacks at the top (see rp/dsp below). Raised from 256K to 1M
 *  in Iteration 40, after a prebuilt shell image measured 253,256
 *  bytes - i.e. kernel64.img plus locals.4 plus shell.4 had come within
 *  a few KB of the old ceiling, with the stacks living in what was
 *  left. Overflowing it does not fail cleanly: the symptom is
 *  corrupted compilation reported as "Undefined word" against an
 *  empty name, nowhere near the actual cause. 1M is still small
 *  enough to be unremarkable and leaves real headroom for shell.4 to
 *  keep growing.  */
/*  The whole VM: image, all dictionary growth, and the two stacks at the
 *  top. 4 MB since Iteration 545 (QUESTIONS.md A17): the reach of a
 *  three-byte call, 22 bits - so every byte of the dictionary can be
 *  called, which at 16 MB it could not (CALL, would have mis-encoded a
 *  target past 4 MB, silently). The dictionary ends where the data stack
 *  begins: DICT-LIMIT gives that address, and ALLOT and HEADER check it.
 *  Data beyond that belongs in ALLOCATE's heap. It was said to be
 *  overridable at run time with RELF_MEMSIZE; nothing ever read it.  */
#define MEMSIZE (4 * 1024 * 1024)
/*  Room reserved for the return stack. Raised from 2048 in Iteration
 *  90: 2048 bytes is 256 cells, and each level of shell function
 *  recursion nests roughly a dozen Forth calls, so the return stack
 *  overflowed - segfaulting - at around fifteen levels, before
 *  shell.4's own MAX-POS-PARAM-DEPTH guard of 32 could report
 *  "recursion too deep". A limit that pre-empts a higher-level one
 *  turns a diagnosable error into a crash.  */
/*  CV8 operands are unaligned little-endian. Composed from bytes, not
 *  memcpy'd: GCC merges this into one ldrh/movzwl on x86, ARMv7 and
 *  AArch64, while on RISC-V the memcpy form compiled to byte loads, a
 *  stack round trip and a stack-protector check on every operand.  */
static inline UNS64 LD16(UNS64 a) {
    const UNS8 *p = (const UNS8 *)(uintptr_t)a;
    return (UNS64)p[0] | (UNS64)p[1] << 8;
}
#define OPND16(a) LD16(a)
static inline UNS64 LD32(UNS64 a) {
    const UNS8 *p = (const UNS8 *)(uintptr_t)a;
    return (UNS64)p[0] | (UNS64)p[1] << 8 | (UNS64)p[2] << 16 | (UNS64)p[3] << 24;
}

/*  The return stack: 1 MB since Iteration 956, 64 KB before. A shell
 *  function's call takes 352 bytes of it (a plain body) to 792 (a body
 *  with case, for, while, if and $( ) in it), and relfsh allows 1,000
 *  levels, as dash does; 64 KB held about 180. Untouched, it costs no
 *  memory: its pages are made resident only as it is used.  */
#define RSTACK_BYTES 1048576
/*  Room the data stack is allowed to occupy before it is declared
 *  overflowed. Nothing enforced this until Iteration 151: dsp simply
 *  descended out of its own region, through free space, and into the
 *  dictionary, silently rewriting compiled words from the top down
 *  until it eventually walked off the bottom of mem[] and took a
 *  SIGSEGV. The corruption came first and the crash came much later,
 *  which is why the symptom recorded above - "Undefined word" against
 *  an empty name - points nowhere near the cause.
 *
 *  512 KB since Iteration 958, 256 KB before: a `.` with arguments
 *  takes about 330 bytes of it a level, and stopped at 793 with "data
 *  stack overflow" before its 1,000-level guard (shared with functions,
 *  956) could fire. The floor it puts under the data stack sits at
 *  MEMSIZE-RSTACK_BYTES-DSTACK_BYTES = 2.5 MB from base, and the largest
 *  image this project builds ends near 140 KB - so the check fires with
 *  megabytes still between the stack and the dictionary, i.e. strictly
 *  BEFORE any corruption rather than after it. Untouched, it costs no
 *  memory: its pages are made resident only as it is used.  */
#define DSTACK_BYTES 524288

/*
 *  Macroses for memory access. Plain native access, both cell- and
 *  byte-granularity: no byte-order opinion of its own (see GOALS.md,
 *  phase 5). Correctness of any Forth-level code that compares whole
 *  cells of byte data (e.g. SEARCH-WORDLIST's name-comparison trick)
 *  doesn't depend on which convention this is, only that reads and
 *  writes agree with each other - which they trivially do here, since
 *  there's only one access path.
 */

#define CELL(reg) (*(UNS64*)(reg))
#define BYTE(reg) (*(UNS8*)(reg))

/*
 *  Macroses for stack access
 */

#define RS       CELL(rp)                    /* top of return stack     */
#define DS0      CELL(dsp)                   /* top of data stack       */
#define DS1      CELL(dsp + CELL_BYTES)      /* 2nd element on d.stack  */
#define DS2      CELL(dsp + 2 * CELL_BYTES)  /* 3d element on d.stack   */
#define DS3      CELL(dsp + 3 * CELL_BYTES)  /* 4th element on d.stack  */
/*  Both stacks grow DOWN, and both are checked on every push. A push
 *  is the only way either of them can grow, so this is the complete
 *  set of sites - there is no cheaper subset that still catches
 *  runaway recursion and runaway loops both. Measured on fib.4, which
 *  is call- and push-dense by construction: see PROGRESS.md's
 *  Iteration 151 entry for the numbers.  */
/*  GUARD (Iteration 253): instead of those compares, one unreadable
 *  page below each stack, and a SIGSEGV handler that says which one was
 *  hit. The pushes cost nothing, and the guard catches every push at
 *  the push itself - the compares leave SPILL() (LIT32 and friends)
 *  to be caught by the next checked push. Needs an MMU; build with
 *  -DGUARD=0 for a
 *  target without one, and the compares come back.  */
#ifndef GUARD
#define GUARD 1
#endif
#if GUARD
#define STACK_CHECK(c, which)
#else
#define STACK_CHECK(c, which) if (c) stack_fault(which);
#endif
#define PUSH(x)  do { dsp -= CELL_BYTES;                              \
                      STACK_CHECK(dsp < dsp_limit, 0)                 \
                      DS0 = x; } while (0)  /* pushes x to data stack  */
#define RPUSH(x) do { rp -= CELL_BYTES;                               \
                      STACK_CHECK(rp < rp_limit, 1)                   \
                      RS = x; } while (0)   /* pushes x to return stack*/

/*
 *  VM memory. +(MEM_ALIGN-1) is necessary to be able to allocate
 *  MEMSIZE bytes from a MEM_ALIGN-aligned address: CELL_BYTES, for
 *  native word access, or more.
 */

#if GUARD
/*  Aligned to 64 KB, and every stack boundary is a multiple of 64 KB,
 *  so the guards start on a page boundary for any page size up to that
 *  (4 KB on x86, 16 or 64 KB on some ARM systems). Aligned at run time,
 *  base rounded up within an array 64 KB longer, not by the linker
 *  (Iteration 945): a section aligned to 64 KB made the static i386
 *  link pad its file to the boundary, 28 KB of zeros. Untouched pages
 *  cost nothing.  */
#define MEM_ALIGN 65536
#else
#define MEM_ALIGN CELL_BYTES
#endif
static UNS8 mem[MEMSIZE + MEM_ALIGN - 1];

/*
 *  1st MEM_ALIGN-aligned address in mem array. Base address of the
 *  system.
 */

static UNS8 *base;

/* VM registers and related variables */

static UNS64  g_ip, g_rp, g_dsp;
#if GUARD
#define VMREGS UNS64 ip = g_ip, rp = g_rp, dsp = g_dsp, t;
#else
#define VMREGS UNS64 ip = g_ip, rp = g_rp, dsp = g_dsp, t; const UNS64 dsp_limit = g_dsp_limit, rp_limit = g_rp_limit;
#endif

/*  Floors for the two stacks, both set once in main() and never
 *  changed. Kept as plain variables rather than recomputed from base
 *  at each check so the hot path compares against something already
 *  in a register.  */
static UNS64 g_dsp_limit, g_rp_limit;

/*
 *  8-byte magic every image starts with: "RELF" + cell width + 3
 *  reserved bytes. Always 8 bytes on disk regardless of the engine's
 *  own cell width - it's a fixed file-format constant, not a cell.
 *  Plain byte comparison - see cross.4's SAVE-IMAGE for why this needs
 *  no endianness handling of its own.
 */

/*  Header bytes 0-7. Byte 6 is a FORMAT VERSION and byte 7 a FEATURE
 *  BITMAP, so an engine can tell what an image needs instead of the
 *  widths being implied by the magic string. Widening a field in future
 *  sets a bit here rather than breaking the format.  */
/*  Version 14 (Iteration 949): no new opcode - the headers' names packed
 *  and the count byte just before the body (CV8.md 4.2), which the engine
 *  never reads but every tool that does must know.
 *  Version 13 (Iteration 946): ten more - >?BRANCH =?BRANCH DUP?BRANCH at
 *  0x38-0x3A, (LOOP)BRANCH8 at 0x3B, and the pairs CELLS+ CELL+@ DUPC@
 *  DUP1- OVER+ DUP>R at 0x3C-0x3E, 0x71, 0x76, 0x78.
 *  Version 12 (Iteration 940): twelve superinstructions at 0x2C-0x37 -
 *  VAR@ and the operation after it, VAR@ VAR@, compare-and-branch.
 *  Version 11 (Iteration 939): the folded returns again - 23 "then EXIT"
 *  forms at 0x48-0x5E, chosen by relf's own counts; an image with one
 *  fails on a version-10 engine, which has no handler there.
 *  Version 10 (Iteration 539): 64 one-byte opcodes - the nine least
 *  executed direct primitives escaped, CHAR+ INVERT ALIGNED colon words
 *  again; the direct and synthetic bands renumbered (A15).
 *  Version 9 (Iteration 538): no folded returns - the nineteen "then
 *  EXIT" forms and LIT8;EXIT, ADDI;EXIT, EQI;EXIT gone; a body ends in
 *  EXIT, always (A15).
 *  Version 8 (Iteration 536): the folded returns renumbered, four that
 *  nothing used gone (<;EXIT DUP;EXIT ROT;EXIT R@;EXIT), and the nine
 *  superinstructions of 532-533 gone - simplicity first (A14).
 *  Version 7 (Iteration 528): the band 0x41-0x60 holds opcodes - +!
 *  first - and an opcode no table names traps instead of doing nothing,
 *  so an image with an opcode an older engine lacks fails loudly there.
 *  Version 6 (Iteration 517): the locals save stack is the engine's, and
 *  the five cells at offset 8 are one - LOCALS-FAILED's offset, the word
 *  called on an overflow or underflow. A version-5 image's first cell
 *  there is the old stack pointer's offset, not a word to call.
 *  Version 5 (Iteration 259): slot operands are relative to themselves.
 *  Version 4 (Iteration 258): the one-byte branches take two opcodes
 *  after the folded band, and loop and POSTPONE operands changed form.
 *  Version 2 (Iteration 243): the five locals cells moved out of the
 *  file header into the image itself, at offset 8 (see LOCHDR).
 *  Version 3 (Iteration 247): the synthetic opcodes are numbered from
 *  NDIRECT rather than from the total primitive count, so the same
 *  byte means something else in a version-2 image - measured, each way
 *  round it ran and crashed. */
#define CV8_VERSION 14
#define F_VARCALL 0x01   /* calls are 2 or 3 bytes                      */
#define F_VARSLOT 0x02   /* slot operands are 2 or 3 bytes              */
#define F_SPEC    0x04   /* specialised opcodes present                 */
#define F_LIT64   0x08   /* LIT64 may appear                            */
static const UNS8 IMAGE_MAGIC[8] = { 'C', 'V', '8', '0' + SCALE, CELL_BYTES,
    'L', CV8_VERSION, F_VARCALL | F_VARSLOT | F_SPEC | F_LIT64 };

/*
 *  write() wrapper: don't care about partial writes here, only used for
 *  short fixed error/usage messages before exit.
 */

static void write_str(int fd, const char *s);
#if !GUARD
static void stack_fault(int which) __attribute__((noreturn, cold));
#endif

/* Read/write the full requested amount, looping over short reads/writes.
 * Returns bytes transferred, or a negative value on a real error. */
static long full_read(int fd, void *buf, long count) {
    long total = 0, n;
    UNS8 *p = (UNS8*)buf;
    while (total < count) {
        n = read(fd, p + total, count - total);
        if (n == 0) break;   /* EOF, not an error */
        if (n < 0) return n; /* real error */
        total += n;
    }
    return total;
}

static long full_write(int fd, const void *buf, long count) {
    long total = 0, n;
    const UNS8 *p = (const UNS8*)buf;
    while (total < count) {
        n = write(fd, p + total, count - total);
        if (n < 0 && errno == EINTR) continue;    /* a caught signal: the rest still has to go (1013) */
        if (n < 0) return n;
        if (n == 0) return -1; /* no progress, avoid spinning forever */
        total += n;
    }
    return total;
}

static void write_str(int fd, const char *s) {
    (void)full_write(fd, s, (long)strlen(s));
}

/*
 *  Report an exhausted stack and stop. There is deliberately no
 *  attempt to recover into the Forth interpreter: by the time either
 *  pointer is out of bounds the system has usually been running away
 *  for a while, and ABORTing back into QUIT would need a working data
 *  stack to do it with. Diagnosing the condition is the whole point -
 *  what this replaces is silent dictionary corruption followed much
 *  later by a bare "Segmentation fault", which named neither the
 *  stack involved nor the fact that a stack was involved at all.
 *
 *  Status 70 (EX_SOFTWARE) rather than 1, so a test harness can tell
 *  an engine fault from a Forth-level ABORT.
 */

#if !GUARD
static void stack_fault(int which) {
    write_str(2, which ? "relf: return stack overflow\n"
                       : "relf: data stack overflow\n");
    exit(70);
}
#endif

/*  Traps (Iteration 556, Q21): a zero divisor - SIGFPE - or a bad
 *  address - SIGSEGV off the stack guards - is the CPU's, and killed the
 *  process, the shell with it, though a Forth error fails its command
 *  only (A24). The kernel registers a word with TRAP-XT! (extend.4's
 *  TRAPPED); a trap longjmps to main, which restarts the VM there on
 *  fresh stacks with the code on top - -10 or -9, Forth 2012's - and
 *  TRAPPED prints the message and THROWs to the innermost CATCH. With
 *  nothing registered, the message here and exit 70, as before.  */
#include <setjmp.h>
#include <signal.h>
static UNS64 g_trap_xt;
static volatile INT64 g_trap_code;
static sigjmp_buf g_trap_env;
static void term_restore(void);   /* the terminal, on the way out */
static void trap_restart(INT64 code) {
    g_trap_code = code;
    siglongjmp(g_trap_env, 1);
}
/*  A zero divisor where the processor does not trap one (Iteration 1014):
 *  AArch64 and RISC-V give a number, and 32-bit ARM's libgcc sends the
 *  process SIGFPE - a sent signal, which ends it, below: `forth '1 0 /'`
 *  ended the shell on ARM and printed 0 on the others. x86 traps.  */
#if defined(__x86_64__) || defined(__i386__)
#define CHECK_DIVISOR(d) ((void)0)
#else
static void write_str(int fd, const char *s);
static __attribute__((noinline, cold)) void zero_divisor(void) {
    if (g_trap_xt) trap_restart(-10);
    write_str(2, "relf: division by zero\n");
    term_restore();
    _exit(70);
}
#define CHECK_DIVISOR(d) do { if ((d) == 0) zero_divisor(); } while (0)
#endif
/*  A SIGFPE, SIGSEGV or SIGBUS that was sent - kill(2), sigqueue: a
 *  si_code of 0 or less - is not a fault (Iteration 958): its default
 *  action back and the signal again, which waits, blocked, until the
 *  handler returns, and then ends the process as it would any other
 *  shell's. `kill -SEGV $$` said "invalid memory address", status 1,
 *  where dash dies of the signal (139). A fault's si_code is above 0 -
 *  SI_KERNEL's too. The handlers are cold: compiled for size, not with
 *  the dispatch's aligned labels, which made them 370 bytes larger.  */
static struct sigaction g_sig_dfl;   /* all zero: SIG_DFL, no flags, no mask */
static __attribute__((noinline, cold)) int sent_signal(int sig, const siginfo_t *si) {
    if (si->si_code > 0) return 0;
    sigaction(sig, &g_sig_dfl, (struct sigaction *)0);
    kill(getpid(), sig);
    return 1;
}
#if !GUARD
static __attribute__((cold)) void fpe_trap(int sig, siginfo_t *si, void *uc) {
    (void)uc;
    if (sent_signal(sig, si)) return;
    if (g_trap_xt) trap_restart(-10);
    write_str(2, "relf: division by zero\n");
    term_restore();
    _exit(70);
}
static __attribute__((cold)) void segv_trap(int sig, siginfo_t *si, void *uc) {
    (void)uc;
    if (sent_signal(sig, si)) return;
    if (g_trap_xt) trap_restart(-9);
    write_str(2, "relf: segmentation fault\n");
    term_restore();
    _exit(70);
}
#endif

#if GUARD
#include <sys/mman.h>
/*  The regions, top down:
 *      [rfloor, MEMSIZE)          return stack
 *      [rfloor - page, rfloor)    GUARD: return stack overflow
 *      [dfloor + page, ...)       data stack
 *      [dfloor, dfloor + page)    GUARD: data stack overflow - and the
 *                                 dictionary growing up into the stacks
 *  Both guard pages come out of the data stack's space, so nothing else
 *  moves; the data stack is two pages shallower. The messages and the
 *  status are stack_fault()'s. _exit, not exit: this runs in a signal
 *  handler, and the output buffer may be half-written.  */
static void term_restore(void);   /* the terminal, on the way out */
static UNS64 g_dguard, g_rguard, g_page;
/*  A guard hit is a THROW too, where a trap word is registered
 *  (Iteration 586, the eighth review): -3 at the data stack's guard,
 *  -5 at the return stack's, Forth 2012's codes. `forth ': X RECURSE ;
 *  X'` ended the shell with 70 though a Forth error fails its command
 *  only (A24). main restarts the VM 1 KB above the floors, inside the
 *  runaway region that the THROW discards - as for any trap (556). The
 *  data stack's top lies just under the return stack's guard, so that
 *  page also catches a data stack UNDERFLOW past its top: the VM keeps
 *  its pointers in locals, so this cannot tell which, and says both.  */
/*  SIGFPE comes here too since 958 - one handler for the three traps, as
 *  relfasm64 has: a zero divisor is -10, Forth 2012's code.  */
static __attribute__((cold)) void guard_trap(int sig, siginfo_t *si, void *uc) {
    UNS64 a = (UNS64)(uintptr_t)si->si_addr;
    INT64 code = -9;                              /* 556: a THROW, if it can */
    const char *msg = "relf: segmentation fault (not a stack guard)\n";
    (void)uc;
    if (sent_signal(sig, si)) return;
    if (sig == SIGFPE) {
        code = -10;  msg = "relf: division by zero\n";
    } else if (a >= g_dguard && a < g_dguard + g_page) {
        code = -3;   msg = "relf: data stack overflow\n";
    } else if (a >= g_rguard && a < g_rguard + g_page) {
        code = -5;   msg = "relf: return stack overflow or data stack underflow\n";
    }
    if (g_trap_xt) trap_restart(code);
    write_str(2, msg);
    term_restore();
    _exit(70);
}
static void install_guards(UNS8 *b) {
    UNS64 dfloor = (UNS64)(uintptr_t)b + MEMSIZE - RSTACK_BYTES - DSTACK_BYTES;
    UNS64 rfloor = (UNS64)(uintptr_t)b + MEMSIZE - RSTACK_BYTES;
    struct sigaction sa;
    g_page = (UNS64)sysconf(_SC_PAGESIZE);
    g_dguard = dfloor;
    g_rguard = rfloor - g_page;
    if (mprotect((void *)(uintptr_t)g_rguard, g_page, PROT_NONE) != 0
        || mprotect((void *)(uintptr_t)g_dguard, g_page, PROT_NONE) != 0) {
        write_str(2, "relf: cannot protect the stack guard pages\n");
        exit(70);
    }
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = guard_trap;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, (struct sigaction *)0);
    sigaction(SIGBUS, &sa, (struct sigaction *)0);
    sigaction(SIGFPE, &sa, (struct sigaction *)0);
}
#endif

/*
 *  Multiply two cell-width unsigned numbers *a and *b.
 *  High half of the double-width result in *a, low half in *b.
 *  Divide a double-width unsigned number (high half *b, low half *c) by
 *  a cell-width unsigned number in *a. Quotient in *b, remainder in *c.
 *
 *  On a 64-bit host this needs a genuine 128-bit intermediate (the
 *  GCC/Clang __int128 extension); on a 32-bit host a plain "unsigned
 *  long long" (guaranteed >=64 bits by the C standard) is already wide
 *  enough for a 64-bit intermediate, no extension needed.
 */

#if CELL_BYTES == 8
static void umul(UNS64 *a, UNS64 *b) {
    unsigned __int128 p = (unsigned __int128)(*a) * (unsigned __int128)(*b);
    *a = (UNS64)(p >> 64);
    *b = (UNS64)p;
}
static void udiv(UNS64 *a, UNS64 *b, UNS64 *c) {
    unsigned __int128 dividend =
        ((unsigned __int128)(*b) << 64) | (unsigned __int128)(*c);
    UNS64 divisor = *a;
    CHECK_DIVISOR(divisor);
    *b = (UNS64)(dividend / divisor);
    *c = (UNS64)(dividend % divisor);
}
#else
static void umul(UNS64 *a, UNS64 *b) {
    unsigned long long p = (unsigned long long)(*a) * (unsigned long long)(*b);
    *a = (UNS64)(p >> 32);
    *b = (UNS64)p;
}
static void udiv(UNS64 *a, UNS64 *b, UNS64 *c) {
    unsigned long long dividend =
        ((unsigned long long)(*b) << 32) | (unsigned long long)(*c);
    UNS64 divisor = *a;
    CHECK_DIVISOR(divisor);
    *b = (UNS64)(dividend / divisor);
    *c = (UNS64)(dividend % divisor);
}
#endif

/*
 *  virtual machine I/O primitives' shared state
 */

#define NOPENMODES 11
static const int open_flags[NOPENMODES] = {
    O_WRONLY | O_CREAT | O_TRUNC,  /* w  */
    O_WRONLY | O_CREAT | O_TRUNC,  /* wb : same, no text/binary distinction */
    O_RDONLY,                      /* r  */
    O_RDONLY,                      /* rb */
    O_RDWR,                        /* r+ */
    O_RDWR,                        /* r+b */
    O_WRONLY | O_CREAT | O_APPEND, /* a  - added for shell.4's ">>" (see
                                       PROGRESS.md, Iteration 7): none of
                                       the original six modes create a
                                       missing file *without* truncating
                                       it, which append redirection needs */
    O_WRONLY | O_CREAT | O_APPEND, /* ab : same */
    /*  CREATE-FILE's readable modes: kernel.4 maps R/O and R/W here.
     *  Until Iteration 245 it masked every mode down to w/wb, so a file
     *  created R/W could not be read back.  */
    O_RDWR | O_CREAT | O_TRUNC,    /* w+  */
    O_RDWR | O_CREAT | O_TRUNC,    /* w+b */
    /*  set -C: create, but refuse a file that is already there. POSIX
     *  gives the shell O_EXCL for noclobber, which also lets `> /dev/null`
     *  through, since the open succeeds on a device (Iteration 305).  */
    O_WRONLY | O_CREAT | O_EXCL,   /* x */
};

/*
 *  This function reads binary forth image from file into memory.
 */

#define MAX_THREADS 4096
#define MAX_TAILS 16
/*  The locals cell (CV8.md 6.3) at image offset 8, which kernel.4
 *  reserves and shadow.4 fills in when it loads: the offset of
 *  LOCALS-FAILED, the Forth word that reports a save-stack overflow or
 *  underflow. It lives in the image rather than the file header so that
 *  it is valid as soon as shadow.4 is loaded, not only after a save and
 *  reload - a word using locals can run while the shell is compiled. */
#define LOCHDR(k) CELL(cbase + 8 + (k) * CELL_BYTES)

/*  The locals save stack (Iteration 517; the Forth side's until then,
 *  found through five cells at offset 8). Each LSAVE pushes a slot's
 *  value, each LRESTORE pops it back; the one cell left at offset 8
 *  names the Forth word that reports an overflow or underflow.
 *  4096 since Iteration 90, raised from 256: each nested shell construct
 *  declares several locals, so 256 ran out at about fifteen levels of
 *  function recursion - shallower than shell.4's own MAX-POS-PARAM-DEPTH
 *  of 32, so the shell's "recursion too deep" could never fire and the
 *  user got this ABORT instead. A limit that pre-empts a higher-level
 *  one is worse than a larger limit.  */
#define LSAVE_MAX 4096
static UNS64 lsave_stack[LSAVE_MAX];
static long lsave_sp;

/*  An image may be the executable's own: appended to the engine, and
 *  followed by a trailer - "RELFIMG1" and the image's length, eight
 *  bytes little-endian. `relfsh` is built that way (tools/embed.sh), so
 *  the shell is one file and needs no wrapper script (Iteration 506).
 *  Returns the descriptor, positioned at the image, or -1.  */
static int embedded_image(const char *self, long *len) {
    UNS8 t[16];
    UNS64 n = 0;
    off_t end;
    int i, fd = self ? open(self, O_RDONLY) : -1;
    if (fd < 0) return -1;
    end = lseek(fd, 0, SEEK_END);
    if (end < 16 || lseek(fd, end - 16, SEEK_SET) < 0 || full_read(fd, t, 16) != 16
        || memcmp(t, "RELFIMG1", 8) != 0) {
        close(fd);
        return -1;
    }
    for (i = 7; i >= 0; i--) n = (n << 8) | t[8 + i];
    if (n == 0 || (off_t)n > end - 16 || lseek(fd, end - 16 - (off_t)n, SEEK_SET) < 0) {
        close(fd);
        return -1;
    }
    *len = (long)n;
    return fd;
}

static void load_image_fd(int fd, long limit);

static void load_image(const char *name) {
    int fd = open(name, O_RDONLY);
    if (fd < 0) {
        write_str(2, "Cannot open image file.\n");
        exit(2);
    }
    load_image_fd(fd, -1);
}

/*  From fd's current offset; limit is the image's length in bytes, or
 *  -1 to read to the end of the file.  */
static void load_image_fd(int fd, long limit) {
    long len;
    UNS8 magic[8];
    UNS64 ntails, nthreads;
    UNS64 heads[MAX_THREADS];
    long i;

    if (full_read(fd, magic, 8) != 8 || memcmp(magic, IMAGE_MAGIC, 5) != 0) {
        write_str(2, "not a RelF image, or built for a different encoding "
                     "or cell width.\n");
        exit(2);
    }
    /*  Bytes 6-7 are a format version and a FEATURE BITMAP. The engine
     *  runs any image whose required features it implements, so adding
     *  a feature does not invalidate older images. A VERSION change is a
     *  different matter - it is what changes when a byte's meaning
     *  does - so only this engine's own version is run, older or newer
     *  being refused alike. Until Iteration 247 only newer ones were.  */
    if (magic[6] != IMAGE_MAGIC[6]) {
        write_str(2, "image is a different CV8 format version than this engine\n");
        exit(2);
    }
    if (magic[7] & ~IMAGE_MAGIC[7]) {
        write_str(2, "image needs CV8 features this engine was not built "
                     "with (varcall/varslot/spec/lit64)\n");
        exit(2);
    }
    /*
     *  Header, after the magic: the newest word's NFA as an offset, the
     *  number of DOES> tail entries, then that many (word number, byte
     *  offset) pairs.
     *
     *  The word table is DERIVED, not saved - it holds absolute
     *  addresses and would not survive relocation. It is rebuilt here by
     *  walking the link chain, which is the same walk FIND does. The
     *  tail entries exist because a DOES>-created word's body begins
     *  with a call to a MID-WORD address, and a call token can only name
     *  a word start; there are exactly two such addresses in the image,
     *  so the header describes how to finish deriving the table rather
     *  than carrying the table itself.
     */
    /*  The word list is HASHED, so there is no single chain to walk and
     *  the header carries every thread head: a count, then that many
     *  START-relative offsets. Only SOD16 uses them - it is the one
     *  encoding that names a call by word NUMBER - but the header has
     *  one shape for every encoding.  */
    if (full_read(fd, (UNS8*)&nthreads, CELL_BYTES) != CELL_BYTES) {
        write_str(2, "Truncated image header.\n");
        exit(2);
    }
    if (nthreads < 1 || nthreads > MAX_THREADS) {
        write_str(2, "Image declares an impossible thread count.\n");
        exit(2);
    }
    for (i = 0; i < nthreads; i++)
        if (full_read(fd, (UNS8*)&heads[i], CELL_BYTES) != CELL_BYTES) {
            write_str(2, "Truncated image header.\n");
            exit(2);
        }
    if (full_read(fd, (UNS8*)&ntails, CELL_BYTES) != CELL_BYTES) {
        write_str(2, "Truncated image header.\n");
        exit(2);
    }
    if (ntails > MAX_TAILS) {
        write_str(2, "Image declares too many DOES> tails.\n");
        exit(2);
    }
    /*  The DOES> tail entries are SKIPPED, not stored. They named a word
     *  and an offset into it for the word table, which nothing builds
     *  any more; the bytes still have to be consumed to reach what
     *  follows. There were two copies of this loop - one under #if SPEC
     *  and one after it disabled by `if (0)` - which differed only in
     *  where they put a value neither of them needed.  */
    for (i = 0; i < (long)ntails; i++) {
        UNS64 w_, o_;
        if (full_read(fd, (UNS8*)&w_, CELL_BYTES) != CELL_BYTES ||
            full_read(fd, (UNS8*)&o_, CELL_BYTES) != CELL_BYTES) {
            write_str(2, "Truncated image header.\n");
            exit(2);
        }
    }
    base = (UNS8*)(((UNS64)(uintptr_t)mem + MEM_ALIGN - 1)
                    & ~(UNS64)(MEM_ALIGN - 1));
    len = full_read(fd, base, limit < 0 ? MEMSIZE
                    : limit - (long)(8 + CELL_BYTES * (2 + nthreads + 2 * ntails)));
    close(fd);
    if (len < 0) {
        write_str(2, "Error reading image file.\n");
        exit(2);
    }

    /*  Nothing here reads a dictionary link. Only SOD16 named a call by
     *  word NUMBER and so needed a number->address table built by
     *  walking the chain at load; CV8 computes a call target from the
     *  address. That is what lets the byte-header layout change a
     *  link's encoding without the engine knowing or caring, and it is
     *  why the header still carries the thread heads even though this
     *  loader ignores them.
     *
     *  The table construction was left here behind an unconditional
     *  `return` when SOD16 was retired from the engine; it is deleted
     *  now that SOD16 is retired from the tree.  */
}

/*
 *  Virtual machine itself: computed-goto threaded dispatch. Each
 *  handler is a labeled block ending in NEXT. A direct primitive's
 *  opcode is its position in kernel.4's PRIMITIVE list; an escaped
 *  one's selector is its position after ESCAPED (CV8.md 2.2).
 */

#define NSIG_FLAGS 65
static volatile sig_atomic_t sig_flag[NSIG_FLAGS];
/*  No signal is 0: its flag says that another is up (Iteration 1022). The
 *  shell asks at every command, and nearly always there is none.  */
static void sig_catch(int sig) { if (sig > 0 && sig < NSIG_FLAGS) sig_flag[0] = sig_flag[sig] = 1; }
/*  ^C into Forth (Iteration 571, A31): SIGACTION's action 4. A runaway
 *  word in the forth builtin never returns to the shell, which looks at
 *  the flags only between commands - `forth ': S BEGIN 0 UNTIL ; S'`
 *  could not be stopped. With action 4 a SIGINT takes the traps' route
 *  instead: the VM restarts in the trap word with -28, Forth 2012's user
 *  interrupt, which THROWs to the builtin's CATCH. Not while calloc, free
 *  or realloc is running - jumping out of one leaves the heap broken -
 *  so there it only raises the flag; the next ^C lands elsewhere.  */
static volatile sig_atomic_t g_in_alloc;
static void sig_int_throw(int sig) {
    if (g_trap_xt && !g_in_alloc) trap_restart(-28);
    sig_catch(sig);
}

#define PROF(k)
#define PROFIP(a)
#define PROFDUMP

/*
 *  Buffered terminal I/O.
 *
 *  KEY and EMIT used to do one read(2) or write(2) PER CHARACTER. On a
 *  host where a syscall is cheap that is merely wasteful; on real
 *  hardware with the usual mitigations it dominates every workload that
 *  touches text. Running the 616-case CORE corpus made 26,950 one-byte
 *  reads of stdin and 5,373 one-byte writes: 32,357 syscalls against
 *  SOD32's 59 for the identical input, because SOD32 reads in blocks.
 *
 *  That is not a small constant. Measured on two machines, the same
 *  build was 5x slower on the faster CPU, purely because its syscalls
 *  cost more - and the constant is identical for every stage, so it also
 *  compressed every ratio in the comparison towards 1.0 and hid the
 *  differences the benchmarks exist to show.
 *
 *  Ordering is the thing to get right. Output is flushed before any
 *  read of stdin, so a prompt appears before the input it asks for;
 *  before any other write to fd 1, so interleaving is preserved; and
 *  before exit, fork and exec, so nothing is lost or duplicated into a
 *  child.
 *
 *  What a flush could not write - a full disk, a closed descriptor - is
 *  kept in t_oerr until a WRITE of no bytes asks: `echo x > f` on a full
 *  disk had been a success (Iteration 1013).
 */
#define TIOBUF 4096
static UNS8 t_obuf[TIOBUF];
static int  t_olen = 0, t_oerr = 0;


#define NOINLINE_IO __attribute__((noinline))
/*  One read(2) or write(2): the count, or -errno.  */
NOINLINE_IO static long t_read(int fd, UNS64 a, UNS64 u) {
    long n = read(fd, (void *)(uintptr_t)a, (size_t)u);
    return n < 0 ? -(long)errno : n;
}

/*  RAW-MODE's terminal state (Iteration 254). One saved setting, for
 *  the one descriptor raw mode was turned on for, and the process that
 *  did it: a forked child that exits must not hand its parent's
 *  terminal back to line mode. term_restore() is called on every way
 *  out - BYE, SYS-EXIT and the stack guard's handler, where tcsetattr
 *  is async-signal-safe - so a program that ends in raw mode does not
 *  leave the terminal that way.  */
static struct termios t_saved;
static int t_raw_fd = -1;
static pid_t t_raw_pid;

static void term_restore(void) {
    if (t_raw_fd >= 0 && getpid() == t_raw_pid)
        tcsetattr(t_raw_fd, TCSANOW, &t_saved);
}

/*  Raw mode is "cbreak": no line editing and no echo, a byte at a time,
 *  but signal keys still work - Ctrl-C still interrupts - and output
 *  processing is untouched, so newlines still print as newlines.  */
NOINLINE_IO static long t_rawmode(int fd, int on) {
    struct termios t;
    if (!on) {
        if (t_raw_fd != fd) return 0;
        if (tcsetattr(fd, TCSANOW, &t_saved) < 0) return -(long)errno;
        t_raw_fd = -1;
        return 0;
    }
    if (tcgetattr(fd, &t) < 0) return -(long)errno;
    if (t_raw_fd < 0) { t_saved = t; t_raw_fd = fd; t_raw_pid = getpid(); }
    t.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    if (tcsetattr(fd, TCSANOW, &t) < 0) return -(long)errno;
    return 0;
}

/*  poll(2) on n structs at a, waiting ms milliseconds (-1: for ever):
 *  the number ready, 0 on timeout, or -errno.  */
NOINLINE_IO static long t_poll(UNS64 a, UNS64 n, UNS64 ms) {
    int r = poll((struct pollfd *)(uintptr_t)a, (nfds_t)n, (int)(INT64)ms);
    return r < 0 ? -(long)errno : r;
}

NOINLINE_IO static long t_write(int fd, UNS64 a, UNS64 u) {
    long n = write(fd, (const void *)(uintptr_t)a, (size_t)u);
    return n < 0 ? -(long)errno : n;
}

NOINLINE_IO static void t_flush(void) {
    if (t_olen) { if (full_write(1, t_obuf, t_olen) < 0) t_oerr = errno; t_olen = 0; }
}

NOINLINE_IO static void t_put(UNS8 c) {
    if (t_olen == TIOBUF) t_flush();
    t_obuf[t_olen++] = c;
}

static void virtual_machine(void) {
    VMREGS
    UNS64 tos = CELL(dsp); dsp += CELL_BYTES;       /* fill */
#define NOS CELL(dsp)
#define PUSHT(x) do { UNS64 v_ = (x); dsp -= CELL_BYTES;         \
        STACK_CHECK(dsp < dsp_limit, 0)                              \
        CELL(dsp) = tos; tos = v_; } while (0)
#define POPT() do { tos = CELL(dsp); dsp += CELL_BYTES; } while (0)
#undef VMPUSH
#define VMPUSH PUSHT
#define SPILL() do { dsp -= CELL_BYTES; CELL(dsp) = tos; } while (0)
#define FILLNEXT() do { POPT(); NEXT(); } while (0)
/*  A CV8 branch operand is a signed 16-bit BYTE offset. The 16-bit
 *  encodings measured it in tokens and needed the doubling; they are
 *  retired, so there is one form.  */
#define BROFF(a) ((int16_t)LD16(a))
    /* CV8: byte stream. b < 0x80 is an opcode; otherwise b and the next
     * byte are a 15-bit scaled offset from the image base. */
    const UNS64 cbase = (UNS64)(uintptr_t)base;
    /*  The direct primitives, in kernel.4 order: opcodes 0..NDIRECT-1.  */
    static const void *const direct_prims[] = { CV8_OPS_DIRECT };
    /*  The escaped primitives, in kernel.4 order after ESCAPED:
     *  selectors 0..NESC-1.  */
    static const void *const escaped_prims[] = { CV8_OPS_ESCAPED };
    /*  Every opcode that is not a direct primitive. The synthetic ones
     *  and the folded band are numbered from NSYN, and move when a
     *  DIRECT primitive is added; the specialised band, LIT64 and ESC
     *  are fixed. The folded order is kernel.4's fold list.  */
    static const void *const other_ops[128] = { CV8_OPS_OTHER };
    _Static_assert(sizeof direct_prims / sizeof *direct_prims == NDIRECT,
                   "NDIRECT does not match the direct primitive table");
    _Static_assert(sizeof escaped_prims / sizeof *escaped_prims == NESC,
                   "NESC does not match the escaped primitive table");
    _Static_assert(NSYN + 5 + 23 + 2 <= 0x61,
                   "the folded band has reached the specialised band");
    /*  The opcode table, and the selector table ESC indexes with a whole
     *  byte - so a selector past NESC lands on a diagnosis, not past
     *  the end of an array.  */
    const void *cv8_tab[128], *esc_tab[256];
    { int i_;
      for (i_ = 0; i_ < 128; i_++)
          cv8_tab[i_] = i_ < NDIRECT ? direct_prims[i_]
                      : other_ops[i_] ? other_ops[i_] : &&L_badop;
      for (i_ = 0; i_ < 256; i_++)
          esc_tab[i_] = i_ < NESC ? escaped_prims[i_] : &&L_badesc; }
#define dispatch cv8_tab
    /*  Same handlers, but indexed by the whole byte: 0x80-0xFF all land
     *  on do_call, so no test is needed to tell an opcode from a call. */
    const void *dtab256[256];
    { int i_, n_ = (int)(sizeof dispatch / sizeof dispatch[0]);
      for (i_ = 0; i_ < 256; i_++)
          dtab256[i_] = (i_ < n_ && i_ < 128) ? dispatch[i_] : &&do_call; }

/*  Every handler keeps its own opcode dispatch (what the branch predictor
 *  needs), but the call path - decode, RPUSH, limit check - exists once.
 *  GCC otherwise replicates ~50 bytes of it into all ~120 handlers.  */
#define NEXT() do { \
        PROFIP(ip); t = BYTE(ip); ip += 1; PROF(t); goto *dtab256[t]; \
    } while (0)

    NEXT();
do_call:
    /*  ip is already past the first byte here.  */
    if (t & 0x40) { t = ((t & 0x3F) << 16) | ((UNS64)BYTE(ip) << 8) | BYTE(ip + 1);
                    ip += 2; }
    else          { t = ((t & 0x3F) << 8) | BYTE(ip); ip += 1; }
    PROF(256); RPUSH(ip); ip = cbase + (t << SCALE);
    NEXT();

L_noop:    /* noop    */ NEXT();
L_exit:    /* exit    */ ip = RS; rp += CELL_BYTES; NEXT();
L_lit: PUSHT(OPND16(ip)); ip += 2; NEXT();
L_lit8: PUSHT(BYTE(ip)); ip += 1; NEXT();
L_lit32: SPILL();   /* lit32   */ { UNS64 v = LD32(ip);
                           if (v & 0x80000000u) v |= ~(UNS64)0xFFFFFFFFu;
                           PUSH(v); ip += 4; } FILLNEXT();
/*  Specialised opcodes at 0x61 (they were at 0x60 until a 69th
 *  primitive pushed the folded band onto it), each borrowed from
 *  another VM (CV8.md 11). */
/*  A slot operand is the variable's offset from the OPERAND itself
 *  (Iteration 259; from the image base until then): two bytes, 15 bits
 *  signed, or three with the top bit set, 23 bits signed. Code sits a
 *  few hundred bytes after the variables it uses, so nine in ten are the
 *  short form, where half were. SEXT sign-extends a b-bit field at
 *  either cell width.  */
#define SEXT(v, b) (((v) ^ ((UNS64)1 << ((b) - 1))) - ((UNS64)1 << ((b) - 1)))
#define SLOT() (t = BYTE(ip), \
        (t & 0x80) ? (t = ((t & 0x7F) << 16) | ((UNS64)BYTE(ip + 1) << 8) \
                         | BYTE(ip + 2), ip += 3, ip - 3 + (SEXT(t, 23) << SCALE)) \
                   : (t = (t << 8) | BYTE(ip + 1), ip += 2, ip - 2 + (SEXT(t, 15) << SCALE)))
L_lit0: PUSHT(0); NEXT();
L_lit1: PUSHT(1); NEXT();
L_litm1: PUSHT(~(UNS64)0); NEXT();
L_vf: { UNS64 a = SLOT(); PUSHT(CELL(a)); } NEXT();
L_vs: { UNS64 a = SLOT(); CELL(a) = tos; POPT(); } NEXT();
L_lsave: { UNS64 a = SLOT();
    if (lsave_sp >= LSAVE_MAX) { VMPUSH(1); goto locals_failed; }
    lsave_stack[lsave_sp++] = CELL(a); } NEXT();
L_lrest: { UNS64 a = SLOT();
    if (lsave_sp <= 0) { VMPUSH(2); goto locals_failed; }
    CELL(a) = lsave_stack[--lsave_sp]; } NEXT();
locals_failed:   /* 1 overflow, 2 underflow: LOCALS-FAILED says which, and aborts */
    if (!LOCHDR(0)) { write_str(2, "relf: locals save stack overflow or underflow\n"); exit(70); }
    RPUSH(ip); ip = cbase + LOCHDR(0); NEXT();
L_lstore: { UNS64 a = SLOT(); CELL(a) = tos; POPT(); } NEXT();
L_lzero:  { UNS64 a = SLOT(); CELL(a) = 0; } NEXT();
/*  The kernel's hottest tiny colon words, as opcodes (Gforth-style
 *  primitive selection). The translator substitutes one only where the
 *  compiled body is exactly the definition implemented here.  */
L_zeq: tos = -(UNS64)(tos == 0); NEXT();
L_sub: tos = NOS - tos; dsp += CELL_BYTES; NEXT();
L_ne: tos = -(UNS64)(NOS != tos); dsp += CELL_BYTES; NEXT();
L_zlt: tos = -(UNS64)((INT64)tos < 0); NEXT();
L_sgt: tos = -(UNS64)((INT64)tos < (INT64)NOS); dsp += CELL_BYTES; NEXT();
L_2dup: { UNS64 a_ = NOS, b_ = tos; PUSHT(a_); PUSHT(b_); } NEXT();
L_2drop: tos = CELL(dsp + CELL_BYTES); dsp += 2 * CELL_BYTES; NEXT();
L_onep: tos += 1; NEXT();
L_cellp: tos += CELL_BYTES; NEXT();
L_cells: tos <<= CELL_SHIFT; NEXT();
L_onem: tos -= 1; NEXT();
L_count: { UNS64 a_ = tos; tos = a_ + 1; PUSHT(BYTE(a_)); } NEXT();
L_addi: tos += (UNS64)(INT64)(int8_t)BYTE(ip); ip += 1; NEXT();
L_eqi: tos = -(UNS64)(tos == (UNS64)(INT64)(int8_t)BYTE(ip)); ip += 1; NEXT();
/*  The folded returns (Iteration 939): an operation and the EXIT after it
 *  in one dispatch - the compilers rewrite the operation's byte where a
 *  body ends (EXIT,). The set is relf's own counts' (opcodes.tab).  */
#define EXITNEXT() do { ip = RS; rp += CELL_BYTES; NEXT(); } while (0)
LX_drop: POPT(); EXITNEXT();
LX_cfetch: tos = BYTE(tos); EXITNEXT();
LX_fetch: tos = CELL(tos); EXITNEXT();
LX_cstore: BYTE(tos) = (UNS8)NOS; tos = CELL(dsp + CELL_BYTES); dsp += 2 * CELL_BYTES; EXITNEXT();
LX_store: CELL(tos) = NOS; tos = CELL(dsp + CELL_BYTES); dsp += 2 * CELL_BYTES; EXITNEXT();
LX_and: tos &= NOS; dsp += CELL_BYTES; EXITNEXT();
LX_or: tos |= NOS; dsp += CELL_BYTES; EXITNEXT();
LX_xor: tos ^= NOS; dsp += CELL_BYTES; EXITNEXT();
LX_fromr: PUSHT(RS); rp += CELL_BYTES; EXITNEXT();
LX_tor: RPUSH(tos); POPT(); EXITNEXT();
LX_eq: tos = -(UNS64)(NOS == tos); dsp += CELL_BYTES; EXITNEXT();
LX_ult: tos = -(UNS64)(NOS < tos); dsp += CELL_BYTES; EXITNEXT();
LX_plus: tos += NOS; dsp += CELL_BYTES; EXITNEXT();
LX_plusstore: CELL(tos) += CELL(dsp); tos = CELL(dsp + CELL_BYTES); dsp += 2 * CELL_BYTES; EXITNEXT();
LX_lit0: PUSHT(0); EXITNEXT();
LX_lit1: PUSHT(1); EXITNEXT();
LX_litm1: PUSHT(~(UNS64)0); EXITNEXT();
LX_vs: { UNS64 a = SLOT(); CELL(a) = tos; POPT(); } EXITNEXT();
LX_zeq: tos = -(UNS64)(tos == 0); EXITNEXT();
LX_sub: tos = NOS - tos; dsp += CELL_BYTES; EXITNEXT();
LX_2drop: tos = CELL(dsp + CELL_BYTES); dsp += 2 * CELL_BYTES; EXITNEXT();
LX_onep: tos += 1; EXITNEXT();
LX_onem: tos -= 1; EXITNEXT();
/*  The superinstructions (Iteration 940): the pairs relf's counts put first,
 *  each one dispatch. VAR@ and the operation after it - the slot after the
 *  opcode is the VAR@'s, as for VAR@ - and two VAR@s, a slot each.  */
L_vfplus:   { UNS64 a = SLOT(); tos += CELL(a); } NEXT();                       /* VAR@ +    */
L_vflt:     { UNS64 a = SLOT(); tos = -(UNS64)((INT64)tos < (INT64)CELL(a)); } NEXT();  /* VAR@ < */
L_vfcfetch: { UNS64 a = SLOT(); PUSHT(BYTE(CELL(a))); } NEXT();                 /* VAR@ C@   */
L_vfonep:   { UNS64 a = SLOT(); PUSHT(CELL(a) + 1); } NEXT();                   /* VAR@ 1+   */
L_vfzeq:    { UNS64 a = SLOT(); PUSHT(-(UNS64)(CELL(a) == 0)); } NEXT();        /* VAR@ 0=   */
L_vfswap:   { UNS64 a = SLOT(); dsp -= CELL_BYTES; CELL(dsp) = CELL(a); } NEXT();  /* VAR@ SWAP: under the top */
L_2vf:      { UNS64 a = SLOT(); UNS64 b = SLOT(); PUSHT(CELL(a)); PUSHT(CELL(b)); } NEXT();   /* VAR@ VAR@ */
/*  A comparison and ?BRANCH's test - which branches when the flag is FALSE -
 *  in one dispatch; the offset after it is ?BRANCH's, from its own place.  */
L_zeqbr:  t = tos; POPT(); if (!t) ip += 2; else ip += BROFF(ip); NEXT();
L_andbr:  t = NOS & tos; POPT(); POPT(); if (t) ip += 2; else ip += BROFF(ip); NEXT();
L_ltbr:   t = (INT64)NOS < (INT64)tos; POPT(); POPT(); if (t) ip += 2; else ip += BROFF(ip); NEXT();
L_ultbr:  t = NOS < tos; POPT(); POPT(); if (t) ip += 2; else ip += BROFF(ip); NEXT();
L_eqibr:  t = tos == (UNS64)(INT64)(int8_t)BYTE(ip); ip += 1; POPT();
          if (t) ip += 2; else ip += BROFF(ip); NEXT();
/*  Iteration 946: > and = as the comparisons above; DUP as `DUP IF`, the
 *  top kept; (LOOP) and LOOP's branch back in a byte; and six plain pairs.
 *  Chosen over Forth programs, the Forth system, rill3 and the shell, each
 *  family weighed alike (tools/pair-corpus.py).  */
L_gtbr:   t = (INT64)NOS > (INT64)tos; POPT(); POPT(); if (t) ip += 2; else ip += BROFF(ip); NEXT();
L_eqbr:   t = NOS == tos; POPT(); POPT(); if (t) ip += 2; else ip += BROFF(ip); NEXT();
L_dupbr:  if (tos) ip += 2; else ip += BROFF(ip); NEXT();
L_loopb8: {   /* (LOOP) BRANCH8: at the limit both dropped and the offset stepped over */
    UNS64 c = CELL(rp) + 1;
    if (c == CELL(rp + CELL_BYTES)) { rp += 2 * CELL_BYTES; ip += 1; }
    else { CELL(rp) = c; ip += (int8_t)BYTE(ip); }
    NEXT();
}
L_cellsplus:  tos = NOS + (tos << CELL_SHIFT); dsp += CELL_BYTES; NEXT();   /* CELLS + */
L_cellpfetch: tos = CELL(tos + CELL_BYTES); NEXT();                         /* CELL+ @ */
L_dupcfetch:  PUSHT(BYTE(tos)); NEXT();                                     /* DUP C@  */
L_dup1m:      PUSHT(tos - 1); NEXT();                                       /* DUP 1-  */
L_overplus:   tos += NOS; NEXT();                                           /* OVER +  */
L_duptor:     RPUSH(tos); NEXT();                                           /* DUP >R  */
L_lit64: SPILL();   /* lit64: a full cell, little-endian. CELL_BYTES bytes.      */
    { UNS64 v = 0; int i_;
      for (i_ = CELL_BYTES - 1; i_ >= 0; i_--) v = (v << 8) | BYTE(ip + i_);
      PUSH(v); ip += CELL_BYTES; } FILLNEXT();
L_esc:     /*  The escaped band: one more byte selects an OS/libc
            *  primitive. Half the primitive band was these, for 3.2% of
            *  static sites and 0.006% of dispatches; behind an escape
            *  they cost a byte each and free 32 opcodes. The memory
            *  primitives joined them later and are the hot ones: on the
            *  shell's workloads the band is 0.78% of dispatches, and
            *  CSTRLEN, COMPARE, SCAN and MOVE nearly all of it
            *  (tools/opcode-mix.py, Iteration 501).  */
    t = BYTE(ip); ip += 1; PROF(t); goto *esc_tab[t];
L_badesc:
    /*  With a trap word, as in the shell, a THROW (Iteration 601): at run
     *  time an opcode no table names is a jump into what is not code - a
     *  return stack misused, `: W R> R> R> R> DROP DROP DROP DROP ; W`,
     *  ended the shell with 2 - and that is a trap's kind of error (A26).
     *  -256, the first code Forth 2012 leaves to the system.  */
    if (g_trap_xt) trap_restart(-256);
    write_str(2, "relf: image uses an escaped primitive this engine does not have\n");
    exit(2);
L_badop:   /* an opcode no table names: until 528 it did nothing */
    if (g_trap_xt) trap_restart(-256);            /* a THROW, as above (601) */
    write_str(2, "relf: image uses an opcode this engine does not have\n");
    exit(2);
L_loop: {   /* (LOOP), since 530: counter at rp[0], limit at rp[1]; at the
             * limit both are dropped and the branch back stepped over */
    UNS64 c = CELL(rp) + 1;
    if (c == CELL(rp + CELL_BYTES)) {
        rp += 2 * CELL_BYTES;
        ip += BYTE(ip) == OPC_BRANCH8 ? 2 : 3;
    } else {
        CELL(rp) = c;
    }
    NEXT();
}
L_qdo: {   /* (?DO) ( limit start --- ), since 530 */
    UNS64 start = tos, limit = CELL(dsp);
    tos = CELL(dsp + CELL_BYTES);
    dsp += 2 * CELL_BYTES;
    if (start != limit) {
        RPUSH(limit);
        RPUSH(start);
        ip += BYTE(ip) == OPC_BRANCH8 ? 2 : 3;
    }
    NEXT();
}
L_trapxt:   /* TRAP-XT! ( xt --- ): the word a trap runs, on fresh stacks with
               the code on top (556, Q21) */
    g_trap_xt = tos;
    tos = CELL(dsp);
    dsp += CELL_BYTES;
    NEXT();
L_dictlimit:   /* DICT-LIMIT ( --- a-addr ): where the dictionary must end - the
                  data stack's floor, the same address in both engines (545) */
    PUSHT(cbase + MEMSIZE - RSTACK_BYTES - DSTACK_BYTES);
    NEXT();
L_atxt:   /* @XT ( a-addr --- xt ): the offset there, plus the image base (531) */
    tos = CELL(tos) + cbase;
    NEXT();
L_execute: {   /* EXECUTE ( xt --- ): a call to xt, since 531 */
    UNS64 x = tos;
    tos = CELL(dsp);
    dsp += CELL_BYTES;
    RPUSH(ip);
    ip = x;
    NEXT();
}
L_i:   /* I ( --- n ): the loop counter, top of the return stack (530) */
    PUSHT(CELL(rp));
    NEXT();
L_qdup:   /* ?DUP ( n --- 0 | n n ): an opcode since 529 */
    if (tos) PUSHT(tos);
    NEXT();
L_plusstore:   /* +! ( w a-addr --- ): an opcode since 528 */
    CELL(tos) += CELL(dsp);
    tos = CELL(dsp + CELL_BYTES);
    dsp += 2 * CELL_BYTES;
    NEXT();
L_dovar: PUSHT((ip + 3 + CELL_BYTES - 1) & ~(UNS64)(CELL_BYTES - 1)); ip = RS; rp += CELL_BYTES; NEXT();
L_dodoes:  /* [DODOES][tail][pad][PFA] -> the tail's R> finds the PFA */
    if (BYTE(ip) & 0x40) {
        t = ((BYTE(ip) & 0x3F) << 16) | ((UNS64)BYTE(ip + 1) << 8) | BYTE(ip + 2);
        RPUSH((ip + 3 + CELL_BYTES - 1) & ~(UNS64)(CELL_BYTES - 1));
    } else {
        t = ((BYTE(ip) & 0x3F) << 8) | BYTE(ip + 1);
        RPUSH((ip + 2 + CELL_BYTES - 1) & ~(UNS64)(CELL_BYTES - 1));
    }
    ip = cbase + (t << SCALE); NEXT();
L_branch:  /* branch  */ ip += (int16_t)LD16(ip); NEXT();
/*  BRANCH8 and ?BRANCH8: the same, with a one-byte signed offset, also
 *  from the operand. The compiler uses them for backward branches, whose
 *  distance it knows - nine in ten fit (Iteration 258).  */
L_branch8:  ip += (int8_t)BYTE(ip); NEXT();
L_0branch8: t = tos; POPT(); if (t) ip += 1; else ip += (int8_t)BYTE(ip); NEXT();
L_0branch: t = tos; POPT(); if (t) ip += 2; else ip += BROFF(ip); NEXT();
L_drop: POPT(); NEXT();
L_dup: PUSHT(tos); NEXT();
L_swap: t = NOS; NOS = tos; tos = t; NEXT();
L_rot: t = CELL(dsp + CELL_BYTES); CELL(dsp + CELL_BYTES) = NOS; NOS = tos; tos = t; NEXT();
L_over: t = NOS; PUSHT(t); NEXT();
L_cfetch: tos = BYTE(tos); NEXT();
L_fetch: tos = CELL(tos); NEXT();
L_cstore: BYTE(tos) = (UNS8)NOS; tos = CELL(dsp + CELL_BYTES); dsp += 2 * CELL_BYTES; NEXT();
L_store: CELL(tos) = NOS; tos = CELL(dsp + CELL_BYTES); dsp += 2 * CELL_BYTES; NEXT();
L_and: tos &= NOS; dsp += CELL_BYTES; NEXT();
L_or: tos |= NOS; dsp += CELL_BYTES; NEXT();
L_xor: tos ^= NOS; dsp += CELL_BYTES; NEXT();
L_fromr: PUSHT(RS); rp += CELL_BYTES; NEXT();
L_tor: RPUSH(tos); POPT(); NEXT();
L_rfetch: PUSHT(RS); NEXT();
L_eq: tos = -(UNS64)(NOS == tos); dsp += CELL_BYTES; NEXT();
/*  L_ult and L_lt are U< and <: they were named ugt and gt, after an
 *  older operand order, until Iteration 491.  */
L_ult: tos = -(UNS64)(NOS < tos); dsp += CELL_BYTES; NEXT();
L_lt: tos = -(UNS64)((INT64)NOS < (INT64)tos); dsp += CELL_BYTES; NEXT();
L_plus: tos += NOS; dsp += CELL_BYTES; NEXT();
L_negate: tos = -tos; NEXT();
/*  A count past a cell's bits is taken modulo them, as x86's, AArch64's and
    RISC-V's own shifts take it, at no cost there: C leaves it undefined, and
    32-bit ARM gave 0 where the others did not (Iteration 1012).  */
L_lshift: tos = NOS << (tos & (8 * CELL_BYTES - 1)); dsp += CELL_BYTES; NEXT();
L_rshift: tos = NOS >> (tos & (8 * CELL_BYTES - 1)); dsp += CELL_BYTES; NEXT();
L_ummult: SPILL();  /* um*     */ umul(&DS0, &DS1); FILLNEXT();
L_umdiv: SPILL();   /* um/mod  */ udiv(&DS0, &DS1, &DS2); dsp += CELL_BYTES; FILLNEXT();
L_dplus: SPILL();   /* d+      */
    DS3 += DS1; DS2 += DS0; DS2 += (DS3 < DS1);
    dsp += 2 * CELL_BYTES;
    FILLNEXT();

L_type: SPILL(); { /* type    */ /* c-addr u --- */
    /* TYPE is the terminal output primitive and EMIT is built on it
     * in kernel.4: a primitive that moves a WHOLE STRING costs one
     * dispatch where a per-character EMIT costs one per byte. Its
     * output is buffered here (t_obuf) and flushed by every primitive
     * that reads, writes, forks, execs or exits. Input has no such
     * buffer: see KEY. */
    const UNS8 *p = (const UNS8 *)(uintptr_t)DS1;
    UNS64 u = DS0;
    for (UNS64 i = 0; i < u; i++) t_put(p[i]);
    dsp += 2 * CELL_BYTES;
    FILLNEXT();
    }
L_bye: SPILL();     /* bye     */ t_flush(); term_restore(); PROFDUMP; exit(0);
L_spfetch: SPILL(); /* sp@     */ PUSH(dsp + CELL_BYTES); FILLNEXT();
L_spstore: SPILL(); /* sp!     */ dsp = DS0; FILLNEXT();
L_rpfetch: SPILL(); /* rp@     */ PUSH(rp); FILLNEXT();
L_rpstore: SPILL(); /* rp!     */ rp = DS0; dsp += CELL_BYTES; FILLNEXT();

L_openfile: SPILL(); { /* c-addr u fam --- fid ior */
    int fd;
    t = BYTE(DS2 + DS1);
    BYTE(DS2 + DS1) = 0;
    fd = DS0 < NOPENMODES
        ? open((char *)(uintptr_t)DS2, open_flags[DS0], 0644) : -1;
    BYTE(DS2 + DS1) = t;
    DS2 = (UNS64)fd;
    DS1 = (fd >= 0) ? 0 : 200;
    dsp += CELL_BYTES;
    FILLNEXT();
}
L_closefile: SPILL(); {/* fid --- ior */
    DS0 = (UNS64)close((int)DS0);
    FILLNEXT();
    }
L_system: SPILL(); { t_flush(); /* c-addr u --- ior */
    UNS64 addr = DS1, len = DS0;
    UNS8 saved;
    pid_t pid;
    long ior;
    int status = 0;
    char *argv[4];

    saved = BYTE(addr + len);
    BYTE(addr + len) = 0;
    argv[0] = "/bin/sh";
    argv[1] = "-c";
    argv[2] = (char*)(uintptr_t)addr;
    argv[3] = 0;
    pid = fork();
    if (pid == 0) {
        execve("/bin/sh", argv, environ);
        _exit(127);
    }
    if (pid > 0) {
        waitpid(pid, &status, 0);
        ior = (status >> 8) & 0xff;
    } else {
        ior = 200;
    }
    BYTE(addr + len) = saved;
    DS1 = (UNS64)ior;
    dsp += CELL_BYTES;
    FILLNEXT();
}
L_reposfile: SPILL(); { /* ud fid --- ior */
    /*  ANS: ( ud fileid -- ior ) - the offset is a DOUBLE, low cell
     *  under high cell. See L_filepos. */
    int fd = (int)DS0;
    unsigned long long off = (CELL_BYTES == 8)
        ? (unsigned long long)DS2
        : ((unsigned long long)DS2 | ((unsigned long long)DS1 << 32));
    off_t r = lseek(fd, (off_t)off, SEEK_SET);
    dsp += 2 * CELL_BYTES;
    DS0 = (r < 0) ? 200 : 0;
    FILLNEXT();
    }
L_filepos: SPILL(); { /* fid --- ud ior */
    /*  ANS: ( fileid -- ud ior ) - the position is a DOUBLE, low cell
     *  then high cell. This returned a single cell until the Forth
     *  Standard file tests were adopted and said so; nothing in Forth
     *  called it, which is why it went unnoticed. */
    off_t p = lseek((int)DS0, 0, SEEK_CUR);
    dsp -= 2 * CELL_BYTES;
    if (p < 0) { DS2 = 0; DS1 = 0; DS0 = 200; }
    else {
        unsigned long long q = (unsigned long long)p;
        DS2 = (UNS64)q;
        DS1 = (UNS64)(CELL_BYTES == 8 ? 0ULL : (q >> 32));
        DS0 = 0;
    }
    FILLNEXT();
    }
L_delfile: SPILL(); { /* c-addr u --- ior */
    /*  The byte past the name is borrowed for a NUL and put back. It
     *  was put back AFTER DS1 had been overwritten with unlink()'s
     *  result, so the write went to address 0 + u and DELETE-FILE
     *  segfaulted on success (found in Iteration 245).  */
    long r;
    t = BYTE(DS1 + DS0);
    BYTE(DS1 + DS0) = 0;
    r = unlink((char*)(uintptr_t)DS1);
    BYTE(DS1 + DS0) = t;
    DS1 = (UNS64)(INT64)r;
    dsp += CELL_BYTES;
    FILLNEXT();
}
L_chmod: SPILL(); { /* c-addr u mode --- ior: chmod(2), since 546 - so that
                     relf can make the engine it writes executable */
    long r;
    t = BYTE(DS2 + DS1);             /* the byte past the name, borrowed for */
    BYTE(DS2 + DS1) = 0;             /* a NUL - as L_delfile does */
    r = chmod((char*)(uintptr_t)DS2, (mode_t)DS0);
    BYTE(DS2 + DS1) = t;
    DS2 = (UNS64)(INT64)r;
    dsp += 2 * CELL_BYTES;
    FILLNEXT();
}
L_filesize: SPILL(); { /* fid --- ud ior */
    /*  ANS: ( fileid -- ud ior ), a DOUBLE - see L_filepos. */
    int fd = (int)DS0;
    off_t cur = lseek(fd, 0, SEEK_CUR), end = -1;
    if (cur >= 0) { end = lseek(fd, 0, SEEK_END); lseek(fd, cur, SEEK_SET); }
    dsp -= 2 * CELL_BYTES;
    if (end < 0) { DS2 = 0; DS1 = 0; DS0 = 200; }
    else {
        unsigned long long q = (unsigned long long)end;
        DS2 = (UNS64)q;
        DS1 = (UNS64)(CELL_BYTES == 8 ? 0ULL : (q >> 32));
        DS0 = 0;
    }
    FILLNEXT();
    }
/*  READ and WRITE: read(2) and write(2), once each. Everything that
 *  reads or writes a descriptor is Forth on top of these - buffering,
 *  line splitting, retrying a signal, looping over short counts - so
 *  that policy is in kernel.4 where it can be read (Iteration 245).
 *  Both flush the terminal output buffer first: a prompt must appear
 *  before the read that waits for its answer, and TYPE's bytes must
 *  keep their place among everything else written.  */
L_read: SPILL(); { /* c-addr u fd --- n : n < 0 is -errno */
    t_flush();
    DS2 = (UNS64)(INT64)t_read((int)DS0, DS2, DS1);
    dsp += 2 * CELL_BYTES;
    FILLNEXT();
}
/*  POLL: poll(2), once. With it, Forth can wait for a descriptor
 *  without changing anything shared - KEY waits on a non-blocking
 *  stdin, KEY? asks without taking a byte, and MS is a poll on no
 *  descriptors (Iteration 246). Flushes first, as READ does: this is a
 *  wait.  */
L_poll: SPILL(); { /* a-addr n ms --- n' : n' < 0 is -errno */
    t_flush();
    DS2 = (UNS64)(INT64)t_poll(DS2, DS1, DS0);
    dsp += 2 * CELL_BYTES;
    FILLNEXT();
}
/*  RAW-MODE: the terminal on fd a byte at a time without echo (flag
 *  true), or back as it was (flag false). ior is 0 or -errno - -ENOTTY
 *  for a descriptor that is not a terminal.  */
L_rawmode: SPILL(); { /* fd flag --- ior */
    t_flush();
    DS1 = (UNS64)(INT64)t_rawmode((int)DS1, DS0 != 0);
    dsp += CELL_BYTES;
    FILLNEXT();
}
/*  Memory and strings, from libc (Iteration 260). The kernel had them
 *  as byte-at-a-time threaded loops, and after one fix to 2SWAP the
 *  shell's two hottest words by dispatch count were string loops.  */
L_move: SPILL(); { /* c-addr1 c-addr2 u --- */
    if (DS0) memmove((void *)(uintptr_t)DS1, (void *)(uintptr_t)DS2, (size_t)DS0);
    dsp += 3 * CELL_BYTES;
    FILLNEXT();
}
L_fill: SPILL(); { /* c-addr u c --- */
    if (DS1) memset((void *)(uintptr_t)DS2, (int)(DS0 & 255), (size_t)DS1);
    dsp += 3 * CELL_BYTES;
    FILLNEXT();
}
L_compare: SPILL(); { /* c-addr1 u1 c-addr2 u2 --- n : -1, 0 or 1 */
    size_t u1 = (size_t)DS2, u2 = (size_t)DS0;
    int r = memcmp((void *)(uintptr_t)DS3, (void *)(uintptr_t)DS1, u1 < u2 ? u1 : u2);
    DS3 = (UNS64)(INT64)(r < 0 ? -1 : r > 0 ? 1 : u1 < u2 ? -1 : u1 > u2 ? 1 : 0);
    dsp += 3 * CELL_BYTES;
    FILLNEXT();
}
L_scan: SPILL(); { /* c-addr1 u1 c --- c-addr2 u2 : from the first c, or the end and 0 */
    UNS64 a = DS2, u = DS1;
    const char *p = u ? memchr((void *)(uintptr_t)a, (int)(DS0 & 255), (size_t)u) : 0;
    if (p) { DS1 = a + u - (UNS64)(uintptr_t)p; DS2 = (UNS64)(uintptr_t)p; }
    else   { DS1 = 0; DS2 = a + u; }
    dsp += CELL_BYTES;
    FILLNEXT();
}
L_cstrlen: SPILL(); /* c-addr --- u : a NUL-terminated string's length */
    DS0 = (UNS64)strlen((const char *)(uintptr_t)DS0);
    FILLNEXT();
L_xploop: { /* (+LOOP) ( n --- ), since 934 - a colon word of 29 before (forth-vm-
             * evolution: an instruction in 9 of its 10 designs). Counter at rp[0],
             * limit at rp[1]; x the counter less the limit: the loop is done when x
             * and x + n differ in sign and x and n do - kernel.4's test since 243 -
             * and then both are dropped and the branch back stepped over */
    UNS64 n = tos, x = CELL(rp) - CELL(rp + CELL_BYTES);
    POPT();
    if ((INT64)((x ^ (x + n)) & (x ^ n)) < 0) {
        rp += 2 * CELL_BYTES;
        ip += BYTE(ip) == OPC_BRANCH8 ? 2 : 3;
    } else {
        CELL(rp) += n;
    }
    NEXT();
}
L_pick: tos = CELL(dsp + (tos << CELL_SHIFT)); NEXT();   /* PICK ( xu .. x0 u --- xu .. x0 xu ), since 936: a colon word of 6 */
L_ctablefind: SPILL(); { /* c-addr table count width --- i | -1 (Iteration 676): the first */
    /* of count NUL-terminated names, width bytes apart, that is c-addr's */
    /* not t: NEXT's own opcode variable is t */
    const char *name = (const char *)(uintptr_t)DS3, *e = (const char *)(uintptr_t)DS2;
    INT64 n = (INT64)DS1, w = (INT64)DS0, i, r = -1;
    for (i = 0; i < n; i++, e += w)
        if (e[0] == name[0] && strcmp(e, name) == 0) { r = i; break; }
    DS3 = (UNS64)r;
    dsp += 3 * CELL_BYTES;
    FILLNEXT();
}
/*  Directories, for pathname expansion (Iteration 267): libc's
 *  opendir/readdir/closedir. READ-DIR's name is valid until the next
 *  READ-DIR on that directory.  */
L_opendir: SPILL(); /* c-addr --- dirp | 0 : a NUL-terminated path */
    DS0 = (UNS64)(uintptr_t)opendir((const char *)(uintptr_t)DS0);
    FILLNEXT();
L_readdir: SPILL(); { /* dirp --- c-addr | 0 */
    struct dirent *e = readdir((DIR *)(uintptr_t)DS0);
    DS0 = e ? (UNS64)(uintptr_t)e->d_name : 0;
    FILLNEXT();
}
L_closedir: SPILL(); /* dirp --- */
    closedir((DIR *)(uintptr_t)DS0);
    dsp += CELL_BYTES;
    FILLNEXT();
/*  Signals, kill, umask, times (Iteration 271: the shell's trap, kill,
 *  umask and times). A caught signal only raises a flag; the shell
 *  looks at the flags between commands, which is when POSIX runs a
 *  trap's action. SIGSEGV and SIGBUS stay with the stack guard.  */
L_kill: SPILL(); /* pid sig --- ior */
    DS1 = kill((pid_t)(INT64)DS1, (int)DS0) ? (UNS64)(INT64)-errno : 0;
    dsp += CELL_BYTES;
    FILLNEXT();
L_umask: SPILL(); /* mask --- old */
    DS0 = (UNS64)umask((mode_t)DS0);
    FILLNEXT();
L_cputimes: SPILL(); { /* --- user sys child-user child-sys : milliseconds */
    struct rusage s, c;
    getrusage(RUSAGE_SELF, &s);
    getrusage(RUSAGE_CHILDREN, &c);
    PUSH((UNS64)(s.ru_utime.tv_sec * 1000 + s.ru_utime.tv_usec / 1000));
    PUSH((UNS64)(s.ru_stime.tv_sec * 1000 + s.ru_stime.tv_usec / 1000));
    PUSH((UNS64)(c.ru_utime.tv_sec * 1000 + c.ru_utime.tv_usec / 1000));
    PUSH((UNS64)(c.ru_stime.tv_sec * 1000 + c.ru_stime.tv_usec / 1000));
    FILLNEXT();
}
L_sigaction: SPILL(); { /* signo action --- ior : 0 default, 1 ignore,
                          2 catch, 4 catch and THROW -28 (571),
                          3 catch WITHOUT SA_RESTART, so a read
                          in progress fails with EINTR instead of being
                          resumed - what an interactive shell needs to
                          notice ^C at its prompt (Iteration 302) */
    int sig = (int)DS1, act = (int)DS0;
    if (sig <= 0 || sig >= NSIG_FLAGS || sig == SIGSEGV || sig == SIGBUS
        || sig == SIGFPE || sig == SIGKILL || sig == SIGSTOP) {
        DS1 = (UNS64)(INT64)-EINVAL;
    } else {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = (act == 3 || act == 4) ? 0 : SA_RESTART;
        sa.sa_handler = act == 1 ? SIG_IGN
                      : (act == 2 || act == 3) ? sig_catch
                      : act == 4 ? sig_int_throw : SIG_DFL;   /* 571 */
        /*  A caught signal not yet taken is kept when the signal stays
         *  caught (Iteration 606): the forth builtin's switch to the
         *  throw route erased a ^C that came just before it, and an
         *  endless Forth loop then ran on (tools/intrfuzz.py). To default
         *  or ignore, it means nothing any more.  */
        if (act < 2) sig_flag[sig] = 0;
        DS1 = sigaction(sig, &sa, (struct sigaction *)0) ? (UNS64)(INT64)-errno : 0;
    }
    dsp += CELL_BYTES;
    FILLNEXT();
}
L_sigpending: SPILL(); { /* --- signo | 0 : the lowest caught signal, now cleared */
    int i;
    UNS64 r = 0;
    if (sig_flag[0]) {
        sig_flag[0] = 0;   /* before the look: one that comes meanwhile puts it up again */
        for (i = 1; i < NSIG_FLAGS; i++)
            if (sig_flag[i]) { sig_flag[i] = 0; r = (UNS64)i; sig_flag[0] = 1; break; }   /* there may be more */
    }
    PUSH(r);
    FILLNEXT();
}
L_access: SPILL(); /* c-addr mode --- ior : access(2); 0 or -errno (Iteration 269) */
    DS1 = access((const char *)(uintptr_t)DS1, (int)DS0) ? (UNS64)(INT64)-errno : 0;
    dsp += CELL_BYTES;
    FILLNEXT();
L_isatty: SPILL(); /* fd --- flag (Iteration 264: is the shell interactive?) */
    DS0 = isatty((int)DS0) ? ~(UNS64)0 : 0;
    FILLNEXT();
L_setpgid: SPILL(); { /* pid pgid --- ior : job control (Iteration 320) */
    DS1 = setpgid((pid_t)DS1, (pid_t)DS0) ? (UNS64)(INT64)-errno : 0;
    dsp += CELL_BYTES;
    FILLNEXT();
}
L_tcsetpgrp: SPILL(); { /* fd pgid --- ior : hand the terminal over */
    sigset_t block, old;
    int r;
    /*  A shell that is not the foreground group is stopped by SIGTTOU
     *  when it calls this, which is exactly what it is trying to
     *  prevent, so the signal is blocked across the call.  */
    sigemptyset(&block);
    sigaddset(&block, SIGTTOU);
    sigprocmask(SIG_BLOCK, &block, &old);
    r = tcsetpgrp((int)DS1, (pid_t)DS0);
    sigprocmask(SIG_SETMASK, &old, (sigset_t *)0);
    DS1 = r ? (UNS64)(INT64)-errno : 0;
    dsp += CELL_BYTES;
    FILLNEXT();
}
L_tcgetpgrp: SPILL(); /* fd --- pgid | -1 */
    DS0 = (UNS64)(INT64)tcgetpgrp((int)DS0);
    FILLNEXT();
L_waitjob: SPILL(); { /* pid --- status raw : waits, reporting a stop too */
    int status = 0;
    pid_t pid = waitpid((pid_t)DS0, &status, WUNTRACED);
    DS0 = (pid > 0) ? (UNS64)(INT64)pid : (UNS64)(INT64)-1;
    PUSH((UNS64)status);
    FILLNEXT();
}
L_getppid: SPILL(); /* --- pid : for $PPID (Iteration 318) */
    PUSH((UNS64)(INT64)getppid());
    FILLNEXT();
L_envat: SPILL(); { /* i --- c-addr | 0 : environ[i], for `export -p` */
    UNS64 i = DS0, n = 0;
    char **e = environ;
    while (e[n] && n < i) n++;
    DS0 = (e[n] && n == i) ? (UNS64)(uintptr_t)e[n] : 0;
    FILLNEXT();
}
L_getrlimit: SPILL(); { /* resource --- soft hard ior : RLIM_INFINITY
                         comes back as -1 (Iteration 308, for ulimit) */
    struct rlimit rl;
    int r = (int)DS0;
    if (getrlimit(r, &rl)) {
        DS0 = 0; PUSH(0); PUSH((UNS64)(INT64)-errno);
    } else {
        DS0 = (rl.rlim_cur == RLIM_INFINITY) ? (UNS64)(INT64)-1 : (UNS64)rl.rlim_cur;
        PUSH((rl.rlim_max == RLIM_INFINITY) ? (UNS64)(INT64)-1 : (UNS64)rl.rlim_max);
        PUSH(0);
    }
    FILLNEXT();
}
L_setrlimit: SPILL(); { /* soft hard resource --- ior : -1 means infinity */
    struct rlimit rl;
    int r = (int)DS0;
    rl.rlim_cur = ((INT64)DS2 == -1) ? RLIM_INFINITY : (rlim_t)DS2;
    rl.rlim_max = ((INT64)DS1 == -1) ? RLIM_INFINITY : (rlim_t)DS1;
    DS2 = setrlimit(r, &rl) ? (UNS64)(INT64)-errno : 0;
    dsp += 2 * CELL_BYTES;
    FILLNEXT();
}
L_waitnohang: SPILL(); { /* --- pid status : 0 0 when nothing has finished
                          (Iteration 308, for the job notices) */
    int status = 0;
    pid_t pid = waitpid(-1, &status, WNOHANG);
    PUSH((pid > 0) ? (UNS64)(INT64)pid : 0);
    PUSH((pid > 0) ? (UNS64)status : 0);
    FILLNEXT();
}
L_filekind: SPILL(); { /* c-addr --- kind : 0 none, 1 regular, 2 directory,
                        3 anything else. `set -C` has to tell a regular
                        file from a device: O_EXCL alone would refuse
                        `> /dev/null`, which no reference shell does
                        (Iteration 307). */
    struct stat st;
    const char *path = (const char *)(uintptr_t)DS0;
    if (stat(path, &st)) DS0 = 0;
    else if (S_ISREG(st.st_mode)) DS0 = 1;
    else if (S_ISDIR(st.st_mode)) DS0 = 2;
    else DS0 = 3;
    FILLNEXT();
}
L_filemode: SPILL(); { /* c-addr follow? --- mode : the file's st_mode, or
                          (follow? 1, 2) its inode or device (573), or
                          0 if it cannot be read. follow? false uses
                          lstat, so `test -h` can see a symbolic link.
                          The shell decodes the bits, which is why this
                          returns the mode rather than a kind
                          (Iteration 378). */
    struct stat st;
    const char *path = (const char *)(uintptr_t)DS1;
    int r = DS0 ? stat(path, &st) : lstat(path, &st);
    /* follow? 1 and 2 (Iteration 573): the inode and the device, for
     * "the same file" - PWD at startup names the current directory */
    /* follow? 3 and 4 (Iteration 958): the owner and the group, for
     * test -O and -G - read only once the file is known to exist, since
     * 0, the failure, is root's too */
    /* follow? 5 and 6 (Iteration 1008): when it was last written, seconds
     * and nanoseconds, for test -nt and -ot; 7: whether it holds anything,
     * for test -s, which had opened it and so failed where it may not */
    {   UNS64 v[8];
        v[0] = (UNS64)st.st_mode;  v[1] = (UNS64)st.st_ino;  v[2] = (UNS64)st.st_dev;
        v[3] = (UNS64)st.st_uid;   v[4] = (UNS64)st.st_gid;
        v[5] = (UNS64)st.st_mtim.tv_sec;  v[6] = (UNS64)st.st_mtim.tv_nsec;
        v[7] = st.st_size > 0;
        DS1 = r ? 0 : v[DS0 < 8 ? DS0 : 0];   /* lstat's 0 and stat's -1: the mode */
    }
    dsp += CELL_BYTES;
    FILLNEXT();
}
L_localtime: SPILL(); { /* --- sec min hour mday mon year wday : the local
                          time, broken down as C has it - mon 0..11, year
                          less 1900, wday 0 for Sunday. The engine had no
                          wall clock at all; the prompt's time and date
                          escapes, \\t \\T \\@ \\A \\d, are what asked for
                          one (Iteration 417). */
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);    /* UTC, as the assembly engine: time zones are the
                             * platform's business, and not every platform
                             * has one to read (QUESTIONS.md A16, 544) */
    PUSH((UNS64)tm.tm_sec);
    PUSH((UNS64)tm.tm_min);
    PUSH((UNS64)tm.tm_hour);
    PUSH((UNS64)tm.tm_mday);
    PUSH((UNS64)tm.tm_mon);
    PUSH((UNS64)tm.tm_year);
    PUSH((UNS64)tm.tm_wday);
    FILLNEXT();
}
L_termraw: SPILL(); { /* fd --- ior : character-at-a-time input for the
                        line editor (Iteration 303). ICANON and ECHO go;
                        ISIG stays, so ^C still raises SIGINT, and OPOST
                        stays, so a newline still writes CR LF. */
    int fd = (int)DS0;
    struct termios tio;          /* not `t`: the dispatch loop owns that */
    if (tcgetattr(fd, &tio)) { DS0 = (UNS64)(INT64)-errno; FILLNEXT(); }
    if (!term_saved) { term_save = tio; term_saved = 1; }
    tio.c_lflag &= ~(ICANON | ECHO | IEXTEN);
    tio.c_iflag &= ~(ICRNL | INLCR);
    tio.c_cc[VMIN] = 1;
    tio.c_cc[VTIME] = 0;
    DS0 = tcsetattr(fd, TCSADRAIN, &tio) ? (UNS64)(INT64)-errno : 0;
    FILLNEXT();
}
L_termrestore: SPILL(); { /* fd --- ior : back to the settings TERM-RAW saw */
    int fd = (int)DS0;
    DS0 = term_saved && tcsetattr(fd, TCSADRAIN, &term_save)
          ? (UNS64)(INT64)-errno : 0;
    FILLNEXT();
}
L_write: SPILL(); { /* c-addr u fd --- n : n < 0 is -errno */
    t_flush();
    if (DS1) DS2 = (UNS64)(INT64)t_write((int)DS0, DS2, DS1);
    else { DS2 = (UNS64)(INT64)-t_oerr; t_oerr = 0; }        /* no bytes: no call, but how TYPE's went */
    dsp += 2 * CELL_BYTES;
    FILLNEXT();
}
/*
 *  Process-control primitives (shell support). Callers are responsible
 *  for NUL-terminating any string these pass to libc (matching the
 *  existing OPEN-FILE/DELETE-FILE/SYSTEM convention above - none of
 *  these do their own save/restore-a-byte trick, since the strings
 *  they're given - paths, argv entries, env names/values - are usually
 *  already being built fresh in a scratch buffer, not sliced out of
 *  live source text the way OPEN-FILE's c-addr/u pair typically is).
 */
L_fork: SPILL(); /* --- pid */
     t_flush();PUSH((UNS64)(INT64)fork());
    FILLNEXT();
L_execve: SPILL(); { t_flush(); /* argv-addr path-addr --- ior */
    char *path = (char*)(uintptr_t)DS0;
    char **argv = (char**)(uintptr_t)DS1;
    execve(path, argv, environ);
    /* only reached if execve itself failed: -errno, as READ and WRITE
     * report (Iteration 265; it was a constant 200, so the shell could
     * not tell "not found" from "found but cannot run").  */
    DS1 = (UNS64)(INT64)-errno;
    dsp += CELL_BYTES;
    FILLNEXT();
}
L_waitpid: SPILL(); { /* pid --- status ior */
    int status = 0;
    pid_t r = waitpid((pid_t)(INT64)DS0, &status, 0);
    if (r < 0) {
        DS0 = (UNS64)(INT64)-1;
        PUSH(200);
    } else {
        DS0 = (UNS64)(INT64)status;
        PUSH(0);
    }
    FILLNEXT();
}
L_pipe: SPILL(); { /* --- fd-read fd-write ior */
    int fds[2];
    if (pipe(fds) < 0) {
        PUSH(0); PUSH(0); PUSH(200);
    } else {
        PUSH((UNS64)fds[0]); PUSH((UNS64)fds[1]); PUSH(0);
    }
    FILLNEXT();
}
L_dup2: SPILL(); /* oldfd newfd --- ior */
    DS1 = (UNS64)((dup2((int)DS1, (int)DS0) < 0) ? 200 : 0);
    dsp += CELL_BYTES;
    FILLNEXT();
L_dupfrom: SPILL(); { /* fd floor --- fd' | -1 : the lowest FREE descriptor
                         at or above floor, a copy of fd, closed on exec.
                         The shell saved a redirected descriptor by dup2 onto
                         a fixed slot, 64 + i, which overwrote a script's own
                         descriptor there; dash asks for a free one, and so
                         does the shell now (Iteration 486). */
    int fd = (int)DS1, floor = (int)DS0, r;
#ifdef F_DUPFD_CLOEXEC
    r = fcntl(fd, F_DUPFD_CLOEXEC, floor);
#else
    r = fcntl(fd, F_DUPFD, floor);
    if (r >= 0) fcntl(r, F_SETFD, FD_CLOEXEC);
#endif
    DS1 = (UNS64)(INT64)r;
    dsp += CELL_BYTES;
    FILLNEXT();
}
L_tcplisten: SPILL(); { /* port loopback? --- fd ior : a listening TCP
                           socket, on 127.0.0.1 or on every address. The
                           three TCP primitives are for the forth builtin's
                           examples (Iteration 505); reads and writes are
                           READ and WRITE, and CLOSE-FILE closes. */
    int port = (int)DS1, lo = (int)DS0, one = 1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(lo ? INADDR_LOOPBACK : INADDR_ANY);
    if (fd >= 0 && (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) < 0
                    || bind(fd, (struct sockaddr *)&a, sizeof a) < 0
                    || listen(fd, 16) < 0)) {
        close(fd); fd = -1;
    }
    DS1 = (UNS64)(INT64)fd;
    DS0 = fd < 0 ? 200 : 0;
    FILLNEXT();
}
L_tcpaccept: SPILL(); { /* fd --- fd' ior : the next connection */
    int s = accept((int)DS0, 0, 0);
    DS0 = (UNS64)(INT64)s;
    PUSH(s < 0 ? 200 : 0);
    FILLNEXT();
}
L_tcpconnect: SPILL(); { /* c-addr port --- fd ior : c-addr a dotted IPv4
                            address, NUL-terminated - no name lookup */
    struct sockaddr_in a;
    int fd = -1;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)DS0);
    if (inet_pton(AF_INET, (char*)(uintptr_t)DS1, &a.sin_addr) == 1) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd >= 0 && connect(fd, (struct sockaddr *)&a, sizeof a) < 0) { close(fd); fd = -1; }
    }
    DS1 = (UNS64)(INT64)fd;
    DS0 = fd < 0 ? 200 : 0;
    FILLNEXT();
}
L_getenv: SPILL(); { /* c-addr --- addr */
    char *v = getenv((char*)(uintptr_t)DS0);
    DS0 = (UNS64)(uintptr_t)v;
    FILLNEXT();
}
L_setenv: SPILL(); /* value-addr name-addr --- ior */
    DS1 = (UNS64)((setenv((char*)(uintptr_t)DS0, (char*)(uintptr_t)DS1, 1) < 0) ? 200 : 0);
    dsp += CELL_BYTES;
    FILLNEXT();
L_sysexit: SPILL(); /* n --- */
     t_flush(); term_restore(); PROFDUMP; _exit((int)DS0);
L_chdir: SPILL(); /* c-addr --- ior */
    DS0 = (UNS64)((chdir((char*)(uintptr_t)DS0) < 0) ? 200 : 0);
    FILLNEXT();
L_getcwd: SPILL(); { /* addr max-len --- len ior */
    char *r = getcwd((char*)(uintptr_t)DS1, (size_t)DS0);
    if (r == 0) {
        DS1 = 0;
        DS0 = 200;
    } else {
        DS1 = (UNS64)strlen(r);
        DS0 = 0;
    }
    FILLNEXT();
}
L_sysargc: SPILL(); /* --- n */
    PUSH((UNS64)(g_argc > g_argbase ? g_argc - g_argbase : 0));
    FILLNEXT();
L_sysarg: SPILL(); { /* n --- c-addr */
    long n = (long)(INT64)DS0;
    if (n < 0 || n + g_argbase >= g_argc) {
        DS0 = 0;
    } else {
        DS0 = (UNS64)(uintptr_t)g_argv[n + g_argbase];
    }
    FILLNEXT();
}
L_getpwhome: SPILL(); { /* c-addr --- addr | 0 */
    /* A named user's home directory, via NSS rather than by reading
     * /etc/passwd. That file is one NSS source among several: on a
     * host using LDAP, SSSD, NIS or systemd-homed a real user may not
     * appear in it at all, and "~alice" would quietly stay literal.
     * getpwnam(3) returns whatever the system is actually configured
     * to use. The returned string is in getpwnam's own static
     * storage, valid until the next call - the caller copies it
     * immediately. */
    struct passwd *pw = getpwnam((const char *)(uintptr_t)DS0);
    DS0 = pw ? (UNS64)(uintptr_t)pw->pw_dir : 0;
    FILLNEXT();
}
L_getfsize: SPILL(); { /* --- n */
    /* RLIMIT_FSIZE's soft limit in POSIX's 512-byte blocks, or -1 for
     * unlimited. Blocks rather than bytes deliberately: POSIX specifies
     * ulimit in 512-byte units (which is where bash differs, reporting
     * 1024), and a byte count of a large limit does not fit a 4-byte
     * cell on a 32-bit build. File size is the only resource POSIX's
     * own ulimit covers, so this pair is narrow on purpose - see
     * GOALS.md goal 3. */
    struct rlimit rl;
    if (getrlimit(RLIMIT_FSIZE, &rl) < 0 || rl.rlim_cur == RLIM_INFINITY) {
        PUSH((UNS64)(INT64)-1);
    } else {
        PUSH((UNS64)(rl.rlim_cur / 512));
    }
    FILLNEXT();
}
L_setfsize: SPILL(); { /* n --- ior */
    struct rlimit rl;
    INT64 n = (INT64)DS0;
    if (getrlimit(RLIMIT_FSIZE, &rl) < 0) {
        DS0 = (UNS64)202;
    } else {
        /* POSIX: with neither -H nor -S, ulimit sets the soft *and*
         * hard limit. Setting only rlim_cur left the hard limit
         * untouched, which /proc/self/limits reports in a second
         * column - caught by mrsh's ulimit.sh, whose last assertion
         * greps that line. */
        rl.rlim_cur = (n < 0) ? RLIM_INFINITY : (rlim_t)n * 512;
        rl.rlim_max = rl.rlim_cur;
        DS0 = (UNS64)((setrlimit(RLIMIT_FSIZE, &rl) < 0) ? 202 : 0);
    }
    FILLNEXT();
}
L_getpid: SPILL(); /* --- pid */
    PUSH((UNS64)(INT64)getpid());
    FILLNEXT();
L_unsetenv: SPILL(); /* c-addr --- ior */
    DS0 = (UNS64)((unsetenv((char*)(uintptr_t)DS0) < 0) ? 200 : 0);
    FILLNEXT();

/*
 *  ALLOCATE / FREE / RESIZE - the standard Forth-2012 memory-allocation
 *  wordset, backed by libc. This is memory OUTSIDE the image: it lives
 *  in the C heap, not in the VM's own mem[] region, so it does not
 *  consume dictionary space and is not written out by save-system.4's
 *  SAVE-SYSTEM.
 *
 *  The addresses handed back are absolute and process-local. They are
 *  therefore NOT valid across a save/reload, which is why buffer
 *  pointers are reset before an image is written - see pool.4.
 */
L_allocate: SPILL(); /* u --- a-addr ior */
{
    /* zeroed (Iteration 551), as the assembly engine's: the shell's
     * buffers need not be filled at boot, which made them all resident */
    void *p;
    g_in_alloc = 1;              /* 571: see sig_int_throw */
    p = calloc(1, (size_t)DS0);
    g_in_alloc = 0;
    DS0 = (UNS64)(uintptr_t)p;
    PUSH((UNS64)(p == NULL ? 201 : 0));
    FILLNEXT();
}
L_free: SPILL(); /* a-addr --- ior */
    g_in_alloc = 1;
    free((void*)(uintptr_t)DS0);
    g_in_alloc = 0;
    DS0 = 0;
    FILLNEXT();
L_resize: SPILL(); /* a-addr u --- a-addr' ior */
{
    void *p;
    g_in_alloc = 1;
    p = realloc((void*)(uintptr_t)DS1, (size_t)DS0);
    g_in_alloc = 0;
    if (p == NULL) {
        /*  Forth-2012: on failure a-addr is unchanged and still valid,
         *  so the caller can carry on with the original block.  */
        DS0 = 202;
    } else {
        DS1 = (UNS64)(uintptr_t)p;
        DS0 = 0;
    }
    FILLNEXT();
}

}

/*
 *  Program entry point.
 */

int main(int argc, char **argv) {
    long elen = 0;
    int efd = embedded_image("/proc/self/exe", &elen);
    if (efd < 0 && argv[0] && strchr(argv[0], '/'))
        efd = embedded_image(argv[0], &elen);
    g_argc = argc;
    g_argv = argv;
    if (efd >= 0) {
        /*  The shell reads its $0 from RELF_ARGV0, as the wrapper script
         *  used to pass it: a login(1) name beginning with `-` arrives
         *  intact now, since no /bin/sh stands in between.  */
        g_argbase = 1;
        if (!getenv("RELF_ARGV0")) setenv("RELF_ARGV0", argv[0], 1);
        load_image_fd(efd, elen);
    } else {
        if (argc < 2) {
            write_str(2, "Usage: relf64 IMAGE [ARGUMENT...]  (relf32 for a 4-byte image)\n");
            return 1;
        }
        load_image(argv[1]);
    }
    g_ip = (UNS64)(uintptr_t)base;
    g_rp = g_ip + MEMSIZE;
#if GUARD
    install_guards(base);
    /*  Below the return stack's guard page. TWO cells of slack, not
     *  one: with TOS caching dsp sits a cell ABOVE the logical top, so
     *  with one the empty stack would put dsp on the guard and the first
     *  read of the second item would trap (PROGRESS.md 206).  */
    g_dsp = g_ip + MEMSIZE - RSTACK_BYTES - g_page - 2 * CELL_BYTES;
#else
    g_dsp = g_ip + MEMSIZE - RSTACK_BYTES - CELL_BYTES;
#endif
    g_rp_limit  = g_ip + MEMSIZE - RSTACK_BYTES;
    g_dsp_limit = g_ip + MEMSIZE - RSTACK_BYTES - DSTACK_BYTES;
    CELL(g_dsp) = g_ip;
#if !GUARD
    {   struct sigaction sa;               /* with GUARD, install_guards' one handler (958) */
        memset(&sa, 0, sizeof sa);
        sigemptyset(&sa.sa_mask);
        sa.sa_sigaction = fpe_trap;
        sa.sa_flags = SA_SIGINFO;                  /* si_code: sent or not (958) */
        sigaction(SIGFPE, &sa, (struct sigaction *)0);
        sa.sa_sigaction = segv_trap;
        sigaction(SIGSEGV, &sa, (struct sigaction *)0);
        sigaction(SIGBUS, &sa, (struct sigaction *)0);
    }
#endif
    /*  A trap comes back here (556): the VM again, at the trap word, with
     *  the code on top - and both stack pointers 1 KB above their floors,
     *  not at their tops as at the start. The stacks grow down from the
     *  tops, so the outermost frames - COLD's, the shell's loop - live
     *  there: restarted at the tops, TRAPPED's own calls overwrote them,
     *  and after the THROW the shell returned into garbage (found at once:
     *  "return stack overflow"). Near the floors is what only the deepest
     *  recursion reaches, and a trap there is what the THROW discards.  */
    if (sigsetjmp(g_trap_env, 1)) {
        g_ip = g_trap_xt;
        g_rp = g_rp_limit + 1024;
#if GUARD
        g_dsp = g_dsp_limit + g_page + 1024;
#else
        g_dsp = g_dsp_limit + 1024;
#endif
        CELL(g_dsp) = (UNS64)g_trap_code;
    }
    virtual_machine();
    return 0; /* unreachable: virtual_machine() only leaves via BYE/EOF */
}
