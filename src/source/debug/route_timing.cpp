#include "debug/route_timing.h"

#include "config/settings.h"
#include "utils/lockable.h"
#include "utils/log.h"
#include "utils/timing.h"

#include <algorithm>

namespace sea::debug {

	namespace {

		constexpr std::uint32_t kSummaryInterval = 500;

		// Route durations since the last summary.
		struct RouteTimings {
			std::uint32_t numberOfSamples = 0;
			std::int64_t totalTicks = 0;
			std::int64_t maxTicks = 0;
		};

		// Thread: Any
		Lockable<RouteTimings> g_routeTimings;

	}

	// Starts timing a route. Returns start time or 0 if `[Debug] bLogRouteTiming` is off.
	std::int64_t BeginRouteTiming() {
		if (!config::Get().debug.logRouteTiming) {
			return 0;
		}

		return timing::Now();
	}

	// Records time since `BeginRouteTiming`. Logs average and maximum every 500 sounds.
	void EndRouteTiming(std::int64_t startTime) {
		if (startTime == 0) {
			return;
		}

		const std::int64_t elapsed = timing::Now() - startTime;

		auto timings = g_routeTimings.Lock();

		++timings->numberOfSamples;
		timings->totalTicks += elapsed;
		timings->maxTicks = std::max(timings->maxTicks, elapsed);

		if (timings->numberOfSamples < kSummaryInterval) {
			return;
		}

		const double averageMicroseconds = timing::TicksToMicroseconds(static_cast<double>(timings->totalTicks) / timings->numberOfSamples);
		const double maxMicroseconds = timing::TicksToMicroseconds(static_cast<double>(timings->maxTicks));

		SEA_LOG("[Timing] Route: %u sounds, Avg %.1f us, Max %.1f us (DeferEaxSets=%d)", timings->numberOfSamples,
			averageMicroseconds, maxMicroseconds, config::Get().debug.deferEaxSets);

		*timings = {};
	}

}
