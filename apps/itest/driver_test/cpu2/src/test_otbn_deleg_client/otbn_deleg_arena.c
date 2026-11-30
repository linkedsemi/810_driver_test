/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared worker-thread stack arena (see otbn_deleg_arena.h).
 *
 * Role-sized: the delegation server (cpu1) keeps 4 KiB per slot because its
 * local OTBN backend spends more stack; the client (cpu2) needs only 2 KiB.
 * The chosen size is validated on board from the "INFO stack_peak" lines;
 * shrink only with that evidence.
 */
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "otbn_deleg_arena.h"

#if defined(CONFIG_MBEDTLS_LINKEDSEMI_OTBN_DELEGATION_SERVER)
#define OTBN_WORKER_STACK_SIZE 4096
#else
#define OTBN_WORKER_STACK_SIZE 2048
#endif

static K_THREAD_STACK_ARRAY_DEFINE(otbn_worker_stk, OTBN_ARENA_SLOTS,
				   OTBN_WORKER_STACK_SIZE);
static struct k_thread otbn_worker_thr[OTBN_ARENA_SLOTS];
static bool otbn_worker_busy[OTBN_ARENA_SLOTS];

int otbn_worker_slot_alloc(void)
{
	for (int i = 0; i < OTBN_ARENA_SLOTS; i++) {
		if (!otbn_worker_busy[i]) {
			otbn_worker_busy[i] = true;
			return i;
		}
	}
	return -1;
}

void otbn_worker_slot_release(int slot)
{
	if (slot >= 0 && slot < OTBN_ARENA_SLOTS) {
		otbn_worker_busy[slot] = false;
	}
}

struct k_thread *otbn_worker_thread(int slot)
{
	return &otbn_worker_thr[slot];
}

k_thread_stack_t *otbn_worker_stack(int slot)
{
	return otbn_worker_stk[slot];
}

size_t otbn_worker_stack_size(void)
{
	return OTBN_WORKER_STACK_SIZE;
}

static void otbn_worker_report_peak(int slot, const char *what)
{
	size_t unused = 0;

	if (k_thread_stack_space_get(&otbn_worker_thr[slot], &unused) == 0) {
		printk("INFO stack_peak: what=%s,slot=%d,used=%u,unused=%u,of=%u\n",
		       what, slot, (unsigned)(OTBN_WORKER_STACK_SIZE - unused),
		       (unsigned)unused, (unsigned)OTBN_WORKER_STACK_SIZE);
	} else {
		printk("INFO stack_peak: what=%s,slot=%d,used=unknown\n",
		       what, slot);
	}
}

void otbn_worker_finish_joined(int slot, const char *what)
{
	otbn_worker_report_peak(slot, what);
	otbn_worker_slot_release(slot);
}

int otbn_worker_wait_and_recycle(int slot, struct k_sem *done,
				 k_timeout_t timeout, const char *what)
{
	int got = k_sem_take(done, timeout);

	if (got != 0) {
		/* Timed out: the worker may still be live -> never recycle. */
		printk("INFO stack_peak: what=%s,slot=%d,timed_out=1,recycled=0\n",
		       what, slot);
		return got;
	}

	{
		int jr = k_thread_join(&otbn_worker_thr[slot], K_MSEC(1000));

		if (jr != 0) {
			printk("INFO stack_peak: what=%s,slot=%d,join_rc=%d,recycled=0\n",
			       what, slot, jr);
			return got;
		}
	}

	otbn_worker_report_peak(slot, what);
	otbn_worker_slot_release(slot);
	return got;
}
