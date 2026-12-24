#include "engine/ui.h"

#include "engine/addresses.h"

#include <cstdint>

namespace sea::engine {

	// Shows the given message text as a corner message.
	//
	// Thread: Main
	void ShowNotification(const char* message) {
		using QueueUIMessageFn = bool(__cdecl*)(const char* message, std::uint32_t emotion, const char* ddsPath, const char* soundName, float seconds, bool maybeNextToDisplay);

		const auto queueUIMessage = reinterpret_cast<QueueUIMessageFn>(kQueueUIMessage);
		queueUIMessage(message, 0, nullptr, nullptr, 2.0f, false);
	}

	// Shows debug text at the given screen position for a duration in seconds.
	//
	// Thread: Main
	void ShowDebugText(const char* text, float x, float y, float duration) {
		using GetSingletonFn = void*(__cdecl*)(bool create);
		using PrintFn = int(__thiscall*)(void* debugText, const char* text, float x, float y, std::uint32_t alignment, int line, float duration, int font, const void* color);

		constexpr std::uint32_t alignLeft = 1;
		constexpr int allLines = -1;
		constexpr int defaultFont = 0;

		void* debugText = reinterpret_cast<GetSingletonFn>(kDebugText_GetSingleton)(true);

		if (!debugText) {
			return;
		}

		const auto print = reinterpret_cast<PrintFn>(kDebugText_Print);
		print(debugText, text, x, y, alignLeft, allLines, duration, defaultFont, nullptr);
	}

}
