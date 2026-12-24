#pragma once

namespace sea::reverb {

	// Measured dimensions of the imminent space around the player.
	struct SpaceMeasurement {
		float width = 0.0f;  // Game units
		float length = 0.0f;  // Game units
		float height = 0.0f;  // Game units
		float size = 0.0f;  // Space Size, cube root of width, length, and height multiplied, in game units
		float openShare = 0.0f;  // Share of ray pairs with a ray that hit nothing, 0.0 to 1.0
		bool isComplete = false;  // Flag for measurement of all ray pairs
	};

	bool TickSpaceMeasurement();

	const SpaceMeasurement& GetSpaceMeasurement();

}
