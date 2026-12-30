/* Elapsed milliseconds per batch. Round 0 warms up the guest. */
#include <assert.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <syllable/sysinfo.h>

static int request[2], reply[2];
static int mode, scale = 1;

static double now(void)
{
	struct timespec t;
	assert(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
	return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
}

__attribute__((target("no-mmx,no-sse,no-sse2")))
static void exchange(int server)
{
	int in = server ? request[0] : reply[0];
	int out = server ? reply[1] : request[1];
	char c = 1;
	for (int i = 0; i < 2000 * scale; ++i) {
		if (server)
			assert(read(in, &c, 1) == 1);
		if (mode == 1)
			__asm__ volatile ("fld1; fstp %%st(0)" ::: "st");
		if (mode == 2)
			__asm__ volatile ("pxor %xmm0,%xmm0");
		assert(write(out, &c, 1) == 1);
		if (!server)
			assert(read(in, &c, 1) == 1);
	}
}

static void *peer(void *arg)
{
	exchange(1);
	return NULL;
}

static double handoff(int op)
{
	pthread_t t;
	mode = op;
	double start = now();
	assert(pthread_create(&t, NULL, peer, NULL) == 0);
	exchange(0);
	assert(pthread_join(t, NULL) == 0);
	return now() - start;
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "stamp")) {
		system_info info;
		assert(get_system_info(&info) == 0);
		printf("%.3f %d\n", now(), (info.nMaxPages - info.nFreePages) * 4);
		return 0;
	}
	/* Avoid measuring only a few timer ticks on faster guests. */
	if (argc == 2 && !strcmp(argv[1], "long"))
		scale = 10;
	system_info info;
	assert(get_system_info(&info) == 0);
	int required = CPU_FEATURE_FXSAVE | CPU_FEATURE_SSE | CPU_FEATURE_SSE2;
	assert(pipe(request) == 0 && pipe(reply) == 0);
	sem_t sem;
	pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	assert(sem_init(&sem, 0, 1) == 0);
	for (int i = 0; i < 8; ++i) {
		double a = handoff(0);
		double b = handoff(1);
		double c = (info.nCPUType & required) == required ? handoff(2) : 0;
		double start = now();
		for (int j = 0; j < 500000 * scale; ++j) {
			assert(sem_wait(&sem) == 0);
			assert(sem_post(&sem) == 0);
		}
		double d = now();
		for (int j = 0; j < 500000 * scale; ++j) {
			assert(pthread_mutex_lock(&lock) == 0);
			assert(pthread_mutex_unlock(&lock) == 0);
		}
		double e = now();
		for (int j = 0; j < 32 * scale; ++j) {
			int status;
			pid_t child = fork();
			if (!child)
				_exit(0);
			assert(child > 0 && waitpid(child, &status, 0) == child && status == 0);
		}
		printf("cpu %d %.3f %.3f %.3f %.3f %.3f %.3f\n", i, a, b, c, d-start, e-d, now()-e);
	}
	return 0;
}
