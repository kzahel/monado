// SPDX-License-Identifier: BSL-1.0

#include "util/comp_sync.h"
#include "catch_amalgamated.hpp"

#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <thread>
#include <unistd.h>

TEST_CASE("Metal completion pipe fence")
{
	vk_bundle vk{};
	xrt_compositor_fence *fence = nullptr;
	int fds[2];
	REQUIRE(pipe(fds) == 0);
	REQUIRE(comp_fence_import(&vk, fds[0], &fence) == XRT_SUCCESS);

	const uint8_t ok = 1;
	SECTION("Already signaled")
	{
		REQUIRE(write(fds[1], &ok, 1) == 1);
		REQUIRE(xrt_compositor_fence_wait(fence, 0) == XRT_SUCCESS);
		REQUIRE(xrt_compositor_fence_wait(fence, 0) == XRT_SUCCESS);
	}
	SECTION("Timeout followed by concurrent completion")
	{
		REQUIRE(xrt_compositor_fence_wait(fence, 1000000) == XRT_TIMEOUT);
		std::thread writer([&] {
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
			(void)write(fds[1], &ok, 1);
		});
		auto result = xrt_compositor_fence_wait(fence, 1000000000);
		writer.join();
		REQUIRE(result == XRT_SUCCESS);
		REQUIRE(xrt_compositor_fence_wait(fence, 0) == XRT_SUCCESS);
	}
	SECTION("Failed command buffer")
	{
		const uint8_t failed = 0;
		REQUIRE(write(fds[1], &failed, 1) == 1);
		REQUIRE(xrt_compositor_fence_wait(fence, 0) == XRT_ERROR_NATIVE_HANDLE_FENCE_ERROR);
	}
	SECTION("Disconnected writer")
	{
		close(fds[1]);
		fds[1] = -1;
		REQUIRE(xrt_compositor_fence_wait(fence, 0) == XRT_ERROR_NATIVE_HANDLE_FENCE_ERROR);
	}
	SECTION("Destroy without waiting") {}

	xrt_compositor_fence_destroy(&fence);
	int ret = fcntl(fds[0], F_GETFD);
	int error = errno;
	REQUIRE(ret == -1);
	REQUIRE(error == EBADF);
	if (fds[1] >= 0) {
		close(fds[1]);
	}
}
