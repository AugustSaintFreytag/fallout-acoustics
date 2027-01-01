#pragma once

#include <cstdint>
#include <optional>

namespace sea::radio {

	// A song, voice, or static sound of a placed radio.
	struct PlacedRadioSound {
		float reception = 1.0f;  // [0, 1]
		bool isStatic = false;
		std::int64_t lastPublished = 0;  // Ticks
	};

	bool InstallPlacedRadioHook();

	std::optional<PlacedRadioSound> GetPlacedRadioSound(std::uint32_t soundId);

}
