#include "effects/voice_cover.h"

#include "config/settings.h"
#include "engine/addresses.h"
#include "engine/equipment.h"
#include "engine/objects.h"
#include "engine/sound_flags.h"
#include "utils/memory.h"

#include <atomic>
#include <cstdint>
#include <iterator>
#include <unordered_map>
#include <utility>

namespace sea::effects {

	namespace {

		// Thread: Main (Write)
		// Thread: Audio (Read)
		std::atomic<VoiceCover> g_playerCover = VoiceCover::None;

		// Base form ids of listed equipment with face cover.
		//
		// Thread: Main (Write)
		// Thread: Any (Read)
		std::atomic<const std::unordered_map<std::uint32_t, VoiceCover>*> g_listedFaceCovers{nullptr};

		// Returns the voice cover kind of the given worn armor item.
		VoiceCover ClassifyArmor(const engine::ArmorMap& armor) {
			const std::unordered_map<std::uint32_t, VoiceCover>* listedFaceCovers = g_listedFaceCovers.load(std::memory_order_acquire);

			if (listedFaceCovers) {
				const auto listedFaceCoverEntry = listedFaceCovers->find(engine::GetFormID(armor.armor));

				if (listedFaceCoverEntry != listedFaceCovers->end()) {
					return listedFaceCoverEntry->second;
				}
			}

			if ((armor.slotMask & engine::kBipedSlot_Head) && armor.isPowerArmor) {
				return VoiceCover::Speaker;
			}

			// If item leaves mouth free, like a head-only helmet, cover is None.
			if (!(armor.slotMask & engine::kBipedSlot_Mask)) {
				return VoiceCover::None;
			}

			if (armor.slotMask & (engine::kBipedSlot_Head | engine::kBipedSlot_Hair)) {
				return VoiceCover::Full;
			}

			return VoiceCover::Light;
		}

	}

	// Loads the face cover lists of equipment from config files.
	//
	// Thread: Main
	void LoadFaceCoverLists() {
		// An item listed in more than one section takes the section with the most cover.
		constexpr std::pair<const char*, VoiceCover> kSections[] = {
			{"FaceCoverNone", VoiceCover::None},
			{"FaceCoverLight", VoiceCover::Light},
			{"FaceCoverFull", VoiceCover::Full},
			{"FaceCoverSpeaker", VoiceCover::Speaker},
		};

		auto listedFaceCovers = new std::unordered_map<std::uint32_t, VoiceCover>();

		for (const auto& [section, cover] : kSections) {
			for (const std::uint32_t formId : config::ResolveObjectList(config::kEquipmentFileName, section)) {
				(*listedFaceCovers)[formId] = cover;
			}
		}

		// The previous map is never freed. Reloads are rare and small.
		g_listedFaceCovers.store(listedFaceCovers, std::memory_order_release);
	}

	// Returns a designation for the given voice cover.
	const char* VoiceCoverName(VoiceCover cover) {
		switch (cover) {
		case VoiceCover::Light:
			return "Light";

		case VoiceCover::Full:
			return "Full";

		case VoiceCover::Speaker:
			return "Speaker";

		default:
			return "None";
		}
	}

	// Returns the cover of the given actor and their worn items.
	VoiceCover ClassifySpeaker(void* actor) {
		engine::ArmorMap worn[engine::kBipedAnim_NumberOfSlots];
		const std::size_t count = engine::GetNumberOfEquippedItems(actor, worn, std::size(worn));

		VoiceCover cover = VoiceCover::None;

		for (std::size_t index = 0; index < count; ++index) {
			const VoiceCover itemCover = ClassifyArmor(worn[index]);

			if (itemCover > cover) {
				cover = itemCover;
			}
		}

		return cover;
	}

	// Classifies the player's worn armor for player sounds. 
	// Covers sounds that do not pass through `Actor::VoiceSoundFunction`.
	//
	// Thread: Main (each frame)
	void UpdatePlayerCover() {
		if (!config::Get().vocals.enabled) {
			return;
		}

		g_playerCover = ClassifySpeaker(mem::Global<void*>(engine::kPlayerSingleton));
	}

	// Returns the player's cover from the last frame.
	//
	// Thread: Any
	VoiceCover PlayerCover() {
		return g_playerCover;
	}

	// Returns the sound flags that tag a voice with its cover. 
	// Speaker kind uses the vanilla `Modulated` flag.
	std::uint32_t VoiceCoverFlags(VoiceCover cover) {
		switch (cover) {
		case VoiceCover::Light:
			return engine::kSound_CoverLight;

		case VoiceCover::Full:
			return engine::kSound_CoverFull;

		case VoiceCover::Speaker:
			return engine::kSound_Modulated;

		default:
			return 0;
		}
	}

	// Returns the determined voice cover of a voice from the given sound flags.
	VoiceCover VoiceCoverFromFlags(std::uint32_t soundFlags) {
		// If engine set Modulated, like for intercoms, voice passes through a speaker.
		if (soundFlags & engine::kSound_Modulated) {
			return VoiceCover::Speaker;
		}

		if (soundFlags & engine::kSound_CoverFull) {
			return VoiceCover::Full;
		}

		if (soundFlags & engine::kSound_CoverLight) {
			return VoiceCover::Light;
		}

		return VoiceCover::None;
	}

}
