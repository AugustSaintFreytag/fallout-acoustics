#include "hooks/sound_hooks.h"

#include "audio/directsound.h"
#include "config/settings.h"
#include "debug/cutout_probe.h"
#include "debug/occlusion_test.h"
#include "debug/request_probe.h"
#include "debug/route_timing.h"
#include "debug/sound_probe.h"
#include "debug/update_probe.h"
#include "effects/distance.h"
#include "effects/gunshot_filter.h"
#include "effects/holotape_filter.h"
#include "effects/underwater.h"
#include "effects/voice_filter.h"
#include "engine/addresses.h"
#include "occlusion/apply.h"
#include "radio/reception_effect.h"
#include "radio/song_stream.h"
#include "reverb/reverb.h"
#include "reverb/threshold_shift.h"
#include "utils/log.h"
#include "utils/memory.h"
#include "utils/threads.h"

#include <Windows.h>

#include <cstdint>

namespace sea::hooks {

	using mem::Field;

	namespace {

		using PlayFn = bool(__thiscall*)(void* sound, bool loop);
		using UpdateFn = bool(__thiscall*)(void* sound, DWORD timeDelta);
		using SetEnvironmentTypeFn = void(__thiscall*)(void* sound, std::uint32_t type);

		// State

		PlayFn g_originalPlay = nullptr;
		UpdateFn g_originalUpdate = nullptr;
		SetEnvironmentTypeFn g_originalSetEnvironmentType = nullptr;

		// Hooks engine sound playback call.
		bool __fastcall Hook_Play(void* sound, void* /*edx*/, bool loop) {
			threads::RememberAudioThread();
			effects::ScaleAttenuationDistances(sound);

			const std::int64_t routeStartTime = debug::BeginRouteTiming();
			const char* route = reverb::OnSoundPlay(sound);
			debug::EndRouteTiming(routeStartTime);

			occlusion::OnSoundPlay(sound);
			effects::ApplyUnderwaterMuffling(sound, true);
			debug::ApplyTestOcclusionOnPlay(sound);
			debug::OnSoundStarted(sound, route);

			effects::ProcessVoiceFilter(sound);
			effects::ProcessHolotapeFilter(sound);
			effects::ProcessGunshotFilter(sound, loop);

			const bool result = g_originalPlay(sound, loop);

			radio::InstallSongStreamHook(sound);

			debug::OnSoundPlayed(sound, loop, route);
			debug::OnCutoutSoundStarted(sound, result);

			return result;
		}

		// Hooks engine sound update call.
		bool __fastcall Hook_Update(void* sound, void* /*edx*/, DWORD timeDelta) {
			debug::OnSoundUpdate(sound);
			occlusion::OnSoundUpdate(sound);
			reverb::OnThresholdShiftUpdate(sound);
			radio::ApplyReceptionToRadioSound(sound);

			if (threads::IsAudioThread()) {
				effects::ApplyUnderwaterMuffling(sound, false);
			}

			debug::ApplyTestOcclusionOnUpdate(sound);

			return g_originalUpdate(sound, timeDelta);
		}

		// Checks if any setting needs the `Update` hook.
		bool NeedsUpdateHook() {
			const config::Settings& settings = config::Get();

			return (
				settings.occlusion.enabled ||
				settings.occlusion.underwaterCutoff > 0.0f ||
				settings.impacts.thresholdShift ||
				settings.radio.receptionEffect ||
				settings.debug.probeSoundUpdate ||
				settings.debug.testOcclusion != 0);
		}

		// Hooks engine sound environment change.
		void __fastcall Hook_SetEnvironmentType(void* sound, void* /*edx*/, std::uint32_t type) {
			const std::uint32_t previous = Field<std::uint32_t>(sound, engine::kSound_EnvironmentType);
			g_originalSetEnvironmentType(sound, type);

			debug::OnEnvironmentTypeChanged(sound, previous, type);
		}

		void* PatchSoundVtable(std::uintptr_t slotOffset, void* hook) {
			return mem::PatchPointer(engine::kVtbl_BSWin32GameSound + slotOffset, hook);
		}

	}

	// Installs hooks for sound playback, sound updates, and environment changes.
	// Returns false if a hook failed.
	//
	// Thread: Main
	bool InstallSoundHooks() {
		g_originalPlay = static_cast<PlayFn>(PatchSoundVtable(engine::kSoundVtbl_Play, reinterpret_cast<void*>(&Hook_Play)));

		SEA_LOG("Hooks: BSWin32GameSound::Play %p -> %p, dsound.dll %08X..%08X", g_originalPlay, &Hook_Play, static_cast<unsigned>(audio::DSoundBegin()), static_cast<unsigned>(audio::DSoundEnd()));

		if (!g_originalPlay) {
			return false;
		}

		if (NeedsUpdateHook()) {
			g_originalUpdate = static_cast<UpdateFn>(PatchSoundVtable(engine::kSoundVtbl_Update, reinterpret_cast<void*>(&Hook_Update)));

			SEA_LOG("Hooks: BSWin32GameSound::Update %p -> %p", g_originalUpdate, &Hook_Update);

			if (!g_originalUpdate) {
				return false;
			}
		}

		// If environment changes are not logged, the `SetEnvironmentType` hook is not needed.
		if (!config::Get().debug.logSoundEnvironment) {
			return true;
		}

		g_originalSetEnvironmentType = static_cast<SetEnvironmentTypeFn>(PatchSoundVtable(engine::kSoundVtbl_SetEnvironmentType, reinterpret_cast<void*>(&Hook_SetEnvironmentType)));

		SEA_LOG("Hooks: BSWin32GameSound::SetEnvironmentType %p -> %p", g_originalSetEnvironmentType, &Hook_SetEnvironmentType);

		return g_originalSetEnvironmentType != nullptr;
	}

}
