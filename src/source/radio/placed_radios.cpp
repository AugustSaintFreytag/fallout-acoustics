#include "radio/placed_radios.h"

#include "config/settings.h"
#include "engine/addresses.h"
#include "utils/lockable.h"
#include "utils/log.h"
#include "utils/memory.h"
#include "utils/timing.h"

#include <algorithm>
#include <unordered_map>

namespace sea::radio {

	using mem::Field;

	namespace {

		// Thread: Main
		void(__cdecl* g_originalUpdateStation)(void* station) = nullptr;

		// Sounds of placed radios by sound id.
		//
		// Thread: Main (Read, Write)
		// Thread: Audio (Read)
		Lockable<std::unordered_map<std::uint32_t, PlacedRadioSound>> g_placedRadioSounds;

		// Applies station signal to volume of the active broadcast on the given receiver.
		//
		// Thread: Main
		void ApplySignalToBroadcastVolume(void* receiver, std::uint8_t signal) {
			const auto setVolume = reinterpret_cast<bool(__thiscall*)(void* soundHandle, float volume)>(engine::kSoundHandle_SetVolume);
			const float volume = std::min(signal / 100.0f, 1.0f);
			
			setVolume(&Field<std::uint32_t>(receiver, engine::kReceiver_BroadcastHandle), volume);
		}

		float GetReceptionFromSignal(std::uint8_t signal) {
			if (!config::Get().radio.receptionEffect) {
				return 1.0;
			}

			return std::min(signal / 100.0f, 1.0f);
		}

		// Publishes sounds of all placed radios that receive the given station.
		//
		// Thread: Main
		void PublishPlacedRadioSounds(void* station) {
			constexpr std::uint32_t invalidSoundId = 0xFFFFFFFF;
			constexpr double expiryTime = 2000.0;  // ms

			const std::uint8_t signal = Field<std::uint8_t>(station, engine::kStation_Signal);
			const std::int64_t now = timing::Now();

			float reception = GetReceptionFromSignal(signal);

			for (void* node = &Field<std::uint8_t>(station, engine::kStation_Receivers); node; node = Field<void*>(node, engine::kListNode_Next)) {
				void* receiver = Field<void*>(node, engine::kListNode_Data);

				if (!receiver || !Field<std::uint8_t>(receiver, engine::kReceiver_IsActive)) {
					continue;
				}

				const std::uint32_t broadcastId = Field<std::uint32_t>(receiver, engine::kReceiver_BroadcastHandle);
				const std::uint32_t staticId = Field<std::uint32_t>(receiver, engine::kReceiver_StaticHandle);
				const std::optional<PlacedRadioSound> previousSound = GetPlacedRadioSound(broadcastId);

				// Apply signal to broadcast volume on receiver.
				// Engine only sets volume when a song or voice starts.
				if (previousSound && previousSound->reception != reception) {
					ApplySignalToBroadcastVolume(receiver, signal);
				}

				if (config::Get().debug.logReception && broadcastId != invalidSoundId && (!previousSound || previousSound->reception != reception)) {
					SEA_LOG("[Radio] Placed Radio Sound %u: Signal %u, Reception %.2f", broadcastId, signal, reception);
				}

				auto placedRadioSounds = g_placedRadioSounds.Lock();

				if (broadcastId != invalidSoundId) {
					placedRadioSounds->insert_or_assign(broadcastId, PlacedRadioSound{reception, false, now});
				}

				if (staticId != invalidSoundId) {
					placedRadioSounds->insert_or_assign(staticId, PlacedRadioSound{reception, true, now});
				}

				std::erase_if(*placedRadioSounds, [&](const auto& entry) {
					return timing::TicksToMilliseconds(static_cast<double>(now - entry.second.lastPublished)) > expiryTime;
				});
			}
		}

		// Updates a station and publishes sounds of its placed radios.
		//
		// Thread: Main
		void __cdecl Hook_UpdateStation(void* station) {
			g_originalUpdateStation(station);

			// Songs and static that start in this update should have their sound handles by now.
			
			if (station) {
				PublishPlacedRadioSounds(station);
			}
		}

	}

	// Installs hook for reception of placed radios.
	//
	// Thread: Main
	bool InstallPlacedRadioHook() {
		if (!config::Get().radio.receptionEffect || g_originalUpdateStation) {
			return true;
		}

		constexpr std::uintptr_t callAddress = engine::kRadio_UpdateStationCall;

		if (mem::Global<std::uint8_t>(callAddress) != 0xE8) {
			return false;
		}

		// Another plugin can redirect the call, so the current target is kept as original.
		const std::uintptr_t target = callAddress + 5 + mem::Global<std::int32_t>(callAddress + 1);
		g_originalUpdateStation = reinterpret_cast<decltype(g_originalUpdateStation)>(target);

		if (!mem::PatchCall(callAddress, target, reinterpret_cast<void*>(&Hook_UpdateStation))) {
			g_originalUpdateStation = nullptr;

			return false;
		}

		SEA_LOG("Hooks: Radio station update %08X -> %p", static_cast<unsigned>(target), &Hook_UpdateStation);

		return true;
	}

	// Returns the placed radio sound for the given sound id.
	//
	// Thread: Any
	std::optional<PlacedRadioSound> GetPlacedRadioSound(std::uint32_t soundId) {
		auto placedRadioSounds = g_placedRadioSounds.Lock();
		const auto entry = placedRadioSounds->find(soundId);

		if (entry == placedRadioSounds->end()) {
			return std::nullopt;
		}

		return entry->second;
	}

}
