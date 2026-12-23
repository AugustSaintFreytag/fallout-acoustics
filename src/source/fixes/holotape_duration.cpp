#include "fixes/holotape_duration.h"

#include "config/settings.h"
#include "engine/addresses.h"
#include "engine/holotapes.h"
#include "utils/log.h"
#include "utils/memory.h"

#include <algorithm>

namespace sea::fixes {

	using mem::Field;

	namespace {

		// Minimum total time in ms.
		constexpr float kMinTotalTime = 1.0f;

		// Last written total time in ms, 0 if none.
		//
		// Thread: Main
		float g_writtenTotalTime = 0.0f;

	}

	// Adds the holotape duration offset to the total time of the playing holotape.
	//
	// Thread: Main
	void UpdateHolotapeDuration() {
		const float offsetMilliseconds = config::Get().fixes.holotapeDurationOffset * 1000.0f;
		void* mapMenu = engine::GetMapMenu();

		if (offsetMilliseconds == 0.0f || !mapMenu) {
			return;
		}

		// Total time only drives the display in the Pip-Boy, not playback.
		float& totalTime = Field<float>(mapMenu, engine::kMapMenu_HolotapeTotalTime);

		if (totalTime <= 0.0f) {
			g_writtenTotalTime = 0.0f;

			return;
		}

		// If total time is still the written total time, offset was already added.
		if (totalTime == g_writtenTotalTime) {
			return;
		}

		const float engineTotalTime = totalTime;
		// A total time of 0 would stop the time display.
		totalTime = std::max(engineTotalTime + offsetMilliseconds, kMinTotalTime);
		g_writtenTotalTime = totalTime;

		SEA_LOG("[Holotape] Total time %.1f s -> %.1f s", engineTotalTime / 1000.0f, totalTime / 1000.0f);
	}

}
