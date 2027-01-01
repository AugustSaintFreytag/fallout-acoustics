#include "occlusion/apply.h"

#include "audio/directsound.h"
#include "audio/eax.h"
#include "audio/eax_property.h"
#include "config/settings.h"
#include "effects/underwater.h"
#include "engine/addresses.h"
#include "engine/sound_flags.h"
#include "occlusion/occlusion.h"
#include "occlusion/registry.h"
#include "utils/memory.h"
#include "utils/threads.h"
#include "utils/timing.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <unordered_map>

namespace sea::occlusion {

	using mem::Field;

	namespace {

		constexpr std::size_t kMaxTrackedSounds = 1024;

		// Height above actor feet where voices are probed.
		constexpr float kVoiceHeight = 110;

		// Minimum change of occlusion for a new set.
		constexpr long kMinStepMillibels = 50;

		// Minimum time between two occlusion sets.
		constexpr double kMinSetIntervalMilliseconds = 8.0;

		// Height above actor feet where the engine plays voices.
		// Reference at `0xADECF3` (audio manager follow update) and `0x8A2933` (`Actor::VoiceSoundFunction`).
		constexpr float kEngineVoiceHeight = 200.0f;  // Game units

		struct SoundState {
			float currentMillibels = 0.0f;
			long appliedMillibels = 0;
			bool applied = false;
			bool hasTarget = false;  // False until the main thread's first result
			std::int64_t lastStepTime = 0;
			std::int64_t lastSetTime = 0;
		};

		// Thread: Audio
		std::unordered_map<std::uint32_t, SoundState> g_states;

		// Sets EAX occlusion on the buffer of a sound. Returns true on success.
		bool SetOcclusion(void* sound, long occlusionMillibels) {
			const std::uint32_t buffer = Field<std::uint32_t>(sound, engine::kWin32Sound_Buffer);

			if (!audio::IsDSoundObject(buffer)) {
				return false;
			}

			IKsPropertySet* propertySet = nullptr;
			const HRESULT result = reinterpret_cast<IUnknown*>(buffer)->QueryInterface(IID_IKsPropertySet, reinterpret_cast<void**>(&propertySet));

			if (FAILED(result) || !propertySet) {
				return false;
			}

			const config::OcclusionSettings& settings = config::Get().occlusion;
			const eax::OcclusionProperties occlusion{occlusionMillibels, settings.lfRatio, settings.roomRatio, eax::kDefaultOcclusionDirectRatio};

			const bool applied = eax::SetProperty(propertySet, eax::kSource, eax::kSource_OcclusionParameters, &occlusion, sizeof(occlusion), "occlusion");

			propertySet->Release();

			return applied;
		}

		// Returns the share of the remaining distance to the target to cover in the elapsed time.
		float SmoothingFactor(bool attack, float elapsedSeconds) {
			const config::OcclusionSettings& settings = config::Get().occlusion;
			float seconds = settings.releaseTime;

			if (attack) {
				seconds = settings.attackTime;
			}

			if (seconds <= 0.0f) {
				return 1.0f;
			}

			// Three time constants leave e^-3 (around 5%) of the distance.
			const float timeConstant = seconds / 3.0f;
			const float smoothingFactor = 1.0f - std::exp(-elapsedSeconds / timeConstant);

			return smoothingFactor;
		}

		// Reads the occlusion target of a sound, or 0 while bypassed.
		// Returns false if the sound has no target yet.
		bool ReadTarget(std::uint32_t soundId, long& targetMillibels) {
			std::int32_t registryTarget = 0;

			if (!GetTarget(soundId, registryTarget)) {
				return false;
			}

			targetMillibels = registryTarget;

			if (IsBypassed() || effects::IsUnderwaterMufflingActive()) {
				targetMillibels = 0;
			}

			return true;
		}

		// Returns the position where occlusion is probed for the given sound.
		Vector3 ProbePosition(void* sound) {
			Vector3 position = Field<Vector3>(sound, engine::kWin32Sound_EmitterPosition);
			const std::uint32_t typeFlags = Field<std::uint32_t>(sound, engine::kSound_TypeFlags);

			if (typeFlags & engine::kSound_Voice) {
				// The engine plays voices well above the head, where probes would clip into ceilings in interiors.
				position.z += kVoiceHeight - kEngineVoiceHeight;
			}

			return position;
		}

		// Publishes a sound and moves the occlusion one step toward the target.
		void StepOcclusion(void* sound, bool isPlay) {
			const std::uint32_t soundId = Field<std::uint32_t>(sound, engine::kSound_ID);
			const Vector3 position = ProbePosition(sound);
			const char* path = &Field<char>(sound, engine::kSound_FilePath);
			const float maxDistance = Field<float>(sound, engine::kSound_MaxAttenuationDistance);

			PublishSound(soundId, position, maxDistance, path);

			// States of ended sounds stay in the table, so the table is cleared when full.
			if (g_states.size() >= kMaxTrackedSounds) {
				g_states.clear();
			}

			SoundState& state = g_states[soundId];
			const std::int64_t now = timing::Now();

			long targetMillibels = 0;
			const bool knownTarget = ReadTarget(soundId, targetMillibels);

			if (knownTarget && !state.hasTarget) {
				// The first result applies at once. A ramp from 0 would let the first part of the sound through.
				state.hasTarget = true;
				state.currentMillibels = static_cast<float>(targetMillibels);
			} else if (knownTarget && state.lastStepTime != 0) {
				const float seconds = static_cast<float>(timing::TicksToMilliseconds(static_cast<double>(now - state.lastStepTime)) / 1000.0);
				const bool attack = targetMillibels < state.currentMillibels;
				const float difference = static_cast<float>(targetMillibels) - state.currentMillibels;

				state.currentMillibels += difference * SmoothingFactor(attack, seconds);
			}

			state.lastStepTime = now;

			const long desiredMillibels = std::lround(state.currentMillibels);

			// If sound starts to play, occlusion is always set, as a reused buffer can hold an old value.
			if (!isPlay && state.applied && desiredMillibels == state.appliedMillibels) {
				return;
			}

			const bool reachedTarget = desiredMillibels == targetMillibels;
			const double millisecondsSinceSet = timing::TicksToMilliseconds(static_cast<double>(now - state.lastSetTime));
			// Small steps are held back to limit EAX commits during a ramp.
			const bool bigEnough = std::labs(desiredMillibels - state.appliedMillibels) >= kMinStepMillibels && millisecondsSinceSet >= kMinSetIntervalMilliseconds;

			if (!isPlay && state.applied && !reachedTarget && !bigEnough) {
				return;
			}

			if (SetOcclusion(sound, desiredMillibels)) {
				state.applied = true;
				state.appliedMillibels = desiredMillibels;
				state.lastSetTime = now;
			}
		}

	}

	// Checks if the given sound has a 3D position.
	bool HasPosition(void* sound) {
		// Script sounds may have a 3D flag on a 2D buffer but no position.
		return Field<std::uint32_t>(sound, engine::kWin32Sound_Buffer3D) != 0;
	}

	// Publishes a new 3D sound and sets the current occlusion.
	//
	// Thread: Audio
	void OnSoundPlay(void* sound) {
		if (!config::Get().occlusion.enabled || !HasPosition(sound)) {
			return;
		}

		StepOcclusion(sound, true);
	}

	// Updates position and occlusion of a playing 3D sound.
	//
	// Thread: Audio
	void OnSoundUpdate(void* sound) {
		if (!config::Get().occlusion.enabled || !threads::IsAudioThread() || !HasPosition(sound)) {
			return;
		}

		StepOcclusion(sound, false);
	}

}
