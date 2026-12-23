#pragma once

#include "utils/vector3.h"

#include <cstdint>
#include <string>
#include <vector>

namespace sea::occlusion {

	struct LiveSound {
		std::uint32_t soundId = 0;
		Vector3 position;
		float maxDistance = 0.0f;  // Game units, engine attenuation range
	};

	void PublishSound(std::uint32_t soundId, const Vector3& position, float maxDistance, const char* path);

	bool GetTarget(std::uint32_t soundId, std::int32_t& occlusionMillibels);

	std::vector<LiveSound> CollectSounds();

	void SetTarget(std::uint32_t soundId, std::int32_t occlusionMillibels);

	std::string GetPath(std::uint32_t soundId);

}
