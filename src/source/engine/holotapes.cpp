#include "engine/holotapes.h"

#include "engine/addresses.h"
#include "utils/lockable.h"
#include "utils/log.h"
#include "utils/memory.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sea::engine {

	using mem::Field;

	namespace {

		constexpr std::uint32_t kInvalidSoundId = 0xFFFFFFFF;

		// Limits the list walk in case the list is broken.
		constexpr std::size_t kMaxHolotapeSounds = 256;

		// Sound ids in the holotape queue of the Pip-Boy.
		//
		// Thread: Main (Write)
		// Thread: Audio (Read)
		Lockable<std::vector<std::uint32_t>> g_soundIds;

		// Thread: Main
		std::vector<std::uint32_t> g_lastSoundIds;

		// Returns the sound ids of all lines in the holotape queue, in play order.
		std::vector<std::uint32_t> ReadHolotapeSoundIds(void* mapMenu) {
			std::vector<std::uint32_t> soundIds;
			void* node = &Field<std::uint8_t>(mapMenu, kMapMenu_HolotapeSounds);

			while (node && soundIds.size() < kMaxHolotapeSounds) {
				const std::uint32_t soundId = Field<std::uint32_t>(node, kSoundHandle_ID);

				if (soundId != kInvalidSoundId) {
					soundIds.push_back(soundId);
				}

				node = Field<void*>(node, kSoundHandleNode_Next);
			}

			return soundIds;
		}

	}

	// Returns the Pip-Boy map menu, or null if it does not exist.
	//
	// Thread: Main
	void* GetMapMenu() {
		return mem::Global<void*>(kMapMenuSingleton);
	}

	// Updates the sound ids of the holotape queue of the Pip-Boy.
	//
	// Thread: Main
	void UpdateHolotapeSounds() {
		std::vector<std::uint32_t> soundIds;
		void* mapMenu = GetMapMenu();

		// The engine fills the queue before the first line plays, so sound ids are ready before the first `Play`.
		if (mapMenu) {
			soundIds = ReadHolotapeSoundIds(mapMenu);
		}

		if (soundIds == g_lastSoundIds) {
			return;
		}

		g_lastSoundIds = soundIds;

		if (!soundIds.empty()) {
			SEA_LOG("[Holotape] Queue has %zu sound(s), first ID %u.", soundIds.size(), soundIds.front());
		}

		auto queuedSoundIds = g_soundIds.Lock();
		*queuedSoundIds = std::move(soundIds);
	}

	// Checks if the given sound is a line of the playing holotape.
	//
	// Thread: Any
	bool IsHolotapeSound(void* gameSound) {
		const std::uint32_t soundId = Field<std::uint32_t>(gameSound, kSound_ID);

		auto queuedSoundIds = g_soundIds.Lock();

		return std::find(queuedSoundIds->begin(), queuedSoundIds->end(), soundId) != queuedSoundIds->end();
	}

}
