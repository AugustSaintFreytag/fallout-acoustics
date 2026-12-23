#include "fixes/open_close_sounds.h"

#include "config/settings.h"
#include "engine/addresses.h"
#include "engine/objects.h"
#include "utils/log.h"
#include "utils/memory.h"

#include <cstdint>

namespace sea::fixes {

	using mem::Field;

	namespace {

		using PlayFn = bool(__thiscall*)(void* handle, bool loop);
		using SetVolumeFn = bool(__thiscall*)(void* handle, float volume);

		constexpr int kMaxControllers = 16;

		// Mutes the sound of the given handle.
		void Mute(void* handle) {
			// Volume is queued before the play message, so the engine still plays and frees the sound as usual.
			reinterpret_cast<SetVolumeFn>(engine::kSoundHandle_SetVolume)(handle, 0.0f);
		}

		bool Play(void* handle, bool loop) {
			return reinterpret_cast<PlayFn>(engine::kSoundHandle_Play)(handle, loop);
		}

		void LogMuted(const char* kind, void* reference) {
			if (!config::Get().debug.logSoundPlay) {
				return;
			}

			SEA_LOG("[OpenClose] Muted the 2D %s sound of %08X '%s'.", kind, engine::GetFormId(reference), engine::GetEditorId(engine::GetBaseForm(reference)));
		}

		// Checks if a reference has a loaded model with open/close animations.
		bool HasControllerManager(void* reference) {
			void* renderState = Field<void*>(reference, engine::kRefr_RenderState);

			if (!renderState) {
				return false;
			}

			void* rootNode = Field<void*>(renderState, engine::kRenderState_RootNode);

			if (!rootNode) {
				return false;
			}

			void* controller = Field<void*>(rootNode, engine::kNiObjectNET_Controller);

			for (int index = 0; controller && index < kMaxControllers; ++index) {
				if (Field<std::uintptr_t>(controller, 0) == engine::kVtbl_NiControllerManager) {
					return true;
				}

				controller = Field<void*>(controller, engine::kTimeController_Next);
			}

			return false;
		}

		// Plays the open/close sound of a door, muted if the player opened the door.
		bool __fastcall OpenCloseSoundPlay(void* handle, void* actionRef, bool loop, void* door) {
			if (actionRef && actionRef == engine::GetPlayer()) {
				Mute(handle);
				LogMuted("door", door);
			}

			return Play(handle, loop);
		}

		// Plays the open/close sound of a container, muted if the container is animated.
		bool __fastcall ContainerMenuSoundPlay(void* handle, void* container, bool loop) {
			void* baseForm = engine::GetBaseForm(container);

			if (engine::GetFormType(baseForm) == engine::kFormType_TESObjectCONT && HasControllerManager(container)) {
				Mute(handle);
				LogMuted("container", container);
			}

			return Play(handle, loop);
		}

		// Function pointers for inline assembly, as inline assembly cannot name a function in a namespace.
		bool(__fastcall* g_openCloseSoundPlay)(void* handle, void* actionRef, bool loop, void* door) = &OpenCloseSoundPlay;
		bool(__fastcall* g_containerMenuSoundPlay)(void* handle, void* container, bool loop) = &ContainerMenuSoundPlay;

		// Hooks the play call for open/close sounds of doors.
		__declspec(naked) void Hook_OpenCloseSoundPlay() {
			__asm {
				// ebp is still the frame of `HandleActivate`.
				// ecx = handle, [esp+4] = loop, [ebp+8] = activated door, [ebp+0xC] = action reference
				push dword ptr [ebp + 8]
				push dword ptr [esp + 8]
				mov edx, dword ptr [ebp + 0xC]
				call g_openCloseSoundPlay
				ret 4
			}
		}

		// Hooks the play call for open/close sounds of containers.
		__declspec(naked) void Hook_ContainerMenuSoundPlay() {
			__asm {
				// ecx = handle, [esp+4] = loop, [ebp+8] = container reference
				mov edx, dword ptr [ebp + 8]
				push dword ptr [esp + 4]
				call g_containerMenuSoundPlay
				ret 4
			}
		}

		// Redirects a play call to the given hook.
		// Returns false if the call is not the expected call.
		bool PatchPlayCall(std::uintptr_t callAddress, void* hook, const char* name) {
			if (!mem::PatchCall(callAddress, engine::kSoundHandle_Play, hook)) {
				SEA_LOG("Error: Sound call for '%s' at %08X is not the expected call. Another loaded plugin may have patched the same location.", name, static_cast<unsigned>(callAddress));

				return false;
			}

			SEA_LOG("Hooks: Sound call for '%s' as %08X -> %p", name, static_cast<unsigned>(callAddress), hook);

			return true;
		}

	}

	// Installs hooks to mute duplicate open/close sounds of doors and containers.
	// Returns false if a hook failed.
	//
	// Thread: Main
	bool InstallOpenCloseSoundFix() {
		if (!config::Get().fixes.openCloseSounds) {
			return true;
		}

		// Every door with a sound animates, except load doors. Load doors take another path and keep the 2D sound.
		// Background in `docs/10 History.md`, "Open/Close Sound Fix".
		const bool doorPatched = PatchPlayCall(engine::kOpenCloseSoundPlayCall, reinterpret_cast<void*>(&Hook_OpenCloseSoundPlay), "Door open/close");
		const bool containerPatched = PatchPlayCall(engine::kContainerMenuSoundPlayCall, reinterpret_cast<void*>(&Hook_ContainerMenuSoundPlay), "Container menu");

		return doorPatched && containerPatched;
	}

}
