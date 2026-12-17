// SPDX-License-Identifier: BSL-1.0

#include "os/os_time.h"
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <array>
#include <numeric>

TEST_CASE("macOS precise sleeper wakes within a millisecond")
{
	os_precise_sleeper sleeper{};
	os_precise_sleeper_init(&sleeper);
	REQUIRE(sleeper.timer != nullptr);

	std::array<int64_t, 100> overshoot{};
	for (auto &sample : overshoot) {
		constexpr int32_t delay = 5 * U_TIME_1MS_IN_NS;
		int64_t start = os_monotonic_get_ns();
		os_precise_sleeper_nanosleep(&sleeper, delay);
		sample = os_monotonic_get_ns() - start - delay;
	}
	os_precise_sleeper_deinit(&sleeper);

	// Allow isolated scheduling outliers on busy test machines.
	std::sort(overshoot.begin(), overshoot.end());
	auto mean = std::accumulate(overshoot.begin(), overshoot.end(), int64_t{0}) / int64_t(overshoot.size());
	CAPTURE(mean, overshoot[49], overshoot[94], overshoot.back());
	CHECK(overshoot.front() >= 0);
	CHECK(mean < U_TIME_1MS_IN_NS);
	CHECK(overshoot[94] < U_TIME_1MS_IN_NS);
}

TEST_CASE("macOS precise sleeper tolerates idle teardown and repeated initialization")
{
	os_precise_sleeper sleeper{};
	for (int i = 0; i < 10; ++i) {
		os_precise_sleeper_init(&sleeper);
		os_precise_sleeper_nanosleep(&sleeper, 0);
		os_precise_sleeper_deinit(&sleeper);
		CHECK(sleeper.timer == nullptr);
		CHECK(sleeper.semaphore == nullptr);
	}

	// A zero-initialized sleeper uses the same fallback as a failed init.
	int64_t start = os_monotonic_get_ns();
	os_precise_sleeper_nanosleep(&sleeper, U_TIME_1MS_IN_NS);
	CHECK(os_monotonic_get_ns() - start >= U_TIME_1MS_IN_NS);
}
