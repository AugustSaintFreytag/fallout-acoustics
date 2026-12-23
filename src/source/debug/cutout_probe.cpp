#include "debug/cutout_probe.h"

#include "config/settings.h"
#include "engine/addresses.h"
#include "engine/objects.h"
#include "engine/sound_flags.h"
#include "engine/ui.h"
#include "utils/lockable.h"
#include "utils/log.h"
#include "utils/memory.h"
#include "utils/timing.h"

#include <Windows.h>

#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sea::debug {

	using mem::Field;

	namespace {

		constexpr std::uint32_t kInvalidSoundId = 0xFFFFFFFF;

		constexpr double kLostAfterMilliseconds = 3000.0;
		constexpr double kScanIntervalMilliseconds = 1000.0;
		constexpr double kWindowMilliseconds = 10000.0;

		// Number of sounds lost in one window to suspect a full cutout.
		constexpr std::uint32_t kCutoutMinimumLost = 6;
		constexpr std::uint32_t kRecoveryMinimumStarted = 5;

		constexpr std::size_t kMaxPendingRequests = 4096;
		constexpr std::size_t kMaxStartedIds = 8192;
		constexpr std::uint32_t kMaxLostLinesPerWindow = 8;
		constexpr std::uint32_t kMaxFailedLinesPerWindow = 4;
		constexpr std::size_t kNumberOfRecentStarts = 48;
		constexpr std::size_t kPathTailLength = 72;

		constexpr std::uint32_t kMaxBuckets = 0x10000;
		constexpr std::uint32_t kMaxMapItems = 8192;
		constexpr std::uint32_t kMaxListedSounds = 32;
		constexpr std::uint32_t kMaxPauseEntries = 256;

		// A play request waiting to start.
		struct PendingRequest {
			std::int64_t requestTime = 0;
			std::uint32_t delayMilliseconds = 0;
			std::uintptr_t caller = 0;  // Return address into code that requested the sound
		};

		// A sound that started recently.
		struct RecentStart {
			std::int64_t time = 0;
			std::uint32_t soundId = 0;
			std::uint32_t typeFlags = 0;
			bool played = false;
			char path[kPathTailLength] = "";
		};

		// Counters of one time window.
		struct WindowStats {
			std::uint32_t requested = 0;
			std::uint32_t invalidRequests = 0;  // Play requests on a handle with no sound id
			std::uint32_t started = 0;
			std::uint32_t failedPlays = 0;  // `Play` returned false
			std::uint32_t lost = 0;
			std::uint32_t lostLoading = 0;
			std::uint32_t lostWaiting = 0;
			std::uint32_t lostGone = 0;
			std::uint32_t cacheHits = 0;
			std::uint32_t cacheMisses = 0;
			std::uint32_t lostLinesLogged = 0;
			std::uint32_t failedLinesLogged = 0;
		};

		// A sound read from the audio manager's sound map.
		struct MapSound {
			std::uint32_t soundId = 0;
			std::uint32_t typeFlags = 0;
			std::uint32_t stateFlags = 0;
			char path[kPathTailLength] = "";
		};

		// Totals of a pass over the sound map, with suspected sounds.
		struct SoundMapCensus {
			std::uint32_t headerNumberOfItems = 0;
			std::uint32_t visited = 0;
			std::uint32_t loading = 0;
			std::uint32_t muted = 0;
			std::uint32_t stopped = 0;
			std::uint32_t listed = 0;
			bool faulted = false;
			MapSound stuck[kMaxListedSounds];
		};

		// Records of requested, started, and lost sounds.
		struct CutoutRecords {
			std::unordered_map<std::uint32_t, PendingRequest> pending;
			std::unordered_set<std::uint32_t> startedIds;
			std::unordered_map<std::uintptr_t, std::uint32_t> invalidRequestCallers;
			RecentStart recentStarts[kNumberOfRecentStarts];
			std::size_t nextRecentStart = 0;
			WindowStats window;
		};

		// Thread: Any
		Lockable<CutoutRecords> g_cutoutRecords;

		// Thread: Main
		std::int64_t g_lastScanTime = 0;
		std::int64_t g_windowStartTime = 0;
		std::int64_t g_lastCellChangeTime = 0;
		void* g_lastCell = nullptr;
		bool g_cutoutActive = false;
		bool g_keyWasDown = false;

		std::uintptr_t GetAudioManagerAddress() {
			return engine::kAudioManagerSingleton;
		}

		double MillisecondsSince(std::int64_t time, std::int64_t now) {
			return timing::TicksToMilliseconds(static_cast<double>(now - time));
		}

		// Copies the last characters of a sound's file path.
		void CopyPathTail(const char* path, char* out) {
			std::size_t length = 0;

			while (length < 0xFE && path[length]) {
				++length;
			}

			std::size_t start = 0;

			// Folder and file name are at the end of the path.
			if (length >= kPathTailLength) {
				start = length - (kPathTailLength - 1);
			}

			std::memcpy(out, path + start, length - start);
			out[length - start] = '\0';
		}

		// Reads id, flags, and path of a sound. Returns false if memory cannot be read.
		bool ReadMapSound(void* sound, std::uint32_t soundId, MapSound& out) {
			// Audio thread changes sounds while main thread reads them, so a read can fault.
			__try {
				out.soundId = soundId;
				out.typeFlags = Field<std::uint32_t>(sound, engine::kSound_TypeFlags);
				out.stateFlags = Field<std::uint32_t>(sound, engine::kSound_StateFlags);
				CopyPathTail(reinterpret_cast<const char*>(sound) + engine::kSound_FilePath, out.path);

				return true;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}

		// Reads hash size and bucket array of the sound map. Returns false if either is unusable.
		bool ReadSoundMapBuckets(std::uint32_t& hashSize, void**& buckets) {
			const std::uintptr_t map = GetAudioManagerAddress() + engine::kAudioManager_SoundMap;

			hashSize = Field<std::uint32_t>(reinterpret_cast<void*>(map), engine::kSoundMap_HashSize);
			buckets = Field<void**>(reinterpret_cast<void*>(map), engine::kSoundMap_Buckets);

			return buckets && hashSize != 0 && hashSize <= kMaxBuckets;
		}

		// Adds a sound map item to census totals and keeps it if loading or muted.
		void AddSoundToCensus(SoundMapCensus& census, void* item, void* sound) {
			const std::uint32_t stateFlags = Field<std::uint32_t>(sound, engine::kSound_StateFlags);
			const bool loading = (stateFlags & engine::kSoundState_Loading) != 0;
			const bool muted = (stateFlags & engine::kSoundState_Muted) != 0;

			census.loading += loading;
			census.muted += muted;
			census.stopped += (stateFlags & engine::kSoundState_Stopped) != 0;

			if (!(loading || muted) || census.listed >= kMaxListedSounds) {
				return;
			}

			const std::uint32_t soundId = Field<std::uint32_t>(item, engine::kSoundMapItem_Key);

			if (ReadMapSound(sound, soundId, census.stuck[census.listed])) {
				++census.listed;
			}
		}

		// Counts sounds in the sound map by state and keeps the first loading or muted ones.
		void TakeSoundMapCensus(SoundMapCensus& census) {
			// Map belongs to audio thread. A faulting read ends the pass early.
			__try {
				const std::uintptr_t map = GetAudioManagerAddress() + engine::kAudioManager_SoundMap;
				census.headerNumberOfItems = Field<std::uint32_t>(reinterpret_cast<void*>(map), engine::kSoundMap_NumberOfItems);

				std::uint32_t hashSize = 0;
				void** buckets = nullptr;

				if (!ReadSoundMapBuckets(hashSize, buckets)) {
					return;
				}

				for (std::uint32_t bucket = 0; bucket < hashSize && census.visited < kMaxMapItems; ++bucket) {
					for (void* item = buckets[bucket]; item && census.visited < kMaxMapItems; item = Field<void*>(item, engine::kSoundMapItem_Next)) {
						++census.visited;

						void* sound = Field<void*>(item, engine::kSoundMapItem_Sound);

						if (sound) {
							AddSoundToCensus(census, item, sound);
						}
					}
				}
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				census.faulted = true;
			}
		}

		// Finds a sound in the sound map by id. Returns false if sound is missing or cannot be read.
		bool FindMapSound(std::uint32_t soundId, MapSound& out) {
			__try {
				std::uint32_t hashSize = 0;
				void** buckets = nullptr;

				if (!ReadSoundMapBuckets(hashSize, buckets)) {
					return false;
				}

				std::uint32_t visited = 0;

				// Full walk, independent of how keys hash.
				for (std::uint32_t bucket = 0; bucket < hashSize; ++bucket) {
					for (void* item = buckets[bucket]; item && visited < kMaxMapItems; item = Field<void*>(item, engine::kSoundMapItem_Next)) {
						++visited;

						if (Field<std::uint32_t>(item, engine::kSoundMapItem_Key) != soundId) {
							continue;
						}

						void* sound = Field<void*>(item, engine::kSoundMapItem_Sound);

						return sound && ReadMapSound(sound, soundId, out);
					}
				}
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}

			return false;
		}

		// Gets number of pause entries in use. Returns 0 if the list cannot be read.
		std::uint32_t GetNumberOfPauseEntriesInUse(std::uint32_t& numberOfEntries) {
			__try {
				const std::uintptr_t manager = GetAudioManagerAddress();
				auto* entries = Field<std::uint8_t*>(reinterpret_cast<void*>(manager), engine::kAudioManager_PauseEntries);
				numberOfEntries = Field<std::uint32_t>(reinterpret_cast<void*>(manager), engine::kAudioManager_NumberOfPauseEntries);

				if (!entries || numberOfEntries > kMaxPauseEntries) {
					return 0;
				}

				std::uint32_t numberOfEntriesInUse = 0;

				for (std::uint32_t index = 0; index < numberOfEntries; ++index) {
					const std::uint8_t* entry = entries + index * engine::kPauseEntry_Size;

					if (*reinterpret_cast<const std::uint16_t*>(entry + engine::kPauseEntry_State) != 0) {
						++numberOfEntriesInUse;
					}
				}

				return numberOfEntriesInUse;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return 0;
			}
		}

		const char* GetPlayerCellName() {
			void* player = engine::GetPlayer();

			if (!player) {
				return "(no player)";
			}

			void* cell = engine::GetParentCell(player);

			if (!cell) {
				return "(no cell)";
			}

			return engine::GetEditorId(cell);
		}

		// Logs the state of the audio manager, optionally with a list of stuck sounds.
		void LogManagerState(const char* reason, bool withSoundList) {
			void* manager = reinterpret_cast<void*>(GetAudioManagerAddress());
			const float* volumes = &Field<float>(manager, engine::kAudioManager_Volumes);

			SoundMapCensus census;
			TakeSoundMapCensus(census);

			std::uint32_t numberOfPauseEntries = 0;
			const std::uint32_t pauseEntriesInUse = GetNumberOfPauseEntriesInUse(numberOfPauseEntries);

			const char* faultText = "";

			if (census.faulted) {
				faultText = ", read faulted";
			}

			SEA_LOG("[Cutout] State (%s) in %s: %u sounds (%u visited%s), %u loading, %u muted, %u stopped. Cache %u entries, %u bytes, enabled %u, limit %u KB. Load tasks %u. Next ID %u.", reason, GetPlayerCellName(), census.headerNumberOfItems, census.visited, faultText, census.loading, census.muted, census.stopped, Field<std::uint32_t>(manager, engine::kAudioManager_NumberOfCacheEntries), Field<std::uint32_t>(manager, engine::kAudioManager_CacheBytes), mem::Global<std::uint8_t>(engine::kAudioCacheEnabledValue), mem::Global<std::uint32_t>(engine::kAudioCacheLimitValue), Field<std::uint32_t>(manager, engine::kAudioManager_NumberOfCacheLoadTasks), Field<std::uint32_t>(manager, engine::kAudioManager_NextSoundId));

			char muteText[128] = "";
			engine::DescribeSoundFlags(Field<std::uint32_t>(manager, engine::kAudioManager_MuteMask), muteText, sizeof(muteText));

			SEA_LOG("[Cutout]   Mute mask %08X [%s], pause entries %u of %u. Volumes master %.2f foot %.2f voice %.2f effects %.2f music %.2f radio %.2f, secondary %.2f %.2f %.2f %.2f %.2f %.2f", Field<std::uint32_t>(manager, engine::kAudioManager_MuteMask), muteText, pauseEntriesInUse, numberOfPauseEntries, volumes[0], volumes[1], volumes[2], volumes[3], volumes[4], volumes[5], volumes[6], volumes[7], volumes[8], volumes[9], volumes[10], volumes[11]);

			if (!withSoundList) {
				return;
			}

			for (std::uint32_t index = 0; index < census.listed; ++index) {
				const MapSound& sound = census.stuck[index];
				char typeText[128] = "";
				engine::DescribeSoundFlags(sound.typeFlags, typeText, sizeof(typeText));

				SEA_LOG("[Cutout]   Stuck ID=%u state %08X type [%s] ...%s", sound.soundId, sound.stateFlags, typeText, sound.path);
			}
		}

		// Logs the sounds that started last, oldest first.
		//
		// Thread: Any
		void LogRecentStarts(const CutoutRecords& records, std::int64_t now) {
			SEA_LOG("[Cutout]   Last %u started sounds, oldest first:", static_cast<unsigned>(kNumberOfRecentStarts));

			for (std::size_t offset = 0; offset < kNumberOfRecentStarts; ++offset) {
				const RecentStart& start = records.recentStarts[(records.nextRecentStart + offset) % kNumberOfRecentStarts];

				if (start.time == 0) {
					continue;
				}

				char typeText[128] = "";
				engine::DescribeSoundFlags(start.typeFlags, typeText, sizeof(typeText));

				const char* playText = "FAILED";

				if (start.played) {
					playText = "played";
				}

				SEA_LOG("[Cutout]     -%.1f s ID=%u %s [%s] ...%s", MillisecondsSince(start.time, now) / 1000.0, start.soundId, playText, typeText, start.path);
			}
		}

		// Logs callers of play requests on handles without a sound id.
		//
		// Thread: Any
		void LogInvalidRequestCallers(const CutoutRecords& records) {
			for (const auto& [caller, numberOfRequests] : records.invalidRequestCallers) {
				char modulePath[MAX_PATH] = "";
				const char* moduleName = mem::ModuleNameAt(caller, modulePath, sizeof(modulePath));

				SEA_LOG("[Cutout]   Play on invalid handle from %08X (%s): %u times", static_cast<unsigned>(caller), moduleName, numberOfRequests);
			}
		}

		// Logs a lost sound and the place where the sound got stuck.
		void LogLostSound(std::uint32_t soundId, const PendingRequest& request, bool foundInSoundMap, const MapSound& sound, double ageMilliseconds) {
			char modulePath[MAX_PATH] = "";
			const char* moduleName = mem::ModuleNameAt(request.caller, modulePath, sizeof(modulePath));

			if (!foundInSoundMap) {
				SEA_LOG("[Cutout] Lost ID=%u after %.1f s, gone from the sound map. Requested from %08X (%s).", soundId, ageMilliseconds / 1000.0, static_cast<unsigned>(request.caller), moduleName);
				return;
			}

			char typeText[128] = "";
			engine::DescribeSoundFlags(sound.typeFlags, typeText, sizeof(typeText));

			const char* stuckPlace = "waiting";

			if (sound.stateFlags & engine::kSoundState_Loading) {
				stuckPlace = "still loading";
			}

			SEA_LOG("[Cutout] Lost ID=%u after %.1f s, %s, state %08X type [%s] ...%s. Requested from %08X (%s).", soundId, ageMilliseconds / 1000.0, stuckPlace, sound.stateFlags, typeText, sound.path, static_cast<unsigned>(request.caller), moduleName);
		}

		// Moves requests that waited too long out of the pending table and classifies them.
		void ScanForLostSounds(std::int64_t now) {
			struct LostSound {
				std::uint32_t soundId;
				PendingRequest request;
			};

			std::vector<LostSound> lostSounds;

			{
				auto records = g_cutoutRecords.Lock();

				for (auto entry = records->pending.begin(); entry != records->pending.end();) {
					const double ageMilliseconds = MillisecondsSince(entry->second.requestTime, now);

					if (ageMilliseconds < kLostAfterMilliseconds + entry->second.delayMilliseconds) {
						++entry;
						continue;
					}

					lostSounds.push_back({entry->first, entry->second});
					entry = records->pending.erase(entry);
				}
			}

			for (const LostSound& lost : lostSounds) {
				MapSound sound;
				const bool foundInSoundMap = FindMapSound(lost.soundId, sound);
				bool logLine = false;

				{
					auto records = g_cutoutRecords.Lock();
					++records->window.lost;

					if (!foundInSoundMap) {
						++records->window.lostGone;
					} else if (sound.stateFlags & engine::kSoundState_Loading) {
						++records->window.lostLoading;
					} else {
						++records->window.lostWaiting;
					}

					if (records->window.lostLinesLogged < kMaxLostLinesPerWindow) {
						++records->window.lostLinesLogged;
						logLine = true;
					}
				}

				if (logLine) {
					LogLostSound(lost.soundId, lost.request, foundInSoundMap, sound, MillisecondsSince(lost.request.requestTime, now));
				}
			}
		}

		// Closes the current time window and decides if a cutout started or ended.
		void CloseWindow(std::int64_t now) {
			WindowStats window;

			{
				auto records = g_cutoutRecords.Lock();
				window = records->window;
				records->window = WindowStats{};
			}

			const bool anythingWrong = window.lost > 0 || window.invalidRequests > 0 || window.failedPlays > 0;

			if (anythingWrong || g_cutoutActive) {
				SEA_LOG("[Cutout] Window %.0f s: %u requested, %u started, %u lost (%u loading, %u waiting, %u gone), %u invalid handles, %u failed plays, cache %u hits, %u misses.", kWindowMilliseconds / 1000.0, window.requested, window.started, window.lost, window.lostLoading, window.lostWaiting, window.lostGone, window.invalidRequests, window.failedPlays, window.cacheHits, window.cacheMisses);
			}

			const bool mostLost = window.lost >= kCutoutMinimumLost && window.lost * 2 >= window.requested;

			if (mostLost && !g_cutoutActive) {
				g_cutoutActive = true;

				SEA_LOG("[Cutout] AUDIO CUTOUT SUSPECTED. %.1f s since the last cell change.", MillisecondsSince(g_lastCellChangeTime, now) / 1000.0);

				LogManagerState("cutout", true);

				{
					auto records = g_cutoutRecords.Lock();
					LogRecentStarts(*records, now);
					LogInvalidRequestCallers(*records);
				}

				engine::ShowNotification("Audio cutout detected. State logged.");

				return;
			}

			if (g_cutoutActive && window.lost == 0 && window.started >= kRecoveryMinimumStarted) {
				g_cutoutActive = false;

				SEA_LOG("[Cutout] Audio recovered.");
				LogManagerState("recovered", false);
			}
		}

		// Logs the state on each change of the player's cell.
		void PollCellChange(std::int64_t now) {
			void* player = engine::GetPlayer();

			if (!player) {
				return;
			}

			void* cell = engine::GetParentCell(player);

			if (cell == g_lastCell) {
				return;
			}

			g_lastCell = cell;
			g_lastCellChangeTime = now;

			if (cell) {
				LogManagerState("cell change", false);
			}
		}

		bool GameHasFocus() {
			DWORD foregroundProcessId = 0;
			GetWindowThreadProcessId(GetForegroundWindow(), &foregroundProcessId);

			return foregroundProcessId == GetCurrentProcessId();
		}

		// Checks if the snapshot key went down on this frame.
		bool WasSnapshotKeyPressed(int scanCode) {
			// Key is a DirectInput scan code.
			const int virtualKey = static_cast<int>(MapVirtualKeyW(scanCode, MAPVK_VSC_TO_VK_EX));
			const bool keyIsDown = virtualKey != 0 && (GetAsyncKeyState(virtualKey) & 0x8000) != 0 && GameHasFocus();
			const bool pressedThisFrame = keyIsDown && !g_keyWasDown;

			g_keyWasDown = keyIsDown;

			return pressedThisFrame;
		}

	}

	// Records a play request for a sound.
	//
	// Thread: Any
	void OnCutoutPlayRequested(std::uint32_t soundId, std::uint32_t delayMilliseconds, std::uintptr_t caller) {
		const std::int64_t now = timing::Now();

		auto records = g_cutoutRecords.Lock();

		// If handle has no sound id, the engine could not create the sound. Request is counted as invalid.
		if (soundId == kInvalidSoundId) {
			++records->window.invalidRequests;
			++records->invalidRequestCallers[caller];

			return;
		}

		// If sound is already pending or started, a repeated play request is not counted again.
		if (records->pending.count(soundId) || records->startedIds.count(soundId)) {
			return;
		}

		// If pending table is full, all pending requests are dropped to keep memory bounded.
		if (records->pending.size() >= kMaxPendingRequests) {
			records->pending.clear();
		}

		++records->window.requested;
		records->pending[soundId] = PendingRequest{now, delayMilliseconds, caller};
	}

	// Removes the pending request of a started sound and records the start.
	//
	// Thread: Audio
	void OnCutoutSoundStarted(void* sound, bool played) {
		if (!config::Get().debug.probeAudioCutout) {
			return;
		}

		const std::int64_t now = timing::Now();
		const std::uint32_t soundId = Field<std::uint32_t>(sound, engine::kSound_ID);
		const std::uint32_t typeFlags = Field<std::uint32_t>(sound, engine::kSound_TypeFlags);
		bool logFailure = false;

		RecentStart start;

		start.time = now;
		start.soundId = soundId;
		start.typeFlags = typeFlags;
		start.played = played;

		CopyPathTail(reinterpret_cast<const char*>(sound) + engine::kSound_FilePath, start.path);

		{
			auto records = g_cutoutRecords.Lock();

			records->pending.erase(soundId);
			++records->window.started;

			if (records->startedIds.size() >= kMaxStartedIds) {
				records->startedIds.clear();
			}

			records->startedIds.insert(soundId);

			records->recentStarts[records->nextRecentStart] = start;
			records->nextRecentStart = (records->nextRecentStart + 1) % kNumberOfRecentStarts;

			if (!played) {
				++records->window.failedPlays;

				if (records->window.failedLinesLogged < kMaxFailedLinesPerWindow) {
					++records->window.failedLinesLogged;
					logFailure = true;
				}
			}
		}

		if (logFailure) {
			char typeText[128] = "";
			engine::DescribeSoundFlags(typeFlags, typeText, sizeof(typeText));

			SEA_LOG("[Cutout] Play failed ID=%u state %08X type [%s] buffer %p ...%s", soundId, Field<std::uint32_t>(sound, engine::kSound_StateFlags), typeText, Field<void*>(sound, engine::kWin32Sound_Buffer), start.path);
		}
	}

	// Counts audio cache hits and misses.
	//
	// Thread: Audio
	void OnCacheLookup(std::uint32_t /*typeFlags*/, bool hit) {
		auto records = g_cutoutRecords.Lock();

		if (hit) {
			++records->window.cacheHits;
		} else {
			// If cache missed, sound waits for a load task before it can start.
			++records->window.cacheMisses;
		}
	}

	// Polls audio cutout probe.
	//
	// Thread: Main
	void PollAudioCutoutProbe() {
		const config::DebugSettings& settings = config::Get().debug;

		if (!settings.probeAudioCutout) {
			return;
		}

		const std::int64_t now = timing::Now();

		if (g_windowStartTime == 0) {
			g_windowStartTime = now;
			g_lastScanTime = now;
			g_lastCellChangeTime = now;
		}

		PollCellChange(now);

		if (settings.audioCutoutKey && WasSnapshotKeyPressed(settings.audioCutoutKey)) {
			LogAudioCutoutSnapshot("key");
			engine::ShowNotification("Audio state logged.");
		}

		if (MillisecondsSince(g_lastScanTime, now) >= kScanIntervalMilliseconds) {
			g_lastScanTime = now;
			ScanForLostSounds(now);
		}

		if (MillisecondsSince(g_windowStartTime, now) >= kWindowMilliseconds) {
			g_windowStartTime = now;
			CloseWindow(now);
		}
	}

	// Logs a snapshot of audio cutout probe state.
	//
	// Thread: Main
	void LogAudioCutoutSnapshot(const char* reason) {
		const std::int64_t now = timing::Now();

		LogManagerState(reason, true);

		auto records = g_cutoutRecords.Lock();

		SEA_LOG("[Cutout]   Window so far: %u requested, %u started, %u lost, %u pending, %u invalid handles, %u failed plays, cache %u hits, %u misses.", records->window.requested, records->window.started, records->window.lost, static_cast<unsigned>(records->pending.size()), records->window.invalidRequests, records->window.failedPlays, records->window.cacheHits, records->window.cacheMisses);

		LogRecentStarts(*records, now);
		LogInvalidRequestCallers(*records);
	}

	// Resets audio cutout probe state.
	//
	// Thread: Main
	void ResetAudioCutoutProbe() {
		if (!config::Get().debug.probeAudioCutout) {
			return;
		}

		// Sounds of pending requests died with the old game state.
		{
			auto records = g_cutoutRecords.Lock();
			records->pending.clear();
			records->startedIds.clear();
		}

		LogManagerState("game loaded", false);
	}

}
