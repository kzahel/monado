// SPDX-License-Identifier: BSL-1.0

#include "os/os_time.h"

#include <dispatch/dispatch.h>
#include <time.h>


// One waiter per sleeper. Only the semaphore is shared with the queue,
// so no handler ever dereferences caller-owned storage.
static void
signal_sleeper(void *context)
{
	dispatch_semaphore_signal(context);
}

void
os_precise_sleeper_init(struct os_precise_sleeper *ops)
{
	ops->timer = NULL;
	ops->semaphore = NULL;

	dispatch_queue_attr_t attr =
	    dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0);
	dispatch_queue_t queue = dispatch_queue_create("org.monado.precise-sleeper", attr);
	if (queue == NULL) {
		return;
	}

	dispatch_semaphore_t semaphore = dispatch_semaphore_create(0);
	if (semaphore == NULL) {
		dispatch_release(queue);
		return;
	}

	dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, DISPATCH_TIMER_STRICT, queue);
	dispatch_release(queue); // The source retains its target queue.
	if (timer == NULL) {
		dispatch_release(semaphore);
		return;
	}

	dispatch_set_context(timer, semaphore);
	dispatch_source_set_event_handler_f(timer, signal_sleeper);
	dispatch_source_set_cancel_handler_f(timer, signal_sleeper);
	dispatch_activate(timer);
	ops->timer = timer;
	ops->semaphore = semaphore;
}

void
os_precise_sleeper_deinit(struct os_precise_sleeper *ops)
{
	dispatch_source_t timer = ops->timer;
	if (timer == NULL) {
		return;
	}

	// Each one-shot wake has been consumed by the sleeping thread. The
	// cancellation handler runs after the last event handler has returned.
	dispatch_semaphore_t semaphore = ops->semaphore;
	dispatch_source_cancel(timer);
	dispatch_semaphore_wait(semaphore, DISPATCH_TIME_FOREVER);
	dispatch_release(timer);
	dispatch_release(semaphore);
	ops->timer = NULL;
	ops->semaphore = NULL;
}

void
os_precise_sleeper_nanosleep(struct os_precise_sleeper *ops, int32_t nsec)
{
	if (nsec <= 0) {
		return;
	}
	if (ops->timer == NULL) {
		os_nanosleep(nsec);
		return;
	}

	// Dispatch may fire early even with zero leeway. Re-arm until the
	// CLOCK_UPTIME_RAW deadline is reached, without changing caller QoS.
	uint64_t target_ns = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) + (uint64_t)nsec;
	for (;;) {
		uint64_t now_ns = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
		if (now_ns >= target_ns) {
			break;
		}
		dispatch_time_t deadline = dispatch_time(DISPATCH_TIME_NOW, (int64_t)(target_ns - now_ns));
		dispatch_source_set_timer(ops->timer, deadline, DISPATCH_TIME_FOREVER, 0);
		dispatch_semaphore_wait(ops->semaphore, DISPATCH_TIME_FOREVER);
	}
}
