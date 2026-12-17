// Copyright 2019-2022, Collabora, Ltd.
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  Independent @ref xrt_compositor_fence implementation.
 * @author Jakob Bornecrantz <jakob@collabora.com>
 * @ingroup comp_util
 */

#include "xrt/xrt_config_os.h"

#include "util/u_misc.h"
#include "util/u_handles.h"
#include "util/u_trace_marker.h"

#include "util/comp_sync.h"

#if defined(XRT_OS_OSX)
#include "os/os_time.h"
#include <errno.h>
#include <limits.h>
#include <poll.h>
#endif

#include <stdio.h>
#include <stdlib.h>

#ifndef XRT_OS_WINDOWS
#include <unistd.h>
#endif


/*
 *
 * Structs.
 *
 */

/*!
 * A very simple implementation of a fence primitive.
 */
struct fence
{
	struct xrt_compositor_fence base;

	struct vk_bundle *vk;

	VkFence fence;
};


/*
 *
 * Fence member functions.
 *
 */

static xrt_result_t
fence_wait(struct xrt_compositor_fence *xcf, uint64_t timeout)
{
	COMP_TRACE_MARKER();

	struct fence *f = (struct fence *)xcf;
	struct vk_bundle *vk = f->vk;

	// Count no handle as signled fence.
	if (f->fence == VK_NULL_HANDLE) {
		return XRT_SUCCESS;
	}

	VkResult ret = vk->vkWaitForFences(vk->device, 1, &f->fence, VK_TRUE, timeout);
	if (ret == VK_TIMEOUT) {
		return XRT_TIMEOUT;
	}
	if (ret != VK_SUCCESS) {
		VK_ERROR(vk, "vkWaitForFences: %s", vk_result_string(ret));
		return XRT_ERROR_VULKAN;
	}

	return XRT_SUCCESS;
}

static void
fence_destroy(struct xrt_compositor_fence *xcf)
{
	COMP_TRACE_MARKER();

	struct fence *f = (struct fence *)xcf;
	struct vk_bundle *vk = f->vk;

	if (f->fence != VK_NULL_HANDLE) {
		vk->vkDestroyFence(vk->device, f->fence, NULL);
		f->fence = VK_NULL_HANDLE;
	}

	free(f);
}


#if defined(XRT_OS_OSX)
// Metal sends a one-byte completion status through a pipe over IPC.
struct fd_fence
{
	struct xrt_compositor_fence base;
	int fd;
	xrt_result_t result;
};

static xrt_result_t
fd_fence_wait(struct xrt_compositor_fence *xcf, uint64_t timeout_ns)
{
	struct fd_fence *f = (struct fd_fence *)xcf;
	if (f->fd < 0) {
		return f->result;
	}

	struct pollfd pfd = {.fd = f->fd, .events = POLLIN};
	uint64_t start = os_monotonic_get_ns();
	uint64_t remaining = timeout_ns;
	for (;;) {
		// Round up and split very long waits without overflowing the timeout.
		uint64_t ms = remaining / 1000000 + (remaining % 1000000 != 0);
		int ret = poll(&pfd, 1, ms > INT_MAX ? INT_MAX : (int)ms);
		if (ret > 0) {
			uint8_t ok = 0;
			ssize_t n = -1;
			if (pfd.revents & (POLLIN | POLLHUP | POLLERR)) {
				do {
					n = read(f->fd, &ok, 1);
				} while (n < 0 && errno == EINTR);
			}
			f->result = n == 1 && ok == 1 ? XRT_SUCCESS : XRT_ERROR_NATIVE_HANDLE_FENCE_ERROR;
			break;
		}
		if (ret < 0 && errno != EINTR) {
			f->result = XRT_ERROR_NATIVE_HANDLE_FENCE_ERROR;
			break;
		}
		uint64_t elapsed = os_monotonic_get_ns() - start;
		if (elapsed >= timeout_ns) {
			return XRT_TIMEOUT;
		}
		remaining = timeout_ns - elapsed;
	}
	close(f->fd);
	f->fd = -1;
	return f->result;
}

static void
fd_fence_destroy(struct xrt_compositor_fence *xcf)
{
	struct fd_fence *f = (struct fd_fence *)xcf;
	if (f->fd >= 0) {
		close(f->fd);
	}
	free(f);
}
#endif

/*
 *
 * 'Exported' function.
 *
 */

xrt_result_t
comp_fence_import(struct vk_bundle *vk, xrt_graphics_sync_handle_t handle, struct xrt_compositor_fence **out_xcf)
{
	COMP_TRACE_MARKER();

#if defined(XRT_OS_OSX)
	if (xrt_graphics_sync_handle_is_valid(handle)) {
		struct fd_fence *f = U_TYPED_CALLOC(struct fd_fence);
		if (f == NULL) {
			return XRT_ERROR_ALLOCATION;
		}
		f->base.wait = fd_fence_wait;
		f->base.destroy = fd_fence_destroy;
		f->fd = handle;
		*out_xcf = &f->base;
		return XRT_SUCCESS;
	}
#endif

	VkFence fence = VK_NULL_HANDLE;

	VkResult ret = vk_create_fence_sync_from_native(vk, handle, &fence);
	if (ret != VK_SUCCESS) {
		return XRT_ERROR_VULKAN;
	}

	// Name for debugging.
	VK_NAME_FENCE(vk, fence, "Comp Sync");

	struct fence *f = U_TYPED_CALLOC(struct fence);
	f->base.wait = fence_wait;
	f->base.destroy = fence_destroy;
	f->fence = fence;
	f->vk = vk;

	*out_xcf = &f->base;

	return XRT_SUCCESS;
}
