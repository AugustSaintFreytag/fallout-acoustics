// Object lists of `SaintsAcousticsStatics.ini`, listed by editor id of the base form.
//
// `[OcclusionOccluderBlacklist]`: Objects that never occlude sound.
// `[OcclusionEmitterBlacklist]`: Emitters whose sounds are never occluded.
//
// Editor ids resolve to base form ids once the game data is loaded. Most need JohnnyGuitar NVSE.

#include "occlusion/object_lists.h"

#include "config/settings.h"
#include "engine/objects.h"

#include <cstdint>
#include <unordered_set>

namespace sea::occlusion {

	namespace {

		// Blacklist of forms that should not occlude sounds.
		std::unordered_set<std::uint32_t> g_occlusionOccluderBlacklist;

		// Blacklist of forms whose emitted sounds should not be occluded.
		std::unordered_set<std::uint32_t> g_occlusionEmitterBlacklist;

		bool ContainsBaseForm(const std::unordered_set<std::uint32_t>& formIDs, void* reference) {
			if (formIDs.empty() || !reference) {
				return false;
			}

			return formIDs.count(engine::GetFormID(engine::GetBaseForm(reference))) != 0;
		}

	}

	// Reads and resolves both object lists.
	//
	// Thread: Main
	void LoadObjectLists() {
		g_occlusionOccluderBlacklist = config::ResolveObjectList(config::kStaticsFileName, "OcclusionOccluderBlacklist");
		g_occlusionEmitterBlacklist = config::ResolveObjectList(config::kStaticsFileName, "OcclusionEmitterBlacklist");
	}

	// Checks if the base form of the given reference is in the occluder blacklist.
	//
	// Thread: Main
	bool IsBlacklistedOccluder(void* reference) {
		return ContainsBaseForm(g_occlusionOccluderBlacklist, reference);
	}

	// Checks if the base form of the given reference is in the emitter blacklist.
	//
	// Thread: Main
	bool IsExcludedEmitter(void* reference) {
		return ContainsBaseForm(g_occlusionEmitterBlacklist, reference);
	}

}
