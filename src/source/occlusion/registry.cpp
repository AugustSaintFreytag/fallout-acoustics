#include "occlusion/registry.h"

#include "utils/lockable.h"
#include "utils/timing.h"

#include <unordered_map>

namespace sea::occlusion {

	namespace {

		constexpr double kExpiryMilliseconds = 2000.0;

		struct Entry {
			Vector3 position;
			float maxDistance = 0.0f;
			std::int64_t lastPublished = 0;
			std::int32_t targetMillibels = 0;
			bool hasTarget = false;
			std::string path;
		};

		// Live 3D sounds shared between audio thread and main thread.
		// Audio thread publishes positions and reads targets. Main thread reads positions and sets targets.
		// Main thread never touches sound objects. Audio thread never touches Havok.
		//
		// Thread: Any
		Lockable<std::unordered_map<std::uint32_t, Entry>> g_sounds;

	}

	// Adds or updates a live sound.
	//
	// Thread: Audio
	void PublishSound(std::uint32_t soundId, const Vector3& position, float maxDistance, const char* path) {
		const std::int64_t now = timing::Now();

		auto liveSounds = g_sounds.Lock();

		const auto [entry, inserted] = liveSounds->try_emplace(soundId);

		// Path of a sound never changes, so path is only copied for a new sound.
		if (inserted && path) {
			entry->second.path = path;
		}

		entry->second.position = position;
		entry->second.maxDistance = maxDistance;
		entry->second.lastPublished = now;
	}

	// Reads the occlusion target of a sound. Returns false if the sound has no target yet.
	//
	// Thread: Audio
	bool GetTarget(std::uint32_t soundId, std::int32_t& occlusionMillibels) {
		auto liveSounds = g_sounds.Lock();

		const auto entry = liveSounds->find(soundId);

		if (entry == liveSounds->end() || !entry->second.hasTarget) {
			return false;
		}

		occlusionMillibels = entry->second.targetMillibels;

		return true;
	}

	// Returns all live sounds and removes expired sounds.
	//
	// Thread: Main
	std::vector<LiveSound> CollectSounds() {
		const std::int64_t now = timing::Now();
		std::vector<LiveSound> sounds;

		auto liveSounds = g_sounds.Lock();

		sounds.reserve(liveSounds->size());

		for (auto entry = liveSounds->begin(); entry != liveSounds->end();) {
			const double ageMilliseconds = timing::TicksToMilliseconds(static_cast<double>(now - entry->second.lastPublished));

			if (ageMilliseconds > kExpiryMilliseconds) {
				entry = liveSounds->erase(entry);
				continue;
			}

			sounds.push_back({entry->first, entry->second.position, entry->second.maxDistance});
			++entry;
		}

		return sounds;
	}

	// Sets the occlusion target of a live sound in mB (≤ 0).
	//
	// Thread: Main
	void SetTarget(std::uint32_t soundId, std::int32_t occlusionMillibels) {
		auto liveSounds = g_sounds.Lock();

		const auto entry = liveSounds->find(soundId);

		if (entry == liveSounds->end()) {
			return;
		}

		entry->second.targetMillibels = occlusionMillibels;
		entry->second.hasTarget = true;
	}

	// Returns the file path of a sound, or an empty string for unknown sounds.
	//
	// Thread: Main
	std::string GetPath(std::uint32_t soundId) {
		auto liveSounds = g_sounds.Lock();

		const auto entry = liveSounds->find(soundId);

		if (entry == liveSounds->end()) {
			return {};
		}

		return entry->second.path;
	}

}
