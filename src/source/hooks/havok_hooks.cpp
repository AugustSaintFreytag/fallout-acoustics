#include "hooks/havok_hooks.h"

#include "config/settings.h"
#include "debug/pick_census.h"
#include "engine/addresses.h"
#include "engine/havok.h"
#include "utils/log.h"
#include "utils/memory.h"

#include <intrin.h>

#include <cstdint>

namespace sea::hooks {

	namespace {

		using PickObjectFn = bool(__thiscall*)(void* world, void* pickData);

		// One original per vtable, as another plugin may have patched only one vtable.
		PickObjectFn g_originalWorldPick = nullptr;
		PickObjectFn g_originalWorldMPick = nullptr;

		// Hooks engine picks of `bhkWorld`.
		bool __fastcall Hook_WorldPick(void* world, void* /*edx*/, void* pickData) {
			if (!engine::IsInsidePluginCast()) {
				// `_ReturnAddress` must be read in the hook itself.
				debug::OnEnginePick(reinterpret_cast<std::uintptr_t>(_ReturnAddress()));
			}

			return g_originalWorldPick(world, pickData);
		}

		// Hooks engine picks of `bhkWorldM`.
		bool __fastcall Hook_WorldMPick(void* world, void* /*edx*/, void* pickData) {
			if (!engine::IsInsidePluginCast()) {
				debug::OnEnginePick(reinterpret_cast<std::uintptr_t>(_ReturnAddress()));
			}

			return g_originalWorldMPick(world, pickData);
		}

		// Redirects the pick slot of a vtable to the given hook. Returns the original function.
		PickObjectFn PatchPickSlot(std::uintptr_t vtable, void* hook, const char* name) {
			auto* original = static_cast<PickObjectFn>(mem::PatchPointer(vtable + engine::kWorldVtbl_PickObject, hook));

			SEA_LOG("Hooks: %s::PickObject %p -> %p", name, original, hook);

			return original;
		}

	}

	// Installs hooks for engine picks. Returns false if a hook failed.
	//
	// Thread: Main
	bool InstallHavokHooks() {
		if (!config::Get().debug.probePickThreads) {
			return true;
		}

		g_originalWorldPick = PatchPickSlot(engine::kVtbl_bhkWorld, reinterpret_cast<void*>(&Hook_WorldPick), "bhkWorld");
		g_originalWorldMPick = PatchPickSlot(engine::kVtbl_bhkWorldM, reinterpret_cast<void*>(&Hook_WorldMPick), "bhkWorldM");

		return g_originalWorldPick && g_originalWorldMPick;
	}

}
