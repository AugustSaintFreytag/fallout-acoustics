#include "input/hotkeys.h"

#include "config/settings.h"
#include "debug/occlusion_test.h"
#include "debug/ray_probe.h"
#include "effects/voice_cover.h"
#include "engine/ui.h"
#include "occlusion/object_lists.h"
#include "occlusion/occlusion.h"
#include "radio/reception.h"
#include "reverb/reverb.h"

#include <Windows.h>

namespace sea::input {

	namespace {

		// Thread: Main
		bool g_bypassKeyWasDown = false;
		bool g_rayProbeKeyWasDown = false;
		bool g_occlusionTestKeyWasDown = false;
		bool g_occlusionBypassKeyWasDown = false;
		bool g_reloadKeyWasDown = false;

		bool GameHasFocus() {
			DWORD foregroundProcessId = 0;
			GetWindowThreadProcessId(GetForegroundWindow(), &foregroundProcessId);

			return foregroundProcessId == GetCurrentProcessId();
		}

		// Converts a DirectInput scan code to a virtual key code.
		int ToVirtualKey(int scanCode) {
			UINT code = static_cast<UINT>(scanCode);

			// DIK codes above 0x7F are E0-prefixed (extended) keys like Page Up (0xC9) or Insert (0xD2).
			if (scanCode & 0x80) {
				code = 0xE000 | (scanCode & 0x7F);
			}

			return static_cast<int>(MapVirtualKeyW(code, MAPVK_VSC_TO_VK_EX));
		}

		// Checks if the given key was pressed on this frame.
		bool WasPressed(int scanCode, bool& keyWasPressedInPriorFrame) {
			const int key = ToVirtualKey(scanCode);
			const bool keyIsPressed = key != 0 && (GetAsyncKeyState(key) & 0x8000) != 0 && GameHasFocus();
			const bool keyIsPressedInThisFrame = keyIsPressed && !keyWasPressedInPriorFrame;

			keyWasPressedInPriorFrame = keyIsPressed;

			return keyIsPressedInThisFrame;
		}

		// Polls the bypass key and toggles the reverb bypass.
		void PollBypassKey() {
			const config::SpatializationSettings& settings = config::Get().spatialization;
			const int bypassKey = settings.bypassKey;

			if (!bypassKey || !settings.enabled) {
				return;
			}

			if (!WasPressed(bypassKey, g_bypassKeyWasDown)) {
				return;
			}

			const bool isReverbActive = reverb::ToggleBypass();

			if (isReverbActive) {
				engine::ShowNotification("Acoustics Processing: ON");
			} else {
				engine::ShowNotification("Acoustics Processing: OFF");
			}
		}

		// Polls the ray probe key and runs the ray probe.
		void PollRayProbeKey() {
			const int rayProbeKey = config::Get().debug.rayProbeKey;

			if (!rayProbeKey) {
				return;
			}

			if (WasPressed(rayProbeKey, g_rayProbeKeyWasDown)) {
				debug::RunRayProbe();
			}
		}

		// Polls the occlusion test key and toggles the test occlusion.
		void PollOcclusionTestKey() {
			const config::DebugSettings& debug = config::Get().debug;

			if (!debug.occlusionTestKey || debug.testOcclusion == 0) {
				return;
			}

			if (!WasPressed(debug.occlusionTestKey, g_occlusionTestKeyWasDown)) {
				return;
			}

			const bool isOcclusionActive = debug::ToggleTestOcclusion();

			if (isOcclusionActive) {
				engine::ShowNotification("Test Occlusion: ON");
			} else {
				engine::ShowNotification("Test Occlusion: OFF");
			}
		}

		// Polls the occlusion bypass key and toggles the occlusion bypass.
		void PollOcclusionBypassKey() {
			const config::OcclusionSettings& settings = config::Get().occlusion;

			if (!settings.bypassKey || !settings.enabled) {
				return;
			}

			if (!WasPressed(settings.bypassKey, g_occlusionBypassKeyWasDown)) {
				return;
			}

			const bool isOcclusionActive = occlusion::ToggleBypass();

			if (isOcclusionActive) {
				engine::ShowNotification("Occlusion: ON");
			} else {
				engine::ShowNotification("Occlusion: OFF");
			}
		}

		// Polls the reload key and reloads the config.
		void PollReloadKey() {
			const int reloadKey = config::Get().debug.reloadKey;

			if (!reloadKey) {
				return;
			}

			if (!WasPressed(reloadKey, g_reloadKeyWasDown)) {
				return;
			}

			config::Reload();
			occlusion::LoadObjectLists();
			effects::LoadFaceCoverLists();
			radio::ApplyWeakSignalRange();
			engine::ShowNotification("Acoustics Settings: Reloaded");
		}

	}

	// Polls all hotkeys and runs the actions of pressed keys.
	//
	// Thread: Main
	void PollHotkeys() {
		PollBypassKey();
		PollOcclusionBypassKey();
		PollRayProbeKey();
		PollOcclusionTestKey();
		PollReloadKey();
	}

}
