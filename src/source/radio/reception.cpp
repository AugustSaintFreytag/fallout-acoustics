#include "radio/reception.h"

#include "config/settings.h"
#include "engine/addresses.h"
#include "radio/drift.h"
#include "utils/log.h"
#include "utils/memory.h"
#include "utils/timing.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace sea::radio {

	namespace {

		// Thread: Main
		std::uint8_t(__thiscall* g_originalGetSignal)(void* stationData) = nullptr;

		// Thread: Main (Write)
		// Thread: Any (Read)
		std::atomic<float> g_reception{1.0f};

		// Updates reception from given signal, [0, 100].
		//
		// Thread: Main
		void UpdateReception(std::uint8_t signal) {
			const config::RadioSettings& settings = config::Get().radio;

			auto& staticAtOuterRadius = *reinterpret_cast<float*>(engine::kRadio_StaticAtOuterRadius);
			static const float vanillaRange = staticAtOuterRadius;
			static float appliedRange = vanillaRange;
			float weakSignalRange = vanillaRange;

			if (settings.receptionEffect && settings.weakSignalRange > 0.0f) {
				weakSignalRange = settings.weakSignalRange;
			}

			// If weak signal range changed, apply new range.
			if (weakSignalRange != appliedRange) {
				staticAtOuterRadius = weakSignalRange;
				appliedRange = weakSignalRange;
			}

			if (!settings.receptionEffect) {
				g_reception.store(1.0f, std::memory_order_relaxed);
				return;
			}

			static std::int64_t lastUpdateTime = 0;
			const std::int64_t now = timing::Now();
			const double milliseconds = timing::TicksToMilliseconds(static_cast<double>(now - lastUpdateTime));

			lastUpdateTime = now;

			// Use time since last update to continue after interruption/resume.

			const float seconds = static_cast<float>(std::min(milliseconds / 1000.0, 0.1));
			const float signalShare = std::min(signal / 100.0f, 1.0f);
			const float reception = signalShare * (1.0f - UpdateFading(signalShare, seconds));
			
			g_reception.store(reception, std::memory_order_relaxed);

			static std::int64_t lastLogTime = 0;

			if (config::Get().debug.logReception && timing::TicksToMilliseconds(static_cast<double>(now - lastLogTime)) >= 1000.0) {
				lastLogTime = now;
				SEA_LOG("[Radio] Signal %u, Reception %.2f", signal, reception);
			}
		}

		// Reads signal of Pip-Boy radio with fading applied.
		//
		// Thread: Main
		std::uint8_t __fastcall Hook_GetSignal(void* stationData) {
			const std::uint8_t signal = g_originalGetSignal(stationData);
			UpdateReception(signal);

			if (signal == 0 || !config::Get().radio.receptionEffect) {
				return signal;
			}

			// Engine derives voice and static volume from signal.
			// Fading gets applied to both voices and static crackle.
			const long fadedSignal = std::lround(GetReception() * 100.0f);
			const std::uint8_t signalStrength = static_cast<std::uint8_t>(std::clamp(fadedSignal, 1L, 100L));

			return signalStrength;
		}

	}

	// Installs hook for Pip-Boy radio reception. Returns false on failure.
	//
	// Thread: Main
	bool InstallReceptionHook() {
		if (!config::Get().radio.receptionEffect || g_originalGetSignal) {
			return true;
		}

		// Stewie's Engine Tweaks can redirect signal calls to lower signal by radiation.
		const std::uintptr_t firstCall = engine::kRadio_GetSignalCalls[0];

		if (mem::Global<std::uint8_t>(firstCall) != 0xE8) {
			return false;
		}

		const std::uintptr_t target = firstCall + 5 + mem::Global<std::int32_t>(firstCall + 1);
		g_originalGetSignal = reinterpret_cast<decltype(g_originalGetSignal)>(target);

		bool isInstalled = true;

		for (const std::uintptr_t callAddress : engine::kRadio_GetSignalCalls) {
			if (!mem::PatchCall(callAddress, target, reinterpret_cast<void*>(&Hook_GetSignal))) {
				SEA_LOG("Error: Radio signal read at %08X is call mismatch.", static_cast<unsigned>(callAddress));
				isInstalled = false;
			}
		}

		SEA_LOG("Hooks: Pip-Boy radio signal %08X -> %p", static_cast<unsigned>(target), &Hook_GetSignal);

		return isInstalled;
	}

	// Returns reception of Pip-Boy radio, [0, 1].
	//
	// Thread: Any
	float GetReception() {
		return g_reception.load(std::memory_order_relaxed);
	}

}
