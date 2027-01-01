/* CPU capabilities, first use, register ownership and signal frames.
 * Keep values live across a real kernel entry, without a C call which
 * could itself change a caller-saved register. */
#define _GNU_SOURCE
#include <assert.h>
#include <cpuid.h>
#include <fenv.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <sys/auxv.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <syllable/sysinfo.h>
#include <unistd.h>

static int features;
static volatile sig_atomic_t handled, fresh, live;
static unsigned migrations;

static unsigned int mxcsr(void)
{
	unsigned int value;
	__asm__ volatile ("stmxcsr %0" : "=m"(value));
	return value;
}

static void rounding(int mode)
{
	unsigned short control;
	__asm__ volatile ("fnstcw %0" : "=m"(control));
	assert((control & 0x3f) == 0x3f);
	assert(fegetround() == mode);
	if (features & CPU_FEATURE_SSE)
		assert(((mxcsr() >> 3) & 0xc00) == (unsigned)mode);
}

static void handler(int sig, siginfo_t *info, void *ctx)
{
	ucontext_t *uc = ctx;
	fpregset_t fp = uc->uc_mcontext.fpregs;
	if (!fp)
		fresh = 1;
	else if ((fp->status >> 16) != ((features & CPU_FEATURE_FXSAVE) ? 0u : 0xffffu))
		_exit(21);
	if (live && (!fp || ((fp->tag >> 14) & 3) != 0))
		_exit(24);
	if (features & CPU_FEATURE_SSE)
		__asm__ volatile ("xorps %xmm5,%xmm5");
	if (fesetround(FE_DOWNWARD))
		_exit(22);
	handled++;
}

/* ST(0) is physical register 7 after one push. Check the signal
 * frame's full tag word as well as the registers after sigreturn. */
__attribute__((target("no-mmx,no-sse,no-sse2")))
static void live_signal(void)
{
	int pid = getpid(), nr = SYS_kill;
	int in = 37, out;
	live = 1;
	__asm__ volatile ("fildl %2; int $0x80; fistpl %0"
		: "=m"(out), "+a"(nr) : "m"(in), "b"(pid), "c"(SIGUSR1) : "memory", "cc");
	assert(nr == 0 && out == in && handled == 3);
	live = 0;
	if (features & CPU_FEATURE_SSE2) {
		nr = SYS_kill;
		__asm__ volatile ("movd %2,%%xmm5; int $0x80; movd %%xmm5,%0"
			: "=m"(out), "+a"(nr) : "m"(in), "b"(pid), "c"(SIGUSR1) : "memory", "cc");
		assert(nr == 0 && out == in && handled == 4);
	}
}

static unsigned apic_id(void)
{
	unsigned a, b, c, d;
	__cpuid(1, a, b, c, d);
	return b >> 24;
}

__attribute__((target("no-mmx,no-sse,no-sse2")))
static void *worker(void *arg)
{
	unsigned id = (uintptr_t)arg;
	int mode = (id & 1) ? FE_UPWARD : FE_DOWNWARD;
	assert(fesetround(mode) == 0);
	unsigned last = apic_id();
	for (unsigned i = 0; i < 400; i++) {
		int nr = SYS_sched_yield;
		unsigned in = (id << 16) | i, out;
		__asm__ volatile ("fildl %2; int $0x80; fistpl %0"
			: "=m"(out), "+a"(nr) : "m"(in) : "memory", "cc");
		assert(nr == 0 && out == in);
		if (features & CPU_FEATURE_MMX) {
			nr = SYS_sched_yield;
			__asm__ volatile ("movd %2,%%mm3; int $0x80; movd %%mm3,%0; emms"
				: "=m"(out), "+a"(nr) : "m"(in) : "memory", "cc");
			assert(nr == 0 && out == in);
		}
		if (features & CPU_FEATURE_SSE) {
			nr = SYS_sched_yield;
			__asm__ volatile ("movss %2,%%xmm5; int $0x80; movss %%xmm5,%0"
				: "=m"(out), "+a"(nr) : "m"(in) : "memory", "cc");
			assert(nr == 0 && out == in);
		}
		rounding(mode);
		unsigned cpu = apic_id();
		if (cpu != last)
			__atomic_fetch_add(&migrations, 1, __ATOMIC_RELAXED);
		last = cpu;
	}
	return NULL;
}

/* Off-image diagnostic only. Verify both the exception and the state
 * that arrived in the signal frame. Never resume the faulting operation. */
static void divide_signal(int sig, siginfo_t *info, void *ctx)
{
	fpregset_t fp = ((ucontext_t *)ctx)->uc_mcontext.fpregs;
	_exit(sig == SIGFPE && fp && !(fp->cw & 4) && (fp->sw & 4) ? 0 : 25);
}

int main(int argc, char **argv)
{
	system_info sys;
	assert(get_system_info(&sys) == 0);
	features = sys.nCPUType;
	unsigned a, b, c, d;
	__cpuid(1, a, b, c, d);
	unsigned hw = getauxval(AT_HWCAP);
	unsigned base = (1u << 0) | (1u << 4) | (1u << 8) | (1u << 15);
	assert((hw & base) == base && !(hw & ~d));
	assert(!!(hw & bit_MMX) == !!(features & CPU_FEATURE_MMX));
	assert(!!(hw & bit_FXSAVE) == !!(features & CPU_FEATURE_FXSAVE));
	assert(!!(hw & bit_SSE) == !!(features & CPU_FEATURE_SSE));
	assert(!!(hw & bit_SSE2) == !!(features & CPU_FEATURE_SSE2));
	if (argc == 2 && !strcmp(argv[1], "--trap")) {
		struct sigaction trap = { .sa_sigaction = divide_signal, .sa_flags = SA_SIGINFO };
		assert(sigaction(SIGFPE, &trap, NULL) == 0);
		unsigned short control = 0x037b;
		int zero = 0;
		__asm__ volatile ("fnclex; fldcw %0; fld1; fdivs %1; fwait"
			: : "m"(control), "m"(zero) : "memory");
		return 26;
	}
	if (argc > 1) {
		rounding(FE_TONEAREST);
		return 0;
	}

	struct sigaction sa = { .sa_sigaction = handler, .sa_flags = SA_SIGINFO };
	assert(sigaction(SIGUSR1, &sa, NULL) == 0);
	assert(raise(SIGUSR1) == 0 && handled == 1);
	rounding(FE_TONEAREST);
	assert(fesetround(FE_UPWARD) == 0);
	assert(raise(SIGUSR1) == 0 && handled == 2);
	rounding(FE_UPWARD);
	live_signal();
	rounding(FE_UPWARD);
	pid_t child = fork();
	assert(child >= 0);
	if (!child) {
		rounding(FE_UPWARD);
		assert(fesetround(FE_DOWNWARD) == 0);
		execl(argv[0], argv[0], "exec", (char *)NULL);
		_exit(23);
	}
	int status;
	assert(waitpid(child, &status, 0) == child && status == 0);
	rounding(FE_UPWARD);

	pthread_t threads[8];
	for (unsigned i = 0; i < 8; i++)
		assert(pthread_create(&threads[i], NULL, worker, (void *)(uintptr_t)i) == 0);
	for (int i = 0; i < 8; i++)
		assert(pthread_join(threads[i], NULL) == 0);
	rounding(FE_UPWARD);
	printf("CPU state %x hwcap %x fresh %d migrations %u\n", features, hw, fresh, migrations);
	return 0;
}
