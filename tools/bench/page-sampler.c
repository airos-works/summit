/*
 * page-sampler: samples the call stacks of a web process' main thread on air/OS and Haiku, each with
 * its wall-clock time, so that timed-profile.py can keep those inside a benchmark's measured steps.
 * "profile" counts samples only, and half of what a page process does in Speedometer is not measured.
 *
 *   gcc -O2 -fno-omit-frame-pointer -shared -fPIC -o page-sampler.so page-sampler.c
 *   mkdir -m 1777 /boot/system/cache/tmp/page-sampler
 *   LD_PRELOAD=/path/page-sampler.so Summit --profile ... URL
 *
 * Every web process writes PID.bin (int64: time in us, depth and state, then the addresses) and
 * PID.img (its images) there; it can write nowhere else (docs/pgo.md). x86_64, frame pointers.
 *   PAGE_SAMPLER_US=500       interval
 *   PAGE_SAMPLER_WAITING=1    samples a waiting thread too (state 1), to see what it waits for
 */
#include <OS.h>
#include <fcntl.h>
#include <image.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DIRECTORY "/boot/system/cache/tmp/page-sampler"
#define WORDS (1 << 20)
#define DEPTH 200

static int64 sBuffer[WORDS];
static volatile int64 sWritten, sFlushed, sLost;
static volatile int64 sState;
static thread_id sThread;
static addr_t sStackEnd;
static int sFile = -1;


static void
sample(int signal, siginfo_t* info, void* context)
{
	if (find_thread(NULL) != sThread)
		return;

	const mcontext_t* registers = &((ucontext_t*)context)->uc_mcontext;
	int64 start = sWritten, at = start + 2, depth = 0;
	if (at - sFlushed > WORDS - DEPTH - 8) {
		sLost++;
		return;
	}
	sBuffer[start % WORDS] = real_time_clock_usecs();
	sBuffer[at++ % WORDS] = registers->rip;
	depth++;
	addr_t frame = registers->rbp;
	while (depth < DEPTH && frame >= registers->rsp && frame < sStackEnd - 16 && (frame & 7) == 0) {
		addr_t next = ((addr_t*)frame)[0], caller = ((addr_t*)frame)[1];
		if (caller == 0)
			break;
		sBuffer[at++ % WORDS] = caller;
		depth++;
		if (next <= frame)
			break;
		frame = next;
	}
	sBuffer[(start + 1) % WORDS] = depth | sState << 32;
	__sync_synchronize();
	sWritten = at;
}


static void
flush_samples(void)
{
	int64 end = sWritten;
	while (sFlushed < end) {
		int64 offset = sFlushed % WORDS, count = end - sFlushed;
		if (count > WORDS - offset)
			count = WORDS - offset;
		if (write(sFile, sBuffer + offset, count * 8) < 0)
			return;
		sFlushed += count;
	}
}


static void
write_images(const char* path)
{
	FILE* file = fopen(path, "w");
	if (file == NULL)
		return;
	image_info info;
	int32 cookie = 0;
	while (get_next_image_info(0, &cookie, &info) == B_OK)
		fprintf(file, "%lx %lx %s\n", (addr_t)info.text, (addr_t)info.text + info.text_size, info.name);
	fprintf(file, "lost %" B_PRId64 "\n", sLost);
	fclose(file);
}


static int32
sampler(void* data)
{
	/* A page process changes its user and closes the files it inherited while it starts. */
	snooze(6000000);

	char samples[128], images[128];
	snprintf(samples, sizeof(samples), DIRECTORY "/%d.bin", (int)getpid());
	snprintf(images, sizeof(images), DIRECTORY "/%d.img", (int)getpid());
	sFile = open(samples, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0666);
	if (sFile < 0)
		return 1;

	struct sigaction action;
	memset(&action, 0, sizeof(action));
	action.sa_sigaction = sample;
	action.sa_flags = SA_RESTART | SA_SIGINFO;
	sigaction(SIGPROF, &action, NULL);

	const char* value = getenv("PAGE_SAMPLER_US");
	const bigtime_t interval = value != NULL && atol(value) > 0 ? atol(value) : 500;
	const bool waiting = getenv("PAGE_SAMPLER_WAITING") != NULL;
	bigtime_t next = system_time();
	for (int64 i = 1;; i++) {
		next += interval;
		if (next < system_time())
			next = system_time();
		snooze_until(next, B_SYSTEM_TIMEBASE);
		thread_info info;
		if (get_thread_info(sThread, &info) != B_OK)
			return 0;
		sState = info.state == B_THREAD_RUNNING || info.state == B_THREAD_READY ? 0 : 1;
		if (sState == 0 || waiting)
			send_signal(sThread, SIGPROF);
		if (i % 1000 == 0)
			flush_samples();
		if (i % 10000 == 0)
			write_images(images);
	}
}


__attribute__((constructor)) static void
start_sampler(void)
{
	image_info info;
	int32 cookie = 0;
	while (get_next_image_info(0, &cookie, &info) == B_OK) {
		if (info.type == B_APP_IMAGE)
			break;
	}
	if (strstr(info.name, "WebProcess") == NULL)
		return;
	sThread = find_thread(NULL);
	thread_info thread;
	get_thread_info(sThread, &thread);
	sStackEnd = (addr_t)thread.stack_end;
	resume_thread(spawn_thread(sampler, "page sampler", B_REAL_TIME_DISPLAY_PRIORITY, NULL));
}
