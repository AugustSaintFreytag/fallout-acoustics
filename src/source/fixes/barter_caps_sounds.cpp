#include "fixes/barter_caps_sounds.h"

#include "engine/addresses.h"
#include "utils/log.h"
#include "utils/memory.h"

#include <cstdint>
#include <iterator>

namespace sea::fixes {

	namespace {

		constexpr std::uint8_t kEngineFlagsPush[] = {0x68, 0x01, 0x01, 0x00, 0x00};  // push 0x101 (2D, OneShot)
		constexpr std::uint8_t kSystemFlagsPush[] = {0x68, 0x21, 0x01, 0x00, 0x00};  // push 0x121 (2D, System, OneShot)

		static_assert(std::size(kEngineFlagsPush) == std::size(kSystemFlagsPush));

		// Patches caps sound flags at the given address to include the system flag.
		// Returns false if the current flags are unexpected.
		bool PatchCapsSoundFlags(std::uintptr_t pushAddress, const char* name) {
			if (!mem::PatchBytes(pushAddress, kEngineFlagsPush, kSystemFlagsPush, std::size(kSystemFlagsPush))) {
				SEA_LOG("Error: Sound flags for '%s' at %08X are not the expected flags. Another loaded plugin may have patched the same location.", name, static_cast<unsigned>(pushAddress));

				return false;
			}

			SEA_LOG("Hooks: Sound flags for '%s' at %08X include the system flag", name, static_cast<unsigned>(pushAddress));

			return true;
		}

	}

	// Installs patches to play barter caps sounds as system sounds.
	// Returns false if a patch failed.
	//
	// Thread: Main
	bool InstallBarterCapsSoundFix() {
		const bool capsUpPatched = PatchCapsSoundFlags(engine::kBarterCapsUpSoundFlagsPush, "Barter caps up");
		const bool capsDownPatched = PatchCapsSoundFlags(engine::kBarterCapsDownSoundFlagsPush, "Barter caps down");

		return capsUpPatched && capsDownPatched;
	}

}
