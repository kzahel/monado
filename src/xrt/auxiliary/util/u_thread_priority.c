// Copyright 2023-2026, Collabora, Ltd.
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief Set thread priorities in a cross-platform manner
 * @author Jakob Bornecrantz <jakob@collabora.com>
 * @author Korcan Hussein <korcan.hussein@collabora.com>
 *
 * @ingroup aux_util
 */

#include "xrt/xrt_config_os.h"

#include "util/u_thread_priority.h"

#if defined(XRT_OS_OSX)
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <pthread/qos.h>
#endif

#if defined(XRT_OS_LINUX)
#include "util/u_linux.h"
#endif

#if defined(XRT_OS_ANDROID)
#include "util/u_android.h"
#endif

bool
u_try_to_set_realtime_priority_on_thread(enum u_logging_level log_level, const char *name)
{
#if defined(XRT_OS_LINUX)
	if (u_linux_try_to_set_realtime_priority_on_thread(log_level, name)) {
		return true;
	}
#endif

#if defined(XRT_OS_ANDROID)
	/*!
	 * On Android, SCHED_FIFO requires CAP_SYS_NICE or a privileged SELinux domain,
	 * neither of which is available to a regular app process. We therefore fall back
	 * to the highest priority achievable within standard app sandbox constraints.
	 */
	if (u_android_try_to_set_highest_priority_on_thread(log_level, name)) {
		return true;
	}
#endif

#if defined(XRT_OS_OSX)
	mach_timebase_info_data_t timebase;
	if (mach_timebase_info(&timebase) == KERN_SUCCESS && timebase.numer != 0) {
		// Request 0.5 ms of work within 2 ms in Mach ticks. XNU may raise
		// the computation budget to half the constraint.
		thread_time_constraint_policy_data_t policy = {
		    .period = 0,
		    .computation = (uint32_t)(500000ULL * timebase.denom / timebase.numer),
		    .constraint = (uint32_t)(2000000ULL * timebase.denom / timebase.numer),
		    .preemptible = TRUE,
		};
		mach_port_t self = mach_thread_self();
		kern_return_t result = thread_policy_set(self, THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&policy,
		                                         THREAD_TIME_CONSTRAINT_POLICY_COUNT);
		mach_port_deallocate(mach_task_self(), self);
		if (result == KERN_SUCCESS) {
			return true;
		}
		U_LOG_IFL_D(log_level, "Time constraint policy unavailable for %s: %d", name ? name : "current thread",
		            result);
	}

	int ret = pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
	if (ret == 0) {
		return true;
	}
	U_LOG_IFL_W(log_level, "Failed to set interactive QoS for %s: %d", name ? name : "current thread", ret);
#endif

	return false;
}
