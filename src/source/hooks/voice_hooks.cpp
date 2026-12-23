#include "hooks/voice_hooks.h"

#include "config/settings.h"
#include "debug/cover_probe.h"
#include "effects/voice_cover.h"
#include "engine/addresses.h"
#include "utils/log.h"
#include "utils/memory.h"

#include <cstdint>
#include <iterator>

namespace sea::hooks {

	namespace {

		using VoiceModulationCheckFn = bool(__thiscall*)(void* actor);

		// Returns the sound flags for the voice cover of a speaking actor.
		std::uint32_t __fastcall SpeakerCoverFlags(void* actor) {
			const effects::VoiceCover cover = effects::ClassifySpeaker(actor);

			if (config::Get().debug.logVoiceCover) {
				const auto vanillaCheck = reinterpret_cast<VoiceModulationCheckFn>(engine::kVoiceModulationCheck);
				debug::LogVoiceCover(actor, cover, vanillaCheck(actor));
			}

			return effects::VoiceCoverFlags(cover);
		}

		// Function pointer for inline assembly, as inline assembly cannot name a function in a namespace.
		std::uint32_t(__fastcall* g_speakerCoverFlags)(void* actor) = &SpeakerCoverFlags;

		// Hooks the voice modulation check of the engine.
		__declspec(naked) void Hook_VoiceModulationCheck() {
			__asm {
				// ecx = speaking actor, [ebp-0x240] = sound flags of the caller
				call g_speakerCoverFlags
				or dword ptr [ebp - 0x240], eax
				// If the check returns false, the engine does not add the modulated flag.
				xor eax, eax
				ret
			}
		}

	}

	// Installs hooks to apply voice covers to voice lines. Returns false if a hook failed.
	//
	// Thread: Main
	bool InstallVoiceHooks() {
		constexpr std::uint8_t kPlayerSkipBytes[] = {0x75, 0x23};
		constexpr std::uint8_t kNopBytes[] = {0x90, 0x90};

		if (!config::Get().vocals.enabled) {
			return true;
		}

		if (!mem::PatchCall(engine::kVoiceModulationCall, engine::kVoiceModulationCheck, reinterpret_cast<void*>(&Hook_VoiceModulationCheck))) {
			SEA_LOG("Error: Voice modulation check at %08X is not the expected call. Another loaded plugin may have patched the same location.", static_cast<unsigned>(engine::kVoiceModulationCall));

			return false;
		}

		SEA_LOG("Hooks: Actor::VoiceSoundFunction modulation check %08X -> %p", static_cast<unsigned>(engine::kVoiceModulationCheck), &Hook_VoiceModulationCheck);

		// The engine skips the check for the player. Without the skip, player voice lines get a cover as well.
		// Voices of NPCs keep the cover if the patch fails.
		if (!mem::PatchBytes(engine::kVoiceModulationPlayerSkip, kPlayerSkipBytes, kNopBytes, std::size(kNopBytes))) {
			SEA_LOG("Error: Player skip of the voice modulation check at %08X is not the expected jump. Another loaded plugin may have patched the same location.", static_cast<unsigned>(engine::kVoiceModulationPlayerSkip));

			return false;
		}

		SEA_LOG("Hooks: Actor::VoiceSoundFunction player skip at %08X removed", static_cast<unsigned>(engine::kVoiceModulationPlayerSkip));

		return true;
	}

}
