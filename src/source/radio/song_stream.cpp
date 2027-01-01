#include "radio/song_stream.h"

#include "audio/directsound.h"
#include "audio/eax.h"
#include "audio/eax_property.h"
#include "config/settings.h"
#include "effects/underwater.h"
#include "engine/addresses.h"
#include "radio/reception.h"
#include "radio/reception_effect.h"
#include "utils/log.h"
#include "utils/memory.h"
#include "utils/timing.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace sea::radio {

	using mem::Field;

	namespace {

		constexpr std::size_t kVtableIndex_Lock = 11;  // IDirectSoundBuffer::Lock

		// Thread: Audio (Write)
		// Thread: Any (Read)
		void* g_originalLock = nullptr;

		// Address range of `quartz.dll` via DirectShow renderer.
		//
		// Thread: Audio (Write)
		// Thread: Any (Read)
		mem::ModuleRange g_directShowRange;

		// Checks if given code address is in DirectShow.
		bool IsInDirectShow(std::uintptr_t address) {
			// If address is in known range, no lookup is needed.
			if (g_directShowRange.Contains(address)) {
				return true;
			}

			// If range is known, address is assumed outside DirectShow.
			// Range can be unknown until first song or music track actually loads DirectShow.
			if (g_directShowRange.end != 0) {
				return false;
			}

			const mem::ModuleRange range = mem::GetModuleRange("quartz.dll");
			g_directShowRange = range;
			return range.Contains(address);
		}

		// Checks and returns if the Pip-Boy radio is on and playing.
		bool IsRadioOn() {
			return mem::Global<std::uint8_t>(engine::kRadio_IsPlaying) != 0;
		}

		// Logs a changed reverb send of a song stream.
		//
		// Thread: Any
		void LogSongStreamSend(IDirectSoundBuffer8* buffer, IKsPropertySet* propertySet, bool needsSend, float sendLevel) {
			if (!needsSend) {
				SEA_LOG("[Radio] Song Stream %p: Send off", buffer);

				return;
			}

			eax::ReverbProperties reverb{};
			LONG slotVolume = 0;
			eax::GetProperty(propertySet, eax::kFXSlot0, eax::kReverb_AllParameters, &reverb, sizeof(reverb));
			eax::GetProperty(propertySet, eax::kFXSlot0, eax::kFXSlot_Volume, &slotVolume, sizeof(slotVolume));

			SEA_LOG("[Radio] Song Stream %p: Send %ld mB, Slot 0 environment %u, Slot 0 volume %ld mB", buffer, eax::DecibelsToMillibels(sendLevel), reverb.environment, slotVolume);
		}

		// Updates reverb send and reception of song stream.
		//
		// Thread: Any
		void UpdateSongStreamEffects(IDirectSoundBuffer8* buffer) {
			static std::atomic<bool> isUnavailable{false};
			static std::atomic<std::int64_t> lastRadioTime{0};

			if (isUnavailable.load(std::memory_order_relaxed)) {
				return;
			}

			constexpr double maxFadeOutTime = 2000.0;  // ms
			const std::int64_t now = timing::Now();
			const bool isRadioOn = IsRadioOn();

			if (isRadioOn) {
				lastRadioTime.store(now, std::memory_order_relaxed);
			} else if (timing::TicksToMilliseconds(static_cast<double>(now - lastRadioTime.load(std::memory_order_relaxed))) < maxFadeOutTime) {
				// If radio was just turned off, keep sound of last song during fade out.
				return;
			}

			DWORD status = 0;

			// If buffer is not playing yet, send waits. DSOAL can reset all FX slots when playback starts.
			if (FAILED(buffer->GetStatus(&status)) || !(status & DSBSTATUS_PLAYING)) {
				return;
			}

			IKsPropertySet* propertySet = nullptr;

			if (FAILED(buffer->QueryInterface(IID_IKsPropertySet, reinterpret_cast<void**>(&propertySet))) || !propertySet) {
				return;
			}

			eax::ActiveFXSlots activeSlots{};

			// If EAX does not answer, song streams are left dry for session.
			if (!eax::GetProperty(propertySet, eax::kSource, eax::kSource_ActiveFXSlotID, &activeSlots, sizeof(activeSlots))) {
				isUnavailable.store(true, std::memory_order_relaxed);
				propertySet->Release();

				return;
			}

			const config::Settings& settings = config::Get();
			const float sendLevel = settings.spatialization.sends.radio2D;

			// Game music streams through DirectShow as well and stays dry.
			const bool needsSend = settings.spatialization.enabled && isRadioOn && sendLevel > config::kSendOff;
			const bool hasSend = activeSlots.slots[0] == eax::kFXSlot0;

			if (needsSend != hasSend) {
				eax::ActiveFXSlots slots{{eax::kNull, activeSlots.slots[1]}};

				if (needsSend) {
					slots.slots[0] = eax::kFXSlot0;
				}

				if (!eax::SetProperty(propertySet, eax::kSource, eax::kSource_ActiveFXSlotID, &slots, sizeof(slots), "song stream slots")) {
					isUnavailable.store(true, std::memory_order_relaxed);
					propertySet->Release();

					return;
				}
			}

			float reception = 1.0f;

			if (isRadioOn) {
				reception = GetReception();
			}

			// Engine plays songs at full volume at any signal.
			// There's a Stewie Engine Tweak to change volume by reception which we assume is disabled.
			// Adjust base volume level by current reception, apply to source.
			const float level = 20.0f * std::log10(std::max(reception, 0.00001f));
			ApplyReceptionToSource(propertySet, {reception, level, sendLevel + level, level, 0});

			// Game music stays clear under water, like any other music.
			if (isRadioOn) {
				effects::ApplyUnderwaterMufflingToBuffer(reinterpret_cast<std::uintptr_t>(buffer));
			}

			if (needsSend != hasSend) {
				LogSongStreamSend(buffer, propertySet, needsSend, sendLevel);
			}

			propertySet->Release();
		}

		// Handles buffer lock by given caller. Returns original `Lock`.
		//
		// Thread: Any
		void* __stdcall OnBufferLock(IDirectSoundBuffer8* buffer, std::uintptr_t caller) {
			if (IsInDirectShow(caller)) {
				UpdateSongStreamEffects(buffer);
			}

			return g_originalLock;
		}

		// Forwards DirectSound buffer lock to original `Lock`.
		__declspec(naked) void Hook_Lock() {
			__asm {
				mov eax, [esp]  // Caller
				mov ecx, [esp + 4]  // Buffer
				push eax
				push ecx
				call OnBufferLock
				jmp eax
			}
		}

	}

	// Installs song stream hook through buffer of given game sound.
	//
	// Thread: Audio
	void InstallSongStreamHook(void* gameSound) {
		if (g_originalLock) {
			return;
		}

		const std::uint32_t bufferAddress = Field<std::uint32_t>(gameSound, engine::kWin32Sound_Buffer);

		if (!audio::IsDSoundObject(bufferAddress) || !audio::IsDSOALLoaded()) {
			return;
		}

		// All DSOAL buffers share one vtable, same applies to DirectShow buffers.
		void** vtable = *reinterpret_cast<void***>(bufferAddress);
		void** lockEntry = &vtable[kVtableIndex_Lock];

		// Note: Buffers may be locked on other threads at any time.
		g_originalLock = *lockEntry;

		if (!mem::PatchPointer(reinterpret_cast<std::uintptr_t>(lockEntry), reinterpret_cast<void*>(&Hook_Lock))) {
			SEA_LOG("[Radio] Could not hook IDirectSoundBuffer8::Lock.");

			return;
		}

		SEA_LOG("Hooks: IDirectSoundBuffer8::Lock %p -> %p", g_originalLock, reinterpret_cast<void*>(&Hook_Lock));
	}

}
