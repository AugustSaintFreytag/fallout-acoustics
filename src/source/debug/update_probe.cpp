#include "debug/update_probe.h"

#include "config/settings.h"
#include "engine/addresses.h"
#include "engine/objects.h"
#include "engine/sound_flags.h"
#include "utils/lockable.h"
#include "utils/log.h"
#include "utils/memory.h"
#include "utils/threads.h"
#include "utils/timing.h"
#include "utils/vector3.h"

#include <Windows.h>

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace sea::debug {

	using mem::Field;

	namespace {

		constexpr double kSummaryIntervalMs = 5000.0;
		constexpr std::size_t kMaxTrackedSounds = 1024;
		constexpr std::size_t kSamplesPerSummary = 3;

		struct IntervalStats {
			std::uint32_t count = 0;
			double totalMs = 0.0;
			double maxMs = 0.0;
		};

		// Records of sound updates per thread and per sound.
		struct UpdateRecords {
			std::int64_t summaryStartTime = 0;
			std::uint32_t numberOfCalls = 0;
			std::unordered_map<std::uint32_t, std::uint32_t> callsPerThread;
			std::unordered_map<std::uint32_t, std::int64_t> lastUpdateTime;  // Sound ID -> time
			std::unordered_set<std::uint32_t> soundsInSummary;
			IntervalStats intervals;
			std::size_t numberOfSamplesLogged = 0;
		};

		// Thread: Any
		Lockable<UpdateRecords> g_updateRecords;

		const char* ThreadName(std::uint32_t threadId) {
			if (threadId == threads::AudioThreadId()) {
				return "audio";
			}

			if (threadId == threads::MainThreadId()) {
				return "main";
			}

			return "other";
		}

		// Logs a sound's emitter position next to the player position.
		void LogSample(void* sound, std::uint32_t soundId, std::uint32_t flags) {
			const Vector3 emitter = Field<Vector3>(sound, engine::kWin32Sound_EmitterPosition);
			const Vector3 player = engine::GetPosition(engine::GetPlayer());

			char flagText[160];
			engine::DescribeSoundFlags(flags, flagText, sizeof(flagText));

			SEA_LOG("[Update]   Sample ID=%u [%s] Emitter (%.1f, %.1f, %.1f), player (%.1f, %.1f, %.1f), distance %.1f, "
					"Path=\"%.120s\"",
				soundId, flagText, emitter.x, emitter.y, emitter.z, player.x, player.y, player.z, Distance(emitter, player),
				&Field<char>(sound, engine::kSound_FilePath));
		}

		void LogSummary(const UpdateRecords& records, double elapsedMs) {
			double averageIntervalMs = 0.0;

			if (records.intervals.count > 0) {
				averageIntervalMs = records.intervals.totalMs / records.intervals.count;
			}

			SEA_LOG("[Update] %.1f s: %u calls for %zu sounds, interval per sound avg %.1f ms, max %.1f ms", elapsedMs / 1000.0,
				records.numberOfCalls, records.soundsInSummary.size(), averageIntervalMs, records.intervals.maxMs);

			for (const auto& [threadId, count] : records.callsPerThread) {
				SEA_LOG("[Update]   Thread %u (%s): %u calls", threadId, ThreadName(threadId), count);
			}
		}

		void ResetSummary(UpdateRecords& records, std::int64_t now) {
			records.summaryStartTime = now;
			records.numberOfCalls = 0;
			records.callsPerThread.clear();
			records.soundsInSummary.clear();
			records.intervals = {};
			records.numberOfSamplesLogged = 0;
		}

	}

	// Counts calls per thread and update intervals per sound. Logs a few 3D emitter positions.
	// Logs a summary every 5 seconds. Called from `BSWin32GameSound::Update`.
	//
	// Thread: Any
	void OnSoundUpdate(void* sound) {
		if (!config::Get().debug.probeSoundUpdate) {
			return;
		}

		const std::uint32_t soundId = Field<std::uint32_t>(sound, engine::kSound_ID);
		const std::uint32_t flags = Field<std::uint32_t>(sound, engine::kSound_TypeFlags);
		const std::int64_t now = timing::Now();

		auto records = g_updateRecords.Lock();

		if (records->summaryStartTime == 0) {
			ResetSummary(*records, now);
		}

		++records->numberOfCalls;
		++records->callsPerThread[GetCurrentThreadId()];

		const bool firstUpdateInPeriod = records->soundsInSummary.insert(soundId).second;

		// Sample the first 3D sounds of each summary period.
		if (firstUpdateInPeriod && (flags & engine::kSound_3D) && records->numberOfSamplesLogged < kSamplesPerSummary) {
			LogSample(sound, soundId, flags);
			++records->numberOfSamplesLogged;
		}

		if (records->lastUpdateTime.size() >= kMaxTrackedSounds) {
			records->lastUpdateTime.clear();
		}

		const auto previous = records->lastUpdateTime.find(soundId);

		if (previous != records->lastUpdateTime.end()) {
			const double intervalMs = timing::TicksToMilliseconds(static_cast<double>(now - previous->second));

			++records->intervals.count;
			records->intervals.totalMs += intervalMs;
			records->intervals.maxMs = std::max(records->intervals.maxMs, intervalMs);
		}

		records->lastUpdateTime[soundId] = now;

		const double elapsedMs = timing::TicksToMilliseconds(static_cast<double>(now - records->summaryStartTime));

		if (elapsedMs < kSummaryIntervalMs) {
			return;
		}

		LogSummary(*records, elapsedMs);
		ResetSummary(*records, now);
	}

}
