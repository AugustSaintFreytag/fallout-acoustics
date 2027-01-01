// xNVSE plugin entry points for Saint's Experimental Acoustics.

#include "nvse/nvse_minimal.h"

#include "config/settings.h"
#include "debug/beeper.h"
#include "debug/cell_probe.h"
#include "debug/cutout_probe.h"
#include "debug/grid_probe.h"
#include "debug/pick_census.h"
#include "debug/sound_probe.h"
#include "effects/voice_cover.h"
#include "engine/holotapes.h"
#include "fixes/barter_caps_sounds.h"
#include "fixes/holotape_duration.h"
#include "fixes/open_close_sounds.h"
#include "hooks/havok_hooks.h"
#include "hooks/request_hooks.h"
#include "hooks/sound_hooks.h"
#include "hooks/voice_hooks.h"
#include "input/hotkeys.h"
#include "occlusion/object_lists.h"
#include "occlusion/occlusion.h"
#include "radio/placed_radios.h"
#include "radio/reception.h"
#include "reverb/listener.h"
#include "utils/log.h"
#include "utils/threads.h"

#include <cstdint>
#include <string>

namespace {

	constexpr const char* kPluginName = "SaintsExperimentalAcoustics";
	constexpr std::uint32_t kPluginVersion = 2;

	// Handles NVSE messages.
	void OnMessage(NVSEMessagingInterface::Message* message) {
		switch (message->type) {
		case NVSEMessagingInterface::kMessage_MainGameLoop:
			sea::threads::RememberMainThread();
			sea::debug::PollAndLogPlayerAcoustics();
			sea::debug::PollGridProbe();
			sea::debug::PollPickCensus();
			sea::debug::PollBeeper();
			sea::debug::PollAudioCutoutProbe();
			sea::reverb::UpdateListenerEnvironment();
			sea::engine::UpdateHolotapeSounds();
			sea::effects::UpdatePlayerCover();
			sea::fixes::UpdateHolotapeDuration();
			sea::occlusion::UpdateOcclusion();
			sea::input::PollHotkeys();
			break;

		case NVSEMessagingInterface::kMessage_DeferredInit:
			sea::occlusion::LoadObjectLists();
			sea::effects::LoadFaceCoverLists();

			// Engine Tweaks patches same calls while plugins load. Reception hook has to follow after.
			if (!sea::radio::InstallReceptionHook()) {
				SEA_LOG("Error: Could not install radio reception hook.");
			}

			if (!sea::radio::InstallPlacedRadioHook()) {
				SEA_LOG("Error: Could not install placed radio hook.");
			}

			// Interiors read signals only once on entry, so range has to be set before first update.
			sea::radio::ApplyWeakSignalRange();

			break;

		case NVSEMessagingInterface::kMessage_PostLoadGame:
			SEA_LOG("Game loaded.");
			sea::debug::ResetPlayerAcoustics();
			sea::debug::ResetAudioCutoutProbe();
			break;

		case NVSEMessagingInterface::kMessage_ExitToMainMenu:
			SEA_LOG("Exited to main menu.");
			sea::debug::ResetPlayerAcoustics();
			break;

		default:
			break;
		}
	}

}

extern "C" {

// Checks if the plugin supports the running game.
__declspec(dllexport) bool NVSEPlugin_Query(const NVSEInterface* nvse, PluginInfo* info) {
	info->infoVersion = PluginInfo::kInfoVersion;
	info->name = kPluginName;
	info->version = kPluginVersion;

	// If loaded by the editor, the plugin stays unloaded.
	if (nvse->isEditor) {
		return false;
	}

	return nvse->runtimeVersion == RUNTIME_VERSION_1_4_0_525;
}

// Loads the plugin and installs all hooks.
__declspec(dllexport) bool NVSEPlugin_Load(NVSEInterface* nvse) {
	sea::threads::RememberMainThread();

	const PluginHandle pluginHandle = nvse->GetPluginHandle();
	const std::string runtimeDirectory = nvse->GetRuntimeDirectory();

	sea::log::Open((runtimeDirectory + "SaintsAcoustics.log").c_str());
	SEA_LOG("Loading %s v%u (xNVSE %08X, runtime %08X).", kPluginName, kPluginVersion, nvse->nvseVersion, nvse->runtimeVersion);

	auto* messaging = static_cast<NVSEMessagingInterface*>(nvse->QueryInterface(kInterface_Messaging));

	if (!messaging || messaging->version < 4 || !messaging->RegisterListener(pluginHandle, "NVSE", OnMessage)) {
		SEA_LOG("Error: Messaging interface is unavailable or defunct.");

		return false;
	}

	sea::config::Load(runtimeDirectory + "Data\\NVSE\\Plugins\\SaintsAcoustics.ini");
	sea::debug::InitializeSoundProbe();

	// A failed hook only disables one feature, so the rest of the plugin still loads.
	if (!sea::hooks::InstallSoundHooks()) {
		SEA_LOG("Error: Could not install sound hooks.");
	}

	if (!sea::hooks::InstallVoiceHooks()) {
		SEA_LOG("Error: Could not install voice modulation hooks.");
	}

	if (!sea::fixes::InstallOpenCloseSoundFix()) {
		SEA_LOG("Error: Could not install open/close sound fix.");
	}

	if (!sea::fixes::InstallBarterCapsSoundFix()) {
		SEA_LOG("Error: Could not install barter caps flag sound fix.");
	}

	if (!sea::hooks::InstallRequestHooks()) {
		SEA_LOG("Error: Could not install all sound request hooks.");
	}

	if (!sea::hooks::InstallHavokHooks()) {
		SEA_LOG("Error: Could not install Havok pick hooks.");
	}

	SEA_LOG("Plugin loaded.");

	return true;
}

}
