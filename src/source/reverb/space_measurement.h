#pragma once

namespace sea::reverb {

	// Measured dimensions of the imminent space around the player.
	struct SpaceMeasurement {
		float width = 0.0f;  // Game units
		float length = 0.0f;  // Game units
		float height = 0.0f;  // Game units
		float size = 0.0f;  // Space Size, cube root of width, length, and height multiplied, in game units
		float longSpaceLength = 0.0f;  // Length of the stretch with steady width, 0 if too short for a long space, in game units
		float openShare = 0.0f;  // Share of ray pairs with a ray that hit nothing, 0.0 to 1.0
		bool isLongSpace = false;  // Flag for corridor or tunnel shape
		bool isLowSpace = false;  // Flag for low ceiling, without long spaces
		bool isNarrowSpace = false;  // Flag for low spaces much longer than wide
		bool isComplete = false;  // Flag for measurement of all ray pairs
	};

	bool TickSpaceMeasurement();

	const SpaceMeasurement& GetSpaceMeasurement();

}
