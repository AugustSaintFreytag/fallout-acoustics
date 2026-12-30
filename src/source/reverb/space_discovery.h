#pragma once

#include <cstdint>

namespace sea::reverb {

	std::uint32_t DiscoverEnvironment(std::uint32_t environment, bool isFallback, void* space, void* cell);

	void ReportSpaceDiscovery(std::uint32_t environment, std::uint32_t discoveredEnvironment, void* space, void* cell);

}
