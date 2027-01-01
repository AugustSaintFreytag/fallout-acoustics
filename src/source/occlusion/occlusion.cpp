#include "occlusion/occlusion.h"

#include "config/settings.h"
#include "debug/beeper.h"
#include "effects/underwater.h"
#include "engine/objects.h"
#include "engine/scene.h"
#include "occlusion/description.h"
#include "occlusion/probe.h"
#include "occlusion/registry.h"
#include "occlusion/statistics.h"
#include "reverb/listener.h"
#include "utils/log.h"
#include "utils/timing.h"
#include "utils/vector3.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sea::occlusion {

	namespace {

		// Minimum distance of occluded sounds from listener and player. Game units.
		constexpr float kMinDistance = 64.0f;

		struct ProbeState {
			std::int64_t lastProbeTime = 0;  // 0 = never probed
			std::int32_t targetMillibels = 0;
			std::uint32_t emitterFormId = 0;  // Emitter found on the last probe, 0 if none
		};

		// Thread: Main (Read, Write)
		// Thread: Audio (Read)
		std::atomic<bool> g_bypass{false};

		// Thread: Main
		std::unordered_map<std::uint32_t, ProbeState> g_probeStates;

		// Returns the occlusion target in mB for a sum of layer weights.
		std::int32_t TargetForWeight(float weight) {
			const config::OcclusionSettings& settings = config::Get().occlusion;
			const float levelDecibels = std::min(settings.wallLevel * weight, settings.maxOcclusion);

			return -static_cast<std::int32_t>(std::lround(levelDecibels * 100.0f));
		}

		void LogTarget(const LiveSound& sound, std::int32_t previousMillibels, std::int32_t targetMillibels, const ProbeResult& result, float distance) {
			if (!config::Get().debug.logOcclusion || previousMillibels == targetMillibels) {
				return;
			}

			SEA_LOG("[Occlusion] Sound #%u, emitter: %s, occlusion: %s, casts: %d, distance: %.0fu (path: \"%.120s\")", sound.soundId, DescriptionForEmitter(result.emitter).c_str(), DescriptionForOcclusion(result).c_str(), result.casts, distance, GetPath(sound.soundId).c_str());
		}

		// Checks if a sound is past the max attenuation distance.
		bool IsInaudible(const LiveSound& sound, float distance) {
			// The engine can still play a sound past the max attenuation distance.
			return sound.maxDistance > 0.0f && distance > sound.maxDistance;
		}

		// Checks if a sound is in range for an occlusion probe.
		bool IsInProbeRange(const LiveSound& sound, const Vector3& listener, const Vector3& player) {
			const float distance = Distance(listener, sound.position);

			// In 3rd person, the camera is the listener, but sounds of the player play at the player.
			const bool isTooClose = distance < kMinDistance || Distance(player, sound.position) < kMinDistance;
			const bool isTooFar = distance > config::Get().occlusion.maxDistance || IsInaudible(sound, distance);

			return !isTooClose && !isTooFar;
		}

		// Checks if an audible sound is too far from the listener for an occlusion probe.
		bool IsBeyondProbeDistance(const LiveSound& sound, const Vector3& listener) {
			const float distance = Distance(listener, sound.position);

			return distance > config::Get().occlusion.maxDistance && !IsInaudible(sound, distance);
		}

		// Returns the layer weight for sounds beyond the probe distance.
		float WeightBeyondProbeDistance() {
			// If listener is in an exterior, distant sounds get one wall layer.
			if (reverb::IsListenerInExterior()) {
				return 1.0f;
			}

			// In interiors, distant sounds get the max occlusion.
			return std::numeric_limits<float>::max();
		}

		// Removes probe states of sounds that ended.
		void PruneStates(const std::vector<LiveSound>& sounds) {
			std::unordered_set<std::uint32_t> liveIds;
			liveIds.reserve(sounds.size());

			for (const LiveSound& sound : sounds) {
				liveIds.insert(sound.soundId);
			}

			for (auto state = g_probeStates.begin(); state != g_probeStates.end();) {
				if (liveIds.count(state->first) == 0) {
					state = g_probeStates.erase(state);
				} else {
					++state;
				}
			}
		}

	}

	// Probes live 3D sounds and updates occlusion targets.
	//
	// Thread: Main
	void UpdateOcclusion() {
		const config::OcclusionSettings& settings = config::Get().occlusion;

		// If listener is under water, underwater muffling replaces occlusion, so no rays are cast.
		if (!settings.enabled || effects::IsUnderwaterMufflingActive()) {
			return;
		}

		Vector3 listener;
		Vector3 forward;

		if (!engine::GetCameraTransform(listener, forward)) {
			return;
		}

		const Vector3 player = engine::GetPosition(engine::GetPlayer());
		std::vector<LiveSound> sounds = CollectSounds();

		PruneStates(sounds);

		// Never probed first, then the oldest probes.
		std::sort(sounds.begin(), sounds.end(), [](const LiveSound& left, const LiveSound& right) {
			return g_probeStates[left.soundId].lastProbeTime < g_probeStates[right.soundId].lastProbeTime;
		});

		const std::int64_t timeNow = timing::Now();
		const double refreshTimeInterval = settings.refreshInterval * 1000.0;

		int rayBudgetRemaining = settings.rayBudget;

		FrameStatistics frame;
		frame.numberOfLiveSounds = static_cast<int>(sounds.size());

		for (const LiveSound& sound : sounds) {
			if (IsInProbeRange(sound, listener, player)) {
				frame.numberOfSoundsInRange += 1;
			}
		}

		for (const LiveSound& sound : sounds) {
			ProbeState& state = g_probeStates[sound.soundId];

			if (state.lastProbeTime != 0 && timing::TicksToMilliseconds(static_cast<double>(timeNow - state.lastProbeTime)) < refreshTimeInterval) {
				// Sorted by probe time, later sounds are more recent.
				break;
			}

			const float distance = Distance(listener, sound.position);

			ProbeResult result;

			if (IsInProbeRange(sound, listener, player)) {
				if (rayBudgetRemaining < kMaxCastsPerProbe) {
					frame.isBudgetDepleted = true;
					break;
				}

				void* knownEmitter = engine::LookupReference(state.emitterFormId);

				result = ProbeOcclusion(listener, sound.position, knownEmitter);
				rayBudgetRemaining -= result.casts;
				state.emitterFormId = engine::GetFormId(result.emitter);

				frame.numberOfProbes += 1;
				frame.numberOfCasts += result.casts;
			} else if (IsBeyondProbeDistance(sound, listener)) {
				result.weight = WeightBeyondProbeDistance();
			}

			const std::int32_t targetMillibels = TargetForWeight(result.weight);
			const std::int32_t previousMillibels = state.targetMillibels;

			state.lastProbeTime = timeNow;
			state.targetMillibels = targetMillibels;

			SetTarget(sound.soundId, targetMillibels);
			LogTarget(sound, previousMillibels, targetMillibels, result, distance);

			debug::UpdateBeeper(sound.position, targetMillibels);
		}

		RecordFrame(frame);
	}

	// Toggles the occlusion bypass. Returns true if occlusion is active after the toggle.
	//
	// Thread: Main
	bool ToggleBypass() {
		const bool bypass = !g_bypass.load();
		g_bypass.store(bypass);

		if (bypass) {
			SEA_LOG("[Occlusion] Bypass is on.");
		} else {
			SEA_LOG("[Occlusion] Bypass is off.");
		}

		return !bypass;
	}

	// Thread: Any
	bool IsBypassed() {
		return g_bypass.load(std::memory_order_relaxed);
	}

}
