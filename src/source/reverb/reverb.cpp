#include "reverb/reverb.h"

#include "audio/directsound.h"
#include "audio/eax.h"
#include "audio/eax_property.h"
#include "config/settings.h"
#include "debug/eax_readback.h"
#include "effects/underwater.h"
#include "engine/addresses.h"
#include "engine/environment.h"
#include "engine/holotapes.h"
#include "reverb/impact_tail.h"
#include "reverb/listener.h"
#include "reverb/presets.h"
#include "reverb/routing.h"
#include "reverb/threshold_shift.h"
#include "occlusion/apply.h"
#include "utils/log.h"
#include "utils/memory.h"

#include <atomic>
#include <optional>
#include <unordered_set>

namespace sea::reverb {

	using mem::Field;

	namespace {

		// Thread: Main (Read, Write)
		// Thread: Audio (Read)
		std::atomic<bool> g_bypass{false};

		// Thread: Audio
		enum class EaxState {
			Unknown, Available, Unavailable
		};

		EaxState g_eaxState = EaxState::Unknown;
		eax::ReverbProperties g_appliedPreset{};  // Environment 0 = none applied yet

		constexpr std::size_t kMaxLeveledBuffers = 1024;

		// Buffers with a source level other than 0 dB.
		std::unordered_set<std::uintptr_t> g_leveledBuffers;
		LONG g_appliedVolume = 1;  // Invalid level, so the first `ApplyVolume` always sets the volume

		// Returns the property id, with the deferred flag if deferred sets are enabled.
		ULONG GetDeferredPropertyId(ULONG propertyId) {
			if (!config::Get().debug.deferEaxSets) {
				return propertyId;
			}

			// The last set in `ApplySource` is immediate and commits all deferred values.
			// If a set fails before, the next sound commits the deferred values instead.
			return propertyId | eax::kDeferred;
		}

		// Returns the forced environment if set, "Underwater" under water, or the listener environment.
		// Returns 0 if unknown.
		std::uint32_t ResolveEnvironment() {
			const std::uint32_t forceEnvironment = config::Get().debug.forceEnvironment;

			if (forceEnvironment) {
				return forceEnvironment;
			}

			if (effects::IsUnderwaterMufflingActive()) {
				static const std::uint32_t underwaterEnvironment = engine::EnvironmentTypeFromName("Underwater", 0);
				return underwaterEnvironment;
			}

			return GetListenerEnvironment();
		}

		// Applies the preset of the given environment to FX slot 0. Returns true if the preset changed.
		bool ApplyEnvironment(IKsPropertySet* propertySet, std::uint32_t environment) {
			const config::Settings& settings = config::Get();

			if (environment == 0) {
				return false;
			}

			eax::ReverbProperties preset = kPresets[environment - 1];

			// If under water, reverb loses as many highs as the echo allows. A lower reference frequency also removes the lows.
			if (effects::IsUnderwaterMufflingActive()) {
				constexpr float underwaterHFReference = 2000.0f;  // Hz

				preset.roomHF = eax::kMinLevel;
				preset.hfReference = underwaterHFReference;
			}

			if (preset == g_appliedPreset) {
				return false;
			}

			const ULONG propertyId = GetDeferredPropertyId(eax::kReverb_AllParameters);

			if (!eax::SetProperty(propertySet, eax::kFXSlot0, propertyId, &preset, sizeof(preset), "reverb parameters")) {
				return false;
			}

			g_appliedPreset = preset;

			const char* forcedSuffix = "";

			if (settings.debug.forceEnvironment) {
				forcedSuffix = " [Forced]";
			}

			SEA_LOG("[Reverb] Slot 0 <- %s%s (Decay %.2fs, Room %ld mB)", engine::EnvironmentTypeName(environment), forcedSuffix, preset.decayTime, preset.room);
			return true;
		}

		// Sets direct and room level of a sound to the source level.
		void ApplySourceLevel(IKsPropertySet* propertySet, void* gameSound, std::uint32_t soundFlags) {
			const auto buffer = static_cast<std::uintptr_t>(Field<std::uint32_t>(gameSound, engine::kWin32Sound_Buffer));
			const float sourceLevel = GetSourceLevel(soundFlags, &Field<char>(gameSound, engine::kSound_FilePath));
			const std::optional<float> shiftedLevel = OnThresholdShiftPlay(gameSound, sourceLevel);
			const bool isShifted = shiftedLevel.has_value();
			const float level = shiftedLevel.value_or(sourceLevel);

			// If level is 0 dB, only a buffer with another level needs a reset. A reused buffer keeps the last level.
			if (level == 0.0f && !isShifted && !g_leveledBuffers.contains(buffer)) {
				return;
			}

			const LONG millibels = eax::SourceLevelToMillibels(level);

			eax::SetProperty(propertySet, eax::kSource, GetDeferredPropertyId(eax::kSource_Direct), &millibels, sizeof(millibels), "direct level");
			eax::SetProperty(propertySet, eax::kSource, GetDeferredPropertyId(eax::kSource_Room), &millibels, sizeof(millibels), "room level");

			if (level == 0.0f && !isShifted) {
				g_leveledBuffers.erase(buffer);

				return;
			}

			// Released buffers are never removed, so the set is cleared when it grows too large.
			if (g_leveledBuffers.size() >= kMaxLeveledBuffers) {
				g_leveledBuffers.clear();
			}

			g_leveledBuffers.insert(buffer);
		}

		// Sets the volume of FX slot 0 to the wet level, or to silent while bypassed.
		void ApplyVolume(IKsPropertySet* propertySet) {
			LONG volume = eax::DecibelsToMillibels(config::Get().spatialization.wetLevel);

			if (g_bypass.load(std::memory_order_relaxed)) {
				volume = eax::kMinLevel;
			}

			if (volume == g_appliedVolume) {
				return;
			}

			if (!eax::SetProperty(propertySet, eax::kFXSlot0, eax::kFXSlot_Volume, &volume, sizeof(volume), "slot volume")) {
				return;
			}

			g_appliedVolume = volume;

			if (volume == eax::kMinLevel) {
				SEA_LOG("[Reverb] Slot 0 Volume %ld mB (Bypass)", volume);
			} else {
				SEA_LOG("[Reverb] Slot 0 Volume %ld mB", volume);
			}
		}

		// Applies listener environment, wet level, and impact tail to the FX slots.
		// Returns true if the preset of slot 0 changed.
		bool ApplySlot(IKsPropertySet* propertySet) {
			const std::uint32_t environment = ResolveEnvironment();
			const bool environmentChanged = ApplyEnvironment(propertySet, environment);
			ApplyVolume(propertySet);
			ApplyTailSlot(propertySet, environment);

			return environmentChanged;
		}

		// Sets active FX slots and send levels of a sound.
		void ApplySource(IKsPropertySet* propertySet, const Route& route, bool keepSlot, std::optional<float> tailSendLevel) {
			eax::ActiveFXSlots slots{};

			// If sound has neither send nor tail, no slot is needed. An occluded sound keeps slot 0 with a silent send,
			// as OpenAL Soft only applies source occlusion to the direct path while slot 0 is active.
			if (route.sendLevel <= config::kSendOff && !keepSlot && !tailSendLevel) {
				eax::SetProperty(propertySet, eax::kSource, eax::kSource_ActiveFXSlotID, &slots, sizeof(slots), "active slots (none)");
				return;
			}

			slots.slots[0] = eax::kFXSlot0;

			if (tailSendLevel) {
				slots.slots[1] = eax::kFXSlot2;
			}

			const ULONG propertyId = GetDeferredPropertyId(eax::kSource_ActiveFXSlotID);

			if (!eax::SetProperty(propertySet, eax::kSource, propertyId, &slots, sizeof(slots), "active slots")) {
				return;
			}

			const eax::SourceSendProperties send{eax::kFXSlot0, eax::DecibelsToMillibels(route.sendLevel), 0};  // Off: -10000 mB

			if (!tailSendLevel) {
				eax::SetProperty(propertySet, eax::kSource, eax::kSource_SendParameters, &send, sizeof(send), "send level");
				return;
			}

			const eax::SourceSendProperties sends[2] = {
				send, {eax::kFXSlot2, eax::DecibelsToMillibels(*tailSendLevel), 0},
			};

			eax::SetProperty(propertySet, eax::kSource, eax::kSource_SendParameters, sends, sizeof(sends), "send levels (tail)");
		}

		// Probes if EAX is available for the session. Returns true if available.
		bool ProbeEax(IKsPropertySet* propertySet) {
			// Slot 0 is a locked legacy slot and always holds a reverb, so only a property like volume can be set.
			// Reference at "eax4_fx_slot_ensure_unlocked" in OpenAL Soft.
			const LONG volume = eax::kMinLevel;

			if (!eax::SetProperty(propertySet, eax::kFXSlot0, eax::kFXSlot_Volume, &volume, sizeof(volume), "probe slot 0 volume")) {
				g_eaxState = EaxState::Unavailable;
				SEA_LOG("[Reverb] EAX is unavailable, reverb is disabled. Is DSOAL installed?");

				return false;
			}

			g_eaxState = EaxState::Available;
			g_appliedVolume = volume;  // Muted until ApplySlot sets configured level.

			SEA_LOG("[Reverb] EAX is available (FX slot 0 reverb).");
			return true;
		}

	}

	// Toggles the reverb bypass. Returns true if reverb is active after the toggle.
	//
	// Thread: Main
	bool ToggleBypass() {
		const bool bypass = !g_bypass.load();
		g_bypass.store(bypass);

		if (bypass) {
			SEA_LOG("[Reverb] Bypass is on. Output is dry.");
		} else {
			SEA_LOG("[Reverb] Bypass is off. Reverb is active.");
		}

		return !bypass;
	}

	// Checks if reverb is bypassed.
	//
	// Thread: Any
	bool IsBypassed() {
		return g_bypass.load(std::memory_order_relaxed);
	}

	// Applies current environment to FX slots through the property set of a given sound.
	//
	// Thread: Audio
	void RefreshEnvironment(IKsPropertySet* propertySet) {
		if (!config::Get().spatialization.enabled || g_eaxState != EaxState::Available) {
			return;
		}

		if (ApplySlot(propertySet)) {
			debug::ReadBackSlot(propertySet);
		}
	}

	// Applies reverb to the given sound. Returns the label of the route.
	//
	// Thread: Audio
	const char* OnSoundPlay(void* gameSound) {
		if (!config::Get().spatialization.enabled) {
			return "disabled";
		}

		if (g_eaxState == EaxState::Unavailable) {
			return "no-eax";
		}

		const std::uint32_t buffer = Field<std::uint32_t>(gameSound, engine::kWin32Sound_Buffer);

		if (!audio::IsDSoundObject(buffer)) {
			return "no-buffer";
		}

		IKsPropertySet* propertySet = nullptr;
		const HRESULT result = reinterpret_cast<IUnknown*>(buffer)->QueryInterface(IID_IKsPropertySet, reinterpret_cast<void**>(&propertySet));

		if (FAILED(result) || !propertySet) {
			return "no-propset";
		}

		if (g_eaxState == EaxState::Unknown && !ProbeEax(propertySet)) {
			propertySet->Release();
			return "no-eax";
		}

		const bool environmentChanged = ApplySlot(propertySet);
		const std::uint32_t soundFlags = Field<std::uint32_t>(gameSound, engine::kSound_TypeFlags);
		const Route route = ClassifyRoute(soundFlags, engine::IsHolotapeSound(gameSound));
		const bool keepSlot = config::Get().occlusion.enabled && occlusion::HasPosition(gameSound);

		ApplySourceLevel(propertySet, gameSound, soundFlags);
		ApplySource(propertySet, route, keepSlot, GetTailSendLevel(gameSound));

		// Read back after ApplySource so deferred values can be committed.
		if (environmentChanged) {
			debug::ReadBackSlot(propertySet);
		}

		if (route.sendLevel > config::kSendOff) {
			debug::ReadBackSource(propertySet, route.label);
		}

		propertySet->Release();

		return route.label;
	}

}
