#include "effects/underwater.h"

#include "audio/directsound.h"
#include "audio/eax.h"
#include "audio/eax_property.h"
#include "config/settings.h"
#include "engine/addresses.h"
#include "engine/objects.h"
#include "engine/sound_flags.h"
#include "radio/reception_effect.h"
#include "reverb/reverb.h"
#include "utils/log.h"
#include "utils/memory.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace sea::effects {

	using mem::Field;

	namespace {

		// Sound buffers holding fx slots with muffling applied.
		std::unordered_map<std::uintptr_t, eax::ActiveFXSlots> g_muffledSoundBuffers;

		// Returns underwater equalizer values for given cutoff in Hz.
		eax::EqualizerProperties GetUnderwaterEqualizerFromCutoff(float cutoff) {
			constexpr long bandGain = 1800;  // mB
			constexpr float bandWidth = 1.0f;  // Octaves
			constexpr float highCutoff = 4000.0f;  // Hz

			const float mid1Center = std::clamp(cutoff * 2.5f, 200.0f, 3000.0f);
			const float mid2Center = std::clamp(cutoff * 6.0f, 1000.0f, 8000.0f);

			return {bandGain, cutoff, -bandGain, mid1Center, bandWidth, -bandGain, mid2Center, bandWidth, -bandGain, highCutoff};
		}

		// Loads the equalizer of underwater muffling into EAX FX slot 3.
		// Returns false if slot and effect could not be set up.
		//
		// Thread: Any
		bool LoadUnderwaterEffect(IKsPropertySet* propertySet) {
			static bool isRejected = false;

			if (isRejected) {
				return false;
			}

			GUID loadedEffect{};

			if (eax::GetProperty(propertySet, eax::kFXSlot3, eax::kFXSlot_LoadEffect, &loadedEffect, sizeof(loadedEffect)) && loadedEffect == eax::kEqualizerEffect) {
				return true;
			}

			const float cutoff = config::Get().occlusion.underwaterCutoff;
			const eax::EqualizerProperties equalizer = GetUnderwaterEqualizerFromCutoff(cutoff);
			constexpr long volume = -1700;  // mB as offset

			const bool isSet = eax::SetProperty(propertySet, eax::kFXSlot3, eax::kFXSlot_LoadEffect, &eax::kEqualizerEffect, sizeof(GUID), "slot 3 load equalizer")
				&& eax::SetProperty(propertySet, eax::kFXSlot3, eax::kEqualizer_AllParameters, &equalizer, sizeof(equalizer), "slot 3 equalizer parameters")
				&& eax::SetProperty(propertySet, eax::kFXSlot3, eax::kFXSlot_Volume, &volume, sizeof(volume), "slot 3 volume");

			if (!isSet) {
				isRejected = true;
				SEA_LOG("[Underwater] Could not set up equalizer in FX slot 3.");
				return false;
			}

			SEA_LOG("[Underwater] Slot 3 <- Equalizer (Cutoff %.0f Hz)", cutoff);
			return true;
		}

		// Switches reverb and radio distortion when getting in or out of water.
		//
		// Thread: Audio
		void SwitchUnderwaterSharedEffects(std::uint32_t buffer) {
			static bool wasActive = false;
			const bool isActive = IsUnderwaterMufflingActive();

			if (isActive == wasActive) {
				return;
			}

			IKsPropertySet* propertySet = audio::GetPropertySetFromBuffer(buffer);

			// If buffer has no property set, next sound switches effects.
			if (!propertySet) {
				return;
			}

			wasActive = isActive;

			if (isActive) {
				SEA_LOG("[Underwater] Muffling: Enabled.");
			} else {
				SEA_LOG("[Underwater] Muffling: Disabled.");
				radio::ResetDistortionEffect(propertySet);
			}

			reverb::RefreshEnvironment(propertySet);
			propertySet->Release();
		}

		bool IsExemptFromUnderwaterMuffling(void* sound) {
			const std::uint32_t soundFlags = Field<std::uint32_t>(sound, engine::kSound_TypeFlags);
			const char* path = &Field<char>(sound, engine::kSound_FilePath);

			const bool isRadio = soundFlags & engine::kSound_Radio;
			const bool isMusicOrMenu = !isRadio && (soundFlags & (engine::kSound_Music | engine::kSound_SystemSound));
			const bool isUnderwaterLoop = std::strstr(path, "amb_underwater") != nullptr;

			return isMusicOrMenu || isUnderwaterLoop;
		}

		// Stores active FX slots of source from before muffling.
		// Returns false if slots could not be read.
		//
		// Thread: Any
		bool StoreSlotsBeforeUnderwaterMuffling(IKsPropertySet* propertySet, std::uintptr_t buffer, bool isPlay) {
			eax::ActiveFXSlots slots{};

			if (!eax::GetProperty(propertySet, eax::kSource, eax::kSource_ActiveFXSlotID, &slots, sizeof(slots))) {
				return false;
			}

			// Check if sound started playing before muffling and index for later.
			if (!g_muffledSoundBuffers.contains(buffer) || (isPlay && slots.slots[1] != eax::kFXSlot3)) {
				constexpr std::size_t maxMuffledSoundBuffers = 4096;

				// Clear sound buffer collection when hitting capacity.
				if (g_muffledSoundBuffers.size() >= maxMuffledSoundBuffers) {
					g_muffledSoundBuffers.clear();
				}

				g_muffledSoundBuffers[buffer] = slots;
			}

			return true;
		}

		// Routes source into underwater equalizer and reverb, and mutes direct path.
		//
		// Thread: Any
		void ApplyUnderwaterMufflingToSource(IKsPropertySet* propertySet) {
			eax::ActiveFXSlots slots{};
			eax::ObstructionProperties obstruction{};

			const bool isRead = eax::GetProperty(propertySet, eax::kSource, eax::kSource_ActiveFXSlotID, &slots, sizeof(slots))
				&& eax::GetProperty(propertySet, eax::kSource, eax::kSource_ObstructionParameters, &obstruction, sizeof(obstruction));

			if (!isRead) {
				return;
			}

			eax::ActiveFXSlots muffledSlots{{eax::kNull, eax::kFXSlot3}};

			// If sound has reverb effect, retain in muffled variant.
			if (slots.slots[0] == eax::kFXSlot0) {
				muffledSlots.slots[0] = eax::kFXSlot0;
			}

			if (slots.slots[0] != muffledSlots.slots[0] || slots.slots[1] != muffledSlots.slots[1]) {
				eax::SetProperty(propertySet, eax::kSource, eax::kSource_ActiveFXSlotID, &muffledSlots, sizeof(muffledSlots), "underwater slots");
			}

			if (obstruction.obstruction != eax::kMinLevel || obstruction.obstructionLFRatio != 1.0f) {
				const eax::ObstructionProperties muted{eax::kMinLevel, 1.0f};
				eax::SetProperty(propertySet, eax::kSource, eax::kSource_ObstructionParameters, &muted, sizeof(muted), "underwater direct path");
			}
		}

		// Sends source into underwater equalizer at direct level.
		//
		// Thread: Any
		void ApplyUnderwaterSendToSource(IKsPropertySet* propertySet) {
			long directLevel = 0;
			eax::SourceSendProperties activeSends[4]{};

			const bool isRead = eax::GetProperty(propertySet, eax::kSource, eax::kSource_Direct, &directLevel, sizeof(directLevel))
				&& eax::GetProperty(propertySet, eax::kSource, eax::kSource_SendParameters, activeSends, sizeof(activeSends));

			if (!isRead) {
				return;
			}

			const eax::SourceSendProperties send{eax::kFXSlot3, std::min(directLevel, 0L), 0};

			if (activeSends[3].send != send.send || activeSends[3].sendHF != send.sendHF) {
				eax::SetProperty(propertySet, eax::kSource, eax::kSource_SendParameters, &send, sizeof(send), "underwater send");
			}
		}

		// Restores previous active FX slots and unmutes direct path of source.
		// Returns false if source could not be read.
		//
		// Thread: Any
		bool RemoveUnderwaterMufflingFromSource(IKsPropertySet* propertySet, const eax::ActiveFXSlots& previousSlots) {
			eax::ActiveFXSlots slots{};
			eax::ObstructionProperties obstruction{};

			const bool isRead = eax::GetProperty(propertySet, eax::kSource, eax::kSource_ActiveFXSlotID, &slots, sizeof(slots))
				&& eax::GetProperty(propertySet, eax::kSource, eax::kSource_ObstructionParameters, &obstruction, sizeof(obstruction));

			if (!isRead) {
				return false;
			}

			// If muffling is still applied, clear it.
			if (slots.slots[1] == eax::kFXSlot3) {
				eax::SetProperty(propertySet, eax::kSource, eax::kSource_ActiveFXSlotID, &previousSlots, sizeof(previousSlots), "underwater slots (off)");
			}

			if (obstruction.obstruction == eax::kMinLevel) {
				const eax::ObstructionProperties clear{0, 0.0f};
				eax::SetProperty(propertySet, eax::kSource, eax::kSource_ObstructionParameters, &clear, sizeof(clear), "underwater direct path (off)");
			}

			return true;
		}

	}

	// Checks if underwater muffling is on and the listener is under water.
	//
	// Thread: Any
	bool IsUnderwaterMufflingActive() {
		return config::Get().occlusion.underwaterCutoff > 0.0f && engine::IsListenerUnderwater();
	}

	// Applies underwater muffling to a given sound, or removes muffling above water.
	//
	// Thread: Audio
	void ApplyUnderwaterMuffling(void* sound, bool isPlay) {
		const std::uint32_t buffer = Field<std::uint32_t>(sound, engine::kWin32Sound_Buffer);

		SwitchUnderwaterSharedEffects(buffer);

		const bool isExempt = IsUnderwaterMufflingActive() && IsExemptFromUnderwaterMuffling(sound);

		ApplyUnderwaterMufflingToBuffer(buffer, isExempt, isPlay);
	}

	// Sends a given sound buffer through the underwater equalizer and reverb pass.
	// Restores the buffer above water or for exempt sounds.
	//
	// Thread: Any
	void ApplyUnderwaterMufflingToBuffer(std::uintptr_t buffer, bool isExempt, bool isPlay) {
		static std::mutex mutex;
		const std::lock_guard lock(mutex);

		const bool needsMuffling = IsUnderwaterMufflingActive() && !isExempt;
		const auto muffledSoundBuffer = g_muffledSoundBuffers.find(buffer);
		const bool isMuffled = muffledSoundBuffer != g_muffledSoundBuffers.end();

		if (!needsMuffling && !isMuffled) {
			return;
		}

		IKsPropertySet* propertySet = audio::GetPropertySetFromBuffer(static_cast<std::uint32_t>(buffer));

		if (!propertySet) {
			return;
		}

		if (!needsMuffling) {
			if (RemoveUnderwaterMufflingFromSource(propertySet, muffledSoundBuffer->second)) {
				g_muffledSoundBuffers.erase(muffledSoundBuffer);
			}
		} else if (LoadUnderwaterEffect(propertySet) && StoreSlotsBeforeUnderwaterMuffling(propertySet, buffer, isPlay)) {
			ApplyUnderwaterMufflingToSource(propertySet);
			ApplyUnderwaterSendToSource(propertySet);
		}

		propertySet->Release();
	}

}
