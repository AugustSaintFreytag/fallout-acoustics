#pragma once

#include <cstdint>
#include <limits>
#include <vector>

namespace sea::reverb {

	// An environment and the largest space size for the environment.
	struct SpaceFamilyStep {
		std::uint32_t environment = 0;  // ANAM
		float maxSize = 0.0f;  // Game units
		bool fitsLongSpace = true;  // Flag for environments that suit corridors and tunnels
	};

	// A group of related environments, sorted from small to large.
	struct SpaceFamily {
		std::vector<std::uint32_t> baseEnvironments;  // ANAM
		std::vector<SpaceFamilyStep> steps;
		bool usesLowSpaceFamily = false;  // Flag for families replaced by the low space family in low spaces
	};

	// Environment for narrow spaces.
	constexpr std::uint32_t kNarrowSpaceEnvironment = 7;  // ANAM, StoneRoom

	// Acoustic space family for low spaces: Bathroom, SmallRoom, MediumRoom
	inline const SpaceFamily kLowSpaceFamily = {
		{},
		{
			{5, 280.0f, false},
			{25, 490.0f},
			{26, std::numeric_limits<float>::infinity()},
		},
	};

	// Acoustic space family presets
	inline const std::vector<SpaceFamily> kSpaceFamilies = {
		// SmallRoom, MediumRoom, LargeRoom, MediumHall, LargeHall
		{
			{25, 26, 27, 28, 29},
			{
				{25, 490.0f},
				{26, 980.0f},
				{27, 1680.0f},
				{28, 2730.0f},
				{29, std::numeric_limits<float>::infinity()},
			},
		},
		// Bathroom, StoneCorridor, Quarry
		{
			{5, 15, 20},
			{
				{5, 350.0f, false},
				{15, 1050.0f},
				{20, std::numeric_limits<float>::infinity()},
			},
			true,
		},
		// Room, MediumRoom, LargeRoom
		{
			{4},
			{
				{4, 350.0f},
				{26, 980.0f},
				{27, std::numeric_limits<float>::infinity()},
			},
		},
		// Bathroom, StoneCorridor, Auditorium, Hangar
		{
			{8, 12},
			{
				{5, 350.0f, false},
				{15, 1190.0f},
				{8, 2310.0f},
				{12, std::numeric_limits<float>::infinity()},
			},
			true,
		},
	};

}
