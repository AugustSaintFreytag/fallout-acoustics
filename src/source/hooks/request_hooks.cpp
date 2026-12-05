#include "hooks/request_hooks.h"

#include "config/settings.h"
#include "debug/cutout_probe.h"
#include "debug/request_probe.h"
#include "engine/addresses.h"
#include "utils/log.h"
#include "utils/memory.h"

#include <Windows.h>
#include <intrin.h>

#include <cstdint>
#include <cstring>

namespace sea::hooks {

	using mem::Field;

	namespace {

		// Prologue of all five handle functions (EXE): push ebp / mov ebp, esp / push ecx / mov [ebp-4], ecx
		constexpr std::uint8_t kHandlePrologue[] = {0x55, 0x8B, 0xEC, 0x51, 0x89, 0x4D, 0xFC};

		// Prologue of the BSAudioManager position function (EXE): push ebp / mov ebp, esp / sub esp, 0x20
		constexpr std::uint8_t kManagerSetPositionPrologue[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20};

		// Prologue of BSAudioManager::GetFromCache (EXE): push ebp / mov ebp, esp / sub esp, 0x74
		constexpr std::uint8_t kGetFromCachePrologue[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x74};

		constexpr std::uint8_t kJumpOpcode = 0xE9;
		constexpr std::size_t kJumpSize = 5;

		using PlayFn = bool(__thiscall*)(void* handle, bool loop);
		using PlayAfterFn = bool(__thiscall*)(void* handle, std::uint32_t delay, std::uint32_t flags);
		using SetPositionFn = bool(__thiscall*)(void* handle, float x, float y, float z);
		using FadeInPlayFn = bool(__thiscall*)(void* handle, std::uint32_t milliseconds);
		using SetObjectToFollowFn = void(__thiscall*)(void* handle, void* object);
		using ManagerSetPositionFn = bool(__thiscall*)(void* manager, std::uint32_t soundId, float x, float y, float z);
		using GetFromCacheFn = void*(__thiscall*)(void* manager, std::uint32_t soundHash, std::uint32_t directoryHash, std::uint32_t typeFlags);

		PlayFn g_originalPlay = nullptr;
		PlayAfterFn g_originalPlayAfter = nullptr;
		SetPositionFn g_originalSetPosition = nullptr;
		FadeInPlayFn g_originalFadeInPlay = nullptr;
		SetObjectToFollowFn g_originalSetObjectToFollow = nullptr;
		ManagerSetPositionFn g_originalManagerSetPosition = nullptr;
		GetFromCacheFn g_originalGetFromCache = nullptr;

		std::uint32_t HandleSoundId(void* handle) {
			return Field<std::uint32_t>(handle, engine::kSoundHandle_ID);
		}

		// Passes a request to the request probe, if enabled.
		void ReportRequest(std::uint32_t soundId, debug::SoundRequest request, std::uintptr_t caller) {
			if (config::Get().debug.probeSoundRequests) {
				debug::OnSoundRequested(soundId, request, caller);
			}
		}

		// Passes a play request to the cutout probe, if enabled.
		void ReportPlayRequest(std::uint32_t soundId, std::uint32_t delayMilliseconds, std::uintptr_t caller) {
			if (config::Get().debug.probeAudioCutout) {
				debug::OnCutoutPlayRequested(soundId, delayMilliseconds, caller);
			}
		}

		// Reports a sound request to probes and calls through.
		bool __fastcall Hook_Play(void* handle, void* /*edx*/, bool loop) {
			// Return address must be read in the hook itself, as the detour jumps into the hooked function.
			const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
			const std::uint32_t soundId = HandleSoundId(handle);
			ReportRequest(soundId, debug::SoundRequest::Play, caller);
			ReportPlayRequest(soundId, 0, caller);

			return g_originalPlay(handle, loop);
		}

		bool __fastcall Hook_PlayAfter(void* handle, void* /*edx*/, std::uint32_t delay, std::uint32_t flags) {
			const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
			const std::uint32_t soundId = HandleSoundId(handle);
			ReportRequest(soundId, debug::SoundRequest::PlayAfter, caller);
			ReportPlayRequest(soundId, delay, caller);

			return g_originalPlayAfter(handle, delay, flags);
		}

		bool __fastcall Hook_SetPosition(void* handle, void* /*edx*/, float x, float y, float z) {
			ReportRequest(HandleSoundId(handle), debug::SoundRequest::SetPosition, reinterpret_cast<std::uintptr_t>(_ReturnAddress()));

			return g_originalSetPosition(handle, x, y, z);
		}

		bool __fastcall Hook_FadeInPlay(void* handle, void* /*edx*/, std::uint32_t milliseconds) {
			const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
			const std::uint32_t soundId = HandleSoundId(handle);
			ReportRequest(soundId, debug::SoundRequest::FadeInPlay, caller);
			ReportPlayRequest(soundId, 0, caller);

			return g_originalFadeInPlay(handle, milliseconds);
		}

		void __fastcall Hook_SetObjectToFollow(void* handle, void* /*edx*/, void* object) {
			ReportRequest(HandleSoundId(handle), debug::SoundRequest::SetObjectToFollow, reinterpret_cast<std::uintptr_t>(_ReturnAddress()));

			g_originalSetObjectToFollow(handle, object);
		}

		// Reports a position request queued through `BSAudioManager`.
		bool __fastcall Hook_ManagerSetPosition(void* manager, void* /*edx*/, std::uint32_t soundId, float x, float y, float z) {
			ReportRequest(soundId, debug::SoundRequest::SetPosition, reinterpret_cast<std::uintptr_t>(_ReturnAddress()));

			return g_originalManagerSetPosition(manager, soundId, x, y, z);
		}

		// Reports each cache lookup to the cutout probe and returns the cached sound.
		void* __fastcall Hook_GetFromCache(void* manager, void* /*edx*/, std::uint32_t soundHash, std::uint32_t directoryHash, std::uint32_t typeFlags) {
			void* cachedSound = g_originalGetFromCache(manager, soundHash, directoryHash, typeFlags);
			debug::OnCacheLookup(typeFlags, cachedSound != nullptr);

			return cachedSound;
		}

		// Logs the first bytes of a function that could not be detoured.
		void LogUnexpectedBytes(std::uintptr_t address, const char* name) {
			const auto* code = reinterpret_cast<const std::uint8_t*>(address);

			std::uintptr_t jumpTarget = 0;
			char modulePath[MAX_PATH] = "";
			const char* moduleName = "-";

			// A jump at the start shows where another plugin sends the function.
			if (code[0] == kJumpOpcode) {
				std::int32_t relativeTarget = 0;
				std::memcpy(&relativeTarget, code + 1, sizeof(relativeTarget));
				jumpTarget = address + kJumpSize + relativeTarget;
				moduleName = mem::ModuleNameAt(jumpTarget, modulePath, sizeof(modulePath));
			}

			SEA_LOG("Error: Point '%s' at %08X has unexpected code %02X %02X %02X %02X %02X %02X %02X "
					"(jump target %08X in %s). Another loaded plugin may have patched the same location.",
				name, static_cast<unsigned>(address), code[0], code[1], code[2], code[3], code[4], code[5], code[6],
				static_cast<unsigned>(jumpTarget), moduleName);
		}

		// Detours a function that starts with given prologue. Returns the trampoline or `nullptr`.
		void* Detour(std::uintptr_t address, const std::uint8_t* prologue, std::size_t prologueLength, void* hook, const char* name) {
			void* trampoline = mem::DetourFunction(address, prologue, prologueLength, hook);

			if (!trampoline) {
				LogUnexpectedBytes(address, name);
				return nullptr;
			}

			SEA_LOG("Hooks: %s %08X -> %p (trampoline %p)", name, static_cast<unsigned>(address), hook, trampoline);
			return trampoline;
		}

		void* DetourHandle(std::uintptr_t address, void* hook, const char* name) {
			return Detour(address, kHandlePrologue, sizeof(kHandlePrologue), hook, name);
		}

	}

	// Detours sound request and audio cache lookup functions for the enabled probes.
	// Returns false if a function has unexpected code.
	//
	// Thread: Main
	bool InstallRequestHooks() {
		const config::DebugSettings& settings = config::Get().debug;

		if (!settings.probeSoundRequests && !settings.probeAudioCutout) {
			return true;
		}

		bool cacheHookInstalled = true;

		if (settings.probeAudioCutout) {
			g_originalGetFromCache = static_cast<GetFromCacheFn>(Detour(engine::kAudioManager_GetFromCache, kGetFromCachePrologue, sizeof(kGetFromCachePrologue), reinterpret_cast<void*>(&Hook_GetFromCache), "BSAudioManager::GetFromCache"));
			cacheHookInstalled = g_originalGetFromCache != nullptr;
		}

		g_originalPlay = static_cast<PlayFn>(
			DetourHandle(engine::kSoundHandle_Play, reinterpret_cast<void*>(&Hook_Play), "BSSoundHandle::Play"));
		g_originalPlayAfter = static_cast<PlayAfterFn>(
			DetourHandle(engine::kSoundHandle_PlayAfter, reinterpret_cast<void*>(&Hook_PlayAfter), "BSSoundHandle::PlayAfter"));
		g_originalSetPosition = static_cast<SetPositionFn>(
			DetourHandle(engine::kSoundHandle_SetPosition, reinterpret_cast<void*>(&Hook_SetPosition), "BSSoundHandle::SetPosition"));
		g_originalFadeInPlay = static_cast<FadeInPlayFn>(
			DetourHandle(engine::kSoundHandle_FadeInPlay, reinterpret_cast<void*>(&Hook_FadeInPlay), "BSSoundHandle::FadeInPlay"));
		g_originalSetObjectToFollow = static_cast<SetObjectToFollowFn>(DetourHandle(engine::kSoundHandle_SetObjectToFollow,
			reinterpret_cast<void*>(&Hook_SetObjectToFollow), "BSSoundHandle::SetObjectToFollow"));

		g_originalManagerSetPosition = static_cast<ManagerSetPositionFn>(Detour(engine::kAudioManager_SetPosition,
			kManagerSetPositionPrologue, sizeof(kManagerSetPositionPrologue), reinterpret_cast<void*>(&Hook_ManagerSetPosition),
			"BSAudioManager::SetPosition"));

		// One of the two position hooks is enough.
		const bool hasPositionHook = g_originalSetPosition || g_originalManagerSetPosition;

		return g_originalPlay && g_originalPlayAfter && g_originalFadeInPlay && g_originalSetObjectToFollow && hasPositionHook && cacheHookInstalled;
	}

}
