#include "radio/reception_effect.h"

#include "audio/eax.h"
#include "audio/eax_property.h"
#include "config/settings.h"
#include "effects/underwater.h"
#include "engine/addresses.h"
#include "engine/sound_flags.h"
#include "radio/placed_radios.h"
#include "radio/reception.h"
#include "reverb/routing.h"
#include "utils/log.h"
#include "utils/memory.h"
#include "utils/threads.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_set>

namespace sea::radio {

	using mem::Field;

	namespace {

		// Loads distortion effect for radios with weak reception.
		// Returns false if distortion was rejected by pipeline.
		//
		// Uses FX slot 3.
		//
		// Thread: Any
		bool LoadDistortionEffect(IKsPropertySet* propertySet, bool isReload = false) {
			static std::mutex mutex;
			static bool isLoaded = false;
			static bool isRejected = false;
			static long appliedGain = 0;

			constexpr float edge = 0.6f;  // Intensity of distortion, higher values seem to affect quieter songs more.
			constexpr float makeupGain = -37.0f;  // Make-up gain in dB, amplify distorted signal to level of inputs.

			const float gainLevel = makeupGain + config::Get().radio.receptionDistortion;
			const long gain = std::clamp(static_cast<long>(std::lround(gainLevel * 100.0f)), -6000L, 0L);

			const std::lock_guard lock(mutex);

			if (isReload) {
				isLoaded = false;
			}

			if (isRejected || (isLoaded && gain == appliedGain)) {
				return !isRejected;
			}

			// Apply narrow band filter for weak AM station, 600 to 3000 Hz.
			const eax::DistortionProperties distortion{edge, gain, 1600.0f, 1800.0f, 2400.0f};
			const long volume = 0;

			const bool isSet = (isLoaded || eax::SetProperty(propertySet, eax::kFXSlot3, eax::kFXSlot_LoadEffect, &eax::kDistortionEffect, sizeof(GUID), "slot 3 load distortion"))
				&& eax::SetProperty(propertySet, eax::kFXSlot3, eax::kDistortion_AllParameters, &distortion, sizeof(distortion), "slot 3 distortion parameters")
				&& eax::SetProperty(propertySet, eax::kFXSlot3, eax::kFXSlot_Volume, &volume, sizeof(volume), "slot 3 volume");

			if (!isSet) {
				isRejected = true;
				SEA_LOG("[Radio] Could not set up distortion effect in FX slot 3. Radio broadcasts will not be modulated.");
				return false;
			}

			isLoaded = true;
			appliedGain = gain;

			SEA_LOG("[Radio] Slot 3 <- Distortion (Edge %.2f, Gain %ld mB)", edge, gain);

			return true;
		}

		// Adds or removes distortion in active FX slots of a source and reads the slots into given slots.
		// Returns false if the slots could not be read.
		//
		// Thread: Any
		bool SetDistortionSlot(IKsPropertySet* propertySet, bool needsDistortion, eax::ActiveFXSlots& slots) {
			if (!eax::GetProperty(propertySet, eax::kSource, eax::kSource_ActiveFXSlotID, &slots, sizeof(slots))) {
				return false;
			}

			const bool hasDistortion = slots.slots[1] == eax::kFXSlot3;

			if (needsDistortion != hasDistortion) {
				slots.slots[1] = eax::kNull;

				if (needsDistortion) {
					slots.slots[1] = eax::kFXSlot3;
				}

				eax::SetProperty(propertySet, eax::kSource, eax::kSource_ActiveFXSlotID, &slots, sizeof(slots), "reception slots");
			}

			return true;
		}

		// Sets the send of a source into distortion. Level in dB, occlusion in mB.
		//
		// Thread: Any
		void SetDistortionSend(IKsPropertySet* propertySet, float level, float distortionShare, long occlusion) {
			// OpenAL Soft writes one entry for each of 4 FX slots, in slot order.
			eax::SourceSendProperties activeSends[4]{};

			if (!eax::GetProperty(propertySet, eax::kSource, eax::kSource_SendParameters, activeSends, sizeof(activeSends))) {
				return;
			}

			const float distortionLevel = level + 20.0f * std::log10(std::max(distortionShare, 0.00001f));

			// OpenAL Soft only applies occlusion to direct path and effect slot 0.
			// Premultiply distorted sound by occlusion to equalize.

			const float occlusionLoss = occlusion * config::Get().occlusion.lfRatio;  // mB
			const long occlusionLossHF = std::clamp(std::lround(occlusion - occlusionLoss), eax::kMinLevel, 0L);
			const eax::SourceSendProperties send{eax::kFXSlot3, eax::DecibelsToMillibels(distortionLevel + occlusionLoss / 100.0f), occlusionLossHF};

			if (activeSends[3].send != send.send || activeSends[3].sendHF != send.sendHF) {
				eax::SetProperty(propertySet, eax::kSource, eax::kSource_SendParameters, &send, sizeof(send), "reception distortion level");
			}
		}

		// Applies given reception to static loop of a radio. Occlusion in mB.
		//
		// Thread: Audio
		void ApplyReceptionToStatic(void* gameSound, IKsPropertySet* propertySet, float reception, long occlusion) {
			// Every new static loop starts at full attenuation set via sound form.
			static std::uint16_t originalAttenuation = 0;

			const float weakness = 1.0f - std::clamp(reception, 0.0f, 1.0f);
			const float distortionShare = std::min(weakness * 1.5f, 1.0f);

			// Engine subtracts attenuation with every volume change, once per frame.
			auto& attenuation = Field<std::uint16_t>(gameSound, engine::kSound_StaticAttenuation);
			originalAttenuation = std::max(originalAttenuation, attenuation);

			// Boost static to fill head room when music gets attenuated. 
			const float boost = distortionShare * (originalAttenuation + config::Get().radio.receptionStatic * 100.0f);
			attenuation = static_cast<std::uint16_t>(std::lround(std::clamp(originalAttenuation - boost, 0.0f, 10000.0f)));

			if (effects::IsUnderwaterMufflingActive()) {
				return;
			}

			const bool needsDistortion = weakness > 0.0f && LoadDistortionEffect(propertySet);
			eax::ActiveFXSlots slots{};

			if (!SetDistortionSlot(propertySet, needsDistortion, slots) || !needsDistortion) {
				return;
			}

			// Station and static share the same distortion effect (which makes enough audible sense).
			// We want to hear either music/broadcast or static but never just dip into silence.
			// Quieter station leaves more headroom for static, like automatic gain of a real receiver.
			SetDistortionSend(propertySet, 0.0f, distortionShare, occlusion);
		}

		// Cuts high frequencies of a source by the given loss value, in mB. 
		// Returns false if effect property set fails.
		//
		// Thread: Any
		bool ApplyReceptionToHighFrequencies(IKsPropertySet* propertySet, long highFrequencyLoss) {
			eax::ObstructionProperties activeObstruction{};

			if (!eax::GetProperty(propertySet, eax::kSource, eax::kSource_ObstructionParameters, &activeObstruction, sizeof(activeObstruction))) {
				return false;
			}

			if (activeObstruction.obstruction != highFrequencyLoss) {
				const eax::ObstructionProperties obstruction{highFrequencyLoss, 0.0f};
				eax::SetProperty(propertySet, eax::kSource, eax::kSource_ObstructionParameters, &obstruction, sizeof(obstruction), "reception high frequencies");
			}

			return true;
		}

		// Sets the direct level of a source, in dB.
		//
		// Thread: Any
		void ApplyReceptionToDirectLevel(IKsPropertySet* propertySet, float level) {
			const long directLevel = eax::SourceLevelToMillibels(level);
			long activeDirectLevel = 0;

			if (eax::GetProperty(propertySet, eax::kSource, eax::kSource_Direct, &activeDirectLevel, sizeof(activeDirectLevel)) && activeDirectLevel != directLevel) {
				eax::SetProperty(propertySet, eax::kSource, eax::kSource_Direct, &directLevel, sizeof(directLevel), "reception direct level");
			}
		}

		// Sets the reverb send of a source. 
		// The given level is provided in dB, high frequency loss level is provided in mB.
		//
		// Thread: Any
		void ApplyReceptionToReverbSend(IKsPropertySet* propertySet, float level, long highFrequencyLoss) {
			// OpenAL Soft writes one entry for each of 4 FX slots, in slot order.
			eax::SourceSendProperties activeSends[4]{};

			if (!eax::GetProperty(propertySet, eax::kSource, eax::kSource_SendParameters, activeSends, sizeof(activeSends))) {
				return;
			}

			const eax::SourceSendProperties send{eax::kFXSlot0, eax::DecibelsToMillibels(level), highFrequencyLoss};

			if (activeSends[0].send != send.send || activeSends[0].sendHF != send.sendHF) {
				eax::SetProperty(propertySet, eax::kSource, eax::kSource_SendParameters, &send, sizeof(send), "reception send level");
			}
		}

		// Applies reception to given placed radio sound.
		//
		// Thread: Audio
		void ApplyReceptionToPlacedRadio(void* gameSound, IKsPropertySet* propertySet, const PlacedRadioSound& placedRadioSound) {
			const config::Settings& settings = config::Get();
			eax::OcclusionProperties occlusion{};

			if (settings.occlusion.enabled && !eax::GetProperty(propertySet, eax::kSource, eax::kSource_OcclusionParameters, &occlusion, sizeof(occlusion))) {
				occlusion.occlusion = 0;
			}

			if (placedRadioSound.isStatic) {
				ApplyReceptionToStatic(gameSound, propertySet, placedRadioSound.reception, occlusion.occlusion);
				return;
			}

			ReceptionProperties properties{placedRadioSound.reception, 0.0f, settings.spatialization.sends.radio3D, 0.0f, occlusion.occlusion};

			// If we apply acoustic space reverb, set direct level to radio level.
			if (settings.spatialization.enabled) {
				properties.directLevel = settings.sources.radioLevel;
			}

			ApplyReceptionToSource(propertySet, properties);
		}

	}

	// Applies given reception properties to level, high frequencies, distortion, and reverb send of source.
	//
	// Thread: Any
	void ApplyReceptionToSource(IKsPropertySet* propertySet, const ReceptionProperties& properties) {
		static std::atomic<bool> isUnavailable{false};

		if (isUnavailable.load(std::memory_order_relaxed)) {
			return;
		}

		if (effects::IsUnderwaterMufflingActive()) {
			ApplyReceptionToDirectLevel(propertySet, properties.directLevel);

			eax::ActiveFXSlots activeSlots{};

			if (eax::GetProperty(propertySet, eax::kSource, eax::kSource_ActiveFXSlotID, &activeSlots, sizeof(activeSlots)) && activeSlots.slots[0] == eax::kFXSlot0) {
				ApplyReceptionToReverbSend(propertySet, properties.reverbLevel, 0);
			}

			return;
		}

		constexpr float maxHighFrequencyLoss = -30.0f;  // dB, at no reception
		constexpr float maxCleanLoss = -8.0f;  // dB, at no reception, in favor of the distorted signal
		constexpr float maxSendLoss = -6.0f;  // dB, at no reception

		const float weakness = 1.0f - std::clamp(properties.reception, 0.0f, 1.0f);
		const long highFrequencyLoss = static_cast<long>(std::lround(maxHighFrequencyLoss * weakness * 100.0f));

		// If backend rejects effects, mark as unavailable.
		if (!ApplyReceptionToHighFrequencies(propertySet, highFrequencyLoss)) {
			isUnavailable.store(true, std::memory_order_relaxed);
			return;
		}

		float cleanLoss = 0.0f;

		const bool shouldReceiveDistortion = weakness > 0.0f && LoadDistortionEffect(propertySet);

		if (shouldReceiveDistortion) {
			cleanLoss = maxCleanLoss * weakness;
		}

		ApplyReceptionToDirectLevel(propertySet, properties.directLevel + cleanLoss);

		eax::ActiveFXSlots slots{};

		if (!SetDistortionSlot(propertySet, shouldReceiveDistortion, slots)) {
			return;
		}

		// If source feeds reverb, reverb send is also processed to lose same frequency range. 
		if (slots.slots[0] == eax::kFXSlot0) {
			ApplyReceptionToReverbSend(propertySet, properties.reverbLevel + maxSendLoss * weakness, highFrequencyLoss);
		}

		if (shouldReceiveDistortion) {
			// Distorted signal reaches full share at reception of 1/3.
			const float distortionShare = std::min(weakness * 1.5f, 1.0f);
			SetDistortionSend(propertySet, properties.distortionLevel, distortionShare, properties.occlusion);
		}
	}

	// Loads the radio distortion into FX slot 3 again.
	//
	// Thread: Any
	void ResetDistortionEffect(IKsPropertySet* propertySet) {
		LoadDistortionEffect(propertySet, true);
	}

	// Applies current reception to a radio-broadcast sound.
	//
	// Thread: Audio
	void ApplyReceptionToRadioSound(void* gameSound) {
		const std::uint32_t soundFlags = Field<std::uint32_t>(gameSound, engine::kSound_TypeFlags);

		if (!(soundFlags & engine::kSound_Radio)) {
			return;
		}

		std::optional<PlacedRadioSound> placedRadioSound;

		if (reverb::IsWorldRadio(soundFlags)) {
			if (!threads::IsAudioThread()) {
				return;
			}

			const std::uint32_t soundId = Field<std::uint32_t>(gameSound, engine::kSound_ID);
			placedRadioSound = GetPlacedRadioSound(soundId);

			if (!placedRadioSound) {
				return;
			}

			// Clear sounds are sounds sent out at full reception that need no further EAX calls.
			static std::unordered_set<std::uint32_t> clearSounds;
			constexpr std::size_t maxClearSounds = 1024;

			if (placedRadioSound->reception < 1.0f) {
				clearSounds.erase(soundId);
			} else {
				// Clear sound pool if at max capacity.
				if (clearSounds.size() >= maxClearSounds) {
					clearSounds.clear();
				}

				if (!clearSounds.insert(soundId).second) {
					return;
				}
			}
		}

		constexpr std::uint32_t staticFlags = engine::kSound_Loop | engine::kSound_SystemSound;
		const bool isStatic = (soundFlags & staticFlags) == staticFlags;

		// If sound is radio alert from Pip-Boy itself, skip reception.
		if (!placedRadioSound && !isStatic && (soundFlags & staticFlags)) {
			return;
		}

		const std::uint32_t buffer = Field<std::uint32_t>(gameSound, engine::kWin32Sound_Buffer);

		if (!audio::IsDSoundObject(buffer) || !audio::IsDSOALLoaded()) {
			return;
		}

		IKsPropertySet* propertySet = nullptr;
		const HRESULT result = reinterpret_cast<IUnknown*>(buffer)->QueryInterface(IID_IKsPropertySet, reinterpret_cast<void**>(&propertySet));

		if (FAILED(result) || !propertySet) {
			return;
		}

		if (placedRadioSound) {
			ApplyReceptionToPlacedRadio(gameSound, propertySet, *placedRadioSound);
		} else if (isStatic) {
			ApplyReceptionToStatic(gameSound, propertySet, GetReception(), 0);
		} else {
			// Engine already lowers volume with signal, keep level at 0 dB.
			ApplyReceptionToSource(propertySet, {GetReception(), 0.0f, config::Get().spatialization.sends.radio2D, 0.0f, 0});
		}

		propertySet->Release();
	}

}
