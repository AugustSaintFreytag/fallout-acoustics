#include "reverb/space_discovery.h"

#include "config/settings.h"
#include "engine/environment.h"
#include "engine/objects.h"
#include "engine/ui.h"
#include "reverb/space_families.h"
#include "reverb/space_measurement.h"
#include "utils/log.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace sea::reverb {

	namespace {

		// Checks if the given acoustic space is placed inside the cell.
		bool IsPlacedSpace(void* space, void* cell) {
			return space && space != engine::GetCellAcousticSpace(cell);
		}

		// Returns the acoustic space family of the given environment, or null if there is none.
		const SpaceFamily* FindSpaceFamily(std::uint32_t environment) {
			for (const SpaceFamily& family : kSpaceFamilies) {
				const auto& baseEnvironments = family.baseEnvironments;

				if (std::find(baseEnvironments.begin(), baseEnvironments.end(), environment) != baseEnvironments.end()) {
					return &family;
				}
			}

			return nullptr;
		}

		// Selects the step for the given Space Size, between the lowest and highest step index.
		const SpaceFamilyStep& SelectStep(const SpaceFamily& family, float size, std::size_t lowestIndex, std::size_t highestIndex) {
			std::size_t stepIndex = lowestIndex;

			while (stepIndex < highestIndex && size > family.steps[stepIndex].maxSize) {
				++stepIndex;
			}

			return family.steps[stepIndex];
		}

	}

	// Returns the environment for the measured space, based on the given environment.
	//
	// Thread: Main
	std::uint32_t DiscoverEnvironment(std::uint32_t environment, bool isFallback, void* space, void* cell) {
		const config::SpaceDiscoverySettings& settings = config::Get().spaceDiscovery;
		const SpaceMeasurement& measurement = GetSpaceMeasurement();

		if (!measurement.isComplete) {
			return environment;
		}

		if (settings.preferPlacedSpaces && !isFallback && IsPlacedSpace(space, cell)) {
			return environment;
		}

		const SpaceFamily* family = FindSpaceFamily(environment);

		if (!family) {
			return environment;
		}

		const auto baseStep = std::find_if(family->steps.begin(), family->steps.end(), [environment](const SpaceFamilyStep& step) {
			return step.environment == environment;
		});

		const std::size_t baseIndex = static_cast<std::size_t>(baseStep - family->steps.begin());
		std::size_t lowestIndex = 0;
		std::size_t highestIndex = family->steps.size() - 1;

		// If space is long, unfit small steps are skipped, so a tunnel never becomes a bathroom.
		// An unfit environment set for the cell is kept (e.g. metro cars).
		if (measurement.isLongSpace && baseStep->fitsLongSpace) {
			while (!family->steps[lowestIndex].fitsLongSpace) {
				++lowestIndex;
			}
		}

		// If environment was chosen for the cell, upgrades are limited, so a house never becomes a hall.
		if (!isFallback) {
			highestIndex = std::min(highestIndex, baseIndex + static_cast<std::size_t>(settings.maxSteps));
		}

		return SelectStep(*family, measurement.size, lowestIndex, highestIndex).environment;
	}

	// Reports the measured space and the discovered environment.
	//
	// Thread: Main
	void ReportSpaceDiscovery(std::uint32_t environment, std::uint32_t discoveredEnvironment, void* space, void* cell) {
		constexpr float unitsPerMeter = 70.0f;

		const config::Settings& settings = config::Get();
		const SpaceMeasurement& measurement = GetSpaceMeasurement();
		const char* spaceName = "No Space";
		const char* placedSuffix = "";

		if (space) {
			spaceName = engine::GetEditorId(space);
		}

		if (IsPlacedSpace(space, cell)) {
			placedSuffix = ", Placed";
		}

		char measurementText[128];
		std::snprintf(measurementText, sizeof(measurementText), "Space %.1f x %.1f x %.1f m, Size %.1f m, Long Space %.1f m, Open %.0f%%", measurement.width / unitsPerMeter, measurement.length / unitsPerMeter, measurement.height / unitsPerMeter, measurement.size / unitsPerMeter, measurement.longSpaceLength / unitsPerMeter, measurement.openShare * 100.0f);

		char environmentText[192];
		std::snprintf(environmentText, sizeof(environmentText), "%s (%s%s) -> %s", engine::EnvironmentTypeName(environment), spaceName, placedSuffix, engine::EnvironmentTypeName(discoveredEnvironment));

		if (settings.debug.logSpaceDiscovery) {
			SEA_LOG("[Space] %s, %s", measurementText, environmentText);
		}

		if (!settings.debug.showSpaceDiscovery) {
			return;
		}

		// Engine only extends the duration of changed text, append space to every other one to inval.
		static bool hasTrailingSpace = false;
		hasTrailingSpace = !hasTrailingSpace;

		if (hasTrailingSpace) {
			std::strncat(measurementText, " ", sizeof(measurementText) - std::strlen(measurementText) - 1);
			std::strncat(environmentText, " ", sizeof(environmentText) - std::strlen(environmentText) - 1);
		}

		// Force text to show longer than last tick.
		const float duration = settings.spaceDiscovery.sweepInterval + 1.0f;

		engine::ShowDebugText(measurementText, 20.0f, 200.0f, duration);
		engine::ShowDebugText(environmentText, 20.0f, 230.0f, duration);
	}

}
