/* Copyright (C) 2026 KunanyiOS contributors. SPDX-License-Identifier: BSD-2-Clause */
/*
 * Why CurlPartitionShareHaiku has a connection pool per scheduler worker:
 * libcurl driven as the network process drives it (four threads with a multi
 * handle each, every host in one of them, handles freed on another thread),
 * with a sanitizer. Not a part of any build: share-race.sh builds and runs it.
 *
 *   share-race shared|worker|own SECONDS
 *
 *   shared  one share with connections for all the threads (Summit until
 *           23 December 2026): data races and uses after free in libcurl
 *   worker  a share with connections per thread (Summit since)
 *   own     one share of DNS answers and TLS sessions for all, connections in
 *           each multi handle's own pool (the profile's own requests)
 */
#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { kThreads = 4, kHosts = 24, kTransfers = 12, kFirstPort = 24400 };

static pthread_mutex_t gLocks[kThreads + 1][CURL_LOCK_DATA_LAST + 1];
static CURLSH* gShares[kThreads + 1];
static int gPerWorker, gOwnPools, gSeconds;
static long gSucceeded[kThreads], gFailed[kThreads];

static pthread_mutex_t gFreeLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gFreeCondition = PTHREAD_COND_INITIALIZER;
static CURL* gToFree[kThreads * kTransfers + 65536];
static int gToFreeCount, gStopFreeing;

static double now(void)
{
	struct timespec time;
	clock_gettime(CLOCK_MONOTONIC, &time);
	return time.tv_sec + time.tv_nsec / 1e9;
}

static void lockShare(CURL* handle, curl_lock_data data, curl_lock_access access, void* locks)
{
	(void)handle; (void)access;
	pthread_mutex_lock(&((pthread_mutex_t*)locks)[data]);
}

static void unlockShare(CURL* handle, curl_lock_data data, void* locks)
{
	(void)handle;
	pthread_mutex_unlock(&((pthread_mutex_t*)locks)[data]);
}

static size_t discard(char* data, size_t size, size_t count, void* user)
{
	(void)data; (void)user;
	return size * count;
}

static CURLSH* makeShare(int index)
{
	CURLSH* share = curl_share_init();
	for (int i = 0; i <= CURL_LOCK_DATA_LAST; i++)
		pthread_mutex_init(&gLocks[index][i], NULL);
	curl_share_setopt(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
	curl_share_setopt(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
	if (!gOwnPools)
		curl_share_setopt(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_CONNECT);
	curl_share_setopt(share, CURLSHOPT_LOCKFUNC, lockShare);
	curl_share_setopt(share, CURLSHOPT_UNLOCKFUNC, unlockShare);
	curl_share_setopt(share, CURLSHOPT_USERDATA, gLocks[index]);
	return share;
}

static void addTransfer(CURLM* multi, int thread, unsigned* seed)
{
	char url[64];
	int host = (rand_r(seed) % (kHosts / kThreads)) * kThreads + thread;
	snprintf(url, sizeof(url), "https://127.0.0.1:%d/", kFirstPort + host);
	CURL* handle = curl_easy_init();
	curl_easy_setopt(handle, CURLOPT_URL, url);
	curl_easy_setopt(handle, CURLOPT_SSL_VERIFYPEER, 0L);
	curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, 0L);
	curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, discard);
	curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(handle, CURLOPT_TIMEOUT, 8L);
	curl_easy_setopt(handle, CURLOPT_SHARE, gShares[gPerWorker ? thread : kThreads]);
	curl_multi_add_handle(multi, handle);
}

static void* runWorker(void* argument)
{
	int thread = (int)(long)argument, live = 0;
	unsigned seed = thread + 1;
	CURLM* multi = curl_multi_init();
	curl_multi_setopt(multi, CURLMOPT_MAX_HOST_CONNECTIONS, 6L);
	double end = now() + gSeconds;
	for (; live < kTransfers; live++)
		addTransfer(multi, thread, &seed);
	while (live) {
		int running, queued;
		CURLMsg* message;
		curl_multi_perform(multi, &running);
		while ((message = curl_multi_info_read(multi, &queued))) {
			CURL* handle = message->easy_handle;
			if (message->data.result == CURLE_OK)
				gSucceeded[thread]++;
			else
				gFailed[thread]++;
			curl_multi_remove_handle(multi, handle);
			pthread_mutex_lock(&gFreeLock);
			gToFree[gToFreeCount++] = handle;
			pthread_cond_signal(&gFreeCondition);
			pthread_mutex_unlock(&gFreeLock);
			live--;
			if (now() < end) {
				addTransfer(multi, thread, &seed);
				live++;
			}
		}
		if (live)
			curl_multi_poll(multi, NULL, 0, 100, NULL);
	}
	curl_multi_cleanup(multi);
	return NULL;
}

static void* freeHandles(void* unused)
{
	(void)unused;
	pthread_mutex_lock(&gFreeLock);
	for (;;) {
		while (!gToFreeCount && !gStopFreeing)
			pthread_cond_wait(&gFreeCondition, &gFreeLock);
		if (!gToFreeCount)
			break;
		CURL* handle = gToFree[--gToFreeCount];
		pthread_mutex_unlock(&gFreeLock);
		curl_easy_cleanup(handle);
		pthread_mutex_lock(&gFreeLock);
	}
	pthread_mutex_unlock(&gFreeLock);
	return NULL;
}

int main(int argc, char** argv)
{
	if (argc != 3) {
		fprintf(stderr, "usage: share-race shared|worker|own SECONDS\n");
		return 2;
	}
	gPerWorker = !strcmp(argv[1], "worker");
	gOwnPools = !strcmp(argv[1], "own");
	gSeconds = atoi(argv[2]);
	curl_global_init(CURL_GLOBAL_ALL);
	for (int i = 0; i <= kThreads; i++)
		gShares[i] = makeShare(i);
	pthread_t workers[kThreads], freer;
	pthread_create(&freer, NULL, freeHandles, NULL);
	for (long i = 0; i < kThreads; i++)
		pthread_create(&workers[i], NULL, runWorker, (void*)i);
	long succeeded = 0, failed = 0;
	for (int i = 0; i < kThreads; i++) {
		pthread_join(workers[i], NULL);
		succeeded += gSucceeded[i];
		failed += gFailed[i];
	}
	pthread_mutex_lock(&gFreeLock);
	gStopFreeing = 1;
	pthread_cond_signal(&gFreeCondition);
	pthread_mutex_unlock(&gFreeLock);
	pthread_join(freer, NULL);
	for (int i = 0; i <= kThreads; i++)
		curl_share_cleanup(gShares[i]);
	printf("%s: %ld succeeded, %ld failed\n", argv[1], succeeded, failed);
	return failed != 0;
}
