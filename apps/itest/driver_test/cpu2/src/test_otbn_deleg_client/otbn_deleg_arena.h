/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared worker-thread stack arena for the otbn_deleg* test packages.
 *
 * The ECDSA, RSA and private-key-slot test translation units in one image all
 * borrow from this single two-slot arena instead of owning dedicated static
 * stacks. Two slots is the minimum that lets the concurrent items run two
 * workers at once; everything else runs one at a time.
 *
 * Recycling safety rule: a slot is returned to the pool ONLY after its thread
 * has been observed to finish (completion semaphore received AND
 * k_thread_join() succeeded). A worker that timed out may still be blocked in
 * the proxy, so its slot is deliberately NOT recycled.
 */
#ifndef OTBN_DELEG_ARENA_H
#define OTBN_DELEG_ARENA_H

#include <zephyr/kernel.h>

#define OTBN_ARENA_SLOTS 2

/* Claim a free slot (0..OTBN_ARENA_SLOTS-1) or -1 when none is free. */
int otbn_worker_slot_alloc(void);

/* Return a slot to the pool. Only call once its thread is confirmed dead. */
void otbn_worker_slot_release(int slot);

/* Per-slot objects to hand to k_thread_create(). */
struct k_thread *otbn_worker_thread(int slot);
k_thread_stack_t *otbn_worker_stack(int slot);
size_t otbn_worker_stack_size(void);

/*
 * Wait for a worker's completion semaphore, then -- only if it fired -- join
 * the thread so the slot can be safely recycled, report the stack high-water
 * mark, and release the slot. Returns the k_sem_take() result unchanged so
 * callers keep their original pass/fail judgement. On timeout the slot is NOT
 * recycled (the worker may still be live).
 */
int otbn_worker_wait_and_recycle(int slot, struct k_sem *done,
				 k_timeout_t timeout, const char *what);

/*
 * For callers that join themselves (e.g. k_thread_join(K_FOREVER)): report
 * the peak and free the slot. Call only after a successful join.
 */
void otbn_worker_finish_joined(int slot, const char *what);

#endif /* OTBN_DELEG_ARENA_H */
