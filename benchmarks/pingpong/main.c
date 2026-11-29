/* SPDX-FileCopyrightText: 2026 HI-REST and the HFIM contributors */
/* SPDX-License-Identifier: MIT */

/*
 * pingpong - two harts hand one shared variable back and forth, for Ruby.
 *
 * A coherence fault needs coherence traffic, and one hart makes none: its
 * lines never leave its own L1. Here hart 0 starts hart 1 and the two take
 * turns on pingpong_var: a hart waits until the value has its parity
 * (even for hart 0, odd for hart 1), adds one, and so hands it to the
 * other. Every turn moves the line from one L1 to the other through Ruby,
 * so it is nearly always in some controller's MSHR, TBE or directory
 * entry. pingpong_var is the campaigns' ruby_target_symbol.
 *
 * Then hart 1 exits and hart 0 sweeps 512 KiB, more than the L1D and the
 * 256 kB L2 Ruby is given hold together: it writes one word per 64-byte
 * line, so the lines it evicts are written back to main memory, and reads
 * them back. That is what nvm_tags acts on (a writeback NVMain drops is
 * read back stale), and how a flip in main memory under ruby_directory
 * can be read back. Each step reads pingpong_var, which keeps its line
 * cached nearly all the time for the ruby_* injectors.
 *
 * gem5 runs this as a Linux program in syscall emulation (hfim-sdk's
 * gem5-se build, glibc's own start-up, no start.S). It starts one thread;
 * a second hart starts only through clone(CLONE_VM|CLONE_THREAD, stack),
 * which gem5 answers with the halted context of the second CPU (the
 * campaigns set num_cores: 2). The program runs in user mode, so there is
 * no mhartid, mstatus or wfi: clone's return value says which hart is
 * which. The new hart's stack is a static array: inside the ELF's loaded
 * segment, which gem5 maps when it loads the program, as it would not a
 * stack carved out beyond it.
 *
 * Hart 1 ends with exit (this thread only), and gem5 then clears
 * hart1_tid (CLONE_CHILD_CLEARTID). Hart 0 calls fim_exit, whose
 * exit_group halts whatever is left, only after that: halting hart 1 from
 * hart 0 while hart 1 has a load in flight trips a gem5 assertion
 * (TimingSimpleCPU::suspendContext, `_status == Running`).
 *
 * The result has a closed form, with P0 the start value, N the turns of
 * each hart and L the lines swept (all mod 2^64):
 *
 *   pingpong_var = P0 + 2N                        = 0x1111111100000200
 *   checksum     = 2N*P0 + 2N^2 + N + L(L-1)/2    = 0x222222000201f100
 */

#include "hfim.h"

#define P0          0x1111111100000000UL   /* even: hart 0 goes first */
#define TURNS       256                    /* turns each hart takes */
#define LINE_WORDS  8                      /* 64-byte lines */
#define SWEEP_LINES 8192                   /* 512 KiB */

#define FENCE() __asm__ __volatile__("fence rw, rw" ::: "memory")

/* clone(2) as gem5 implements it for riscv64 Linux: a0 flags, a1 the new
 * stack, a2 parent_tid, a3 tls, a4 child_tid. The flags make hart 1 a
 * thread of this process (memory, files and signal handlers shared) whose
 * exit clears *child_tid. */
#define NR_CLONE            220
#define NR_EXIT             93
#define CLONE_VM            0x00000100UL
#define CLONE_FS            0x00000200UL
#define CLONE_FILES         0x00000400UL
#define CLONE_SIGHAND       0x00000800UL
#define CLONE_THREAD        0x00010000UL
#define CLONE_SYSVSEM       0x00040000UL
#define CLONE_CHILD_CLEARTID 0x00200000UL
#define HART1_FLAGS (CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | \
                     CLONE_THREAD | CLONE_SYSVSEM | CLONE_CHILD_CLEARTID)

/* Each in a line of its own, so only pingpong_var moves between the L1s
 * while the harts take turns. */
volatile unsigned long pingpong_var __attribute__((aligned(64)));
volatile unsigned long checksum __attribute__((aligned(64)));
static volatile unsigned long acc[2][LINE_WORDS] __attribute__((aligned(64)));
static volatile unsigned long hart1_tid __attribute__((aligned(64)));

static volatile unsigned long sweep[SWEEP_LINES * LINE_WORDS] __attribute__((aligned(64)));
static unsigned char hart1_stack[16384] __attribute__((aligned(16)));

void hart1_main(void) __attribute__((noreturn, used));

static void take_turns(unsigned long me)
{
    for (int i = 0; i < TURNS; i++) {
        unsigned long v;
        while (((v = pingpong_var) & 1) != me)
            FENCE();
        v = v + 1;
        acc[me][0] += v;
        FENCE();
        pingpong_var = v;           /* the other hart's turn */
        FENCE();
    }
}

/* Hart 1, on hart1_stack. It never returns: there is no frame to return
 * to, only the clone() hart 0 made. */
void hart1_main(void)
{
    take_turns(1);
    FENCE();
    register long a0 __asm__("a0") = 0;
    register long a7 __asm__("a7") = NR_EXIT;
    __asm__ __volatile__("ecall" : : "r"(a0), "r"(a7) : "memory");
    for (;;) {
    }
}

/* Start hart 1. In hart 0 this returns clone's result: hart 1's thread
 * id, or -errno when gem5 has no halted CPU to give (num_cores < 2). Hart
 * 1 leaves through hart1_main and never comes back here. */
static long start_hart1(void)
{
    register long a0 __asm__("a0") = (long)HART1_FLAGS;
    register long a1 __asm__("a1") = (long)(hart1_stack + sizeof hart1_stack);
    register long a2 __asm__("a2") = 0;
    register long a3 __asm__("a3") = 0;
    register long a4 __asm__("a4") = (long)&hart1_tid;
    register long a7 __asm__("a7") = NR_CLONE;
    __asm__ __volatile__(
        "ecall\n\t"
        "bnez a0, 1f\n\t"
        "call hart1_main\n"         /* hart 1: sp is the top of hart1_stack */
        "1:"
        : "+r"(a0)
        : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a7)
        : "memory");
    return a0;
}

int main(void)
{
    pingpong_var = P0;
    hart1_tid = 1;                  /* gem5 clears it when hart 1 exits */
    FENCE();
    if (start_hart1() <= 0)
        fim_exit(FIM_EXIT_CRASH);   /* one hart would wait forever */

    fim_init();

    take_turns(0);
    while (hart1_tid != 0)
        FENCE();

    for (unsigned long j = 0; j < SWEEP_LINES; j++)
        sweep[j * LINE_WORDS] = pingpong_var + j;
    unsigned long s = 0;
    for (unsigned long j = 0; j < SWEEP_LINES; j++)
        s += sweep[j * LINE_WORDS] - pingpong_var;

    checksum = acc[0][0] + acc[1][0] + s;

    fim_exit(FIM_EXIT_SUCCESS);
}
