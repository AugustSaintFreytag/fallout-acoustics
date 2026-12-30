#include "reverb/space_discovery.h"

#include "config/settings.h"
#include "engine/environment.h"
#include "engine/objects.h"
#include "engine/ui.h"
#include "reverb/space_families.h"
#include "reverb/space_measurement.h"
#include "utils/log.h"
#include "utils/timing.h"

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
		// If the current environment is part of the family, another step is only selected if size clearly passes a limit.
		const SpaceFamilyStep& SelectStep(const SpaceFamily& family, float size, std::size_t lowestIndex, std::size_t highestIndex, std::uint32_t currentEnvironment) {
			const auto selectIndex = [&](float stepSize) {
				std::size_t stepIndex = lowestIndex;

				while (stepIndex < highestIndex && stepSize > family.steps[stepIndex].maxSize) {
					++stepIndex;
				}

				return stepIndex;
			};

			const auto currentStep = std::find_if(family.steps.begin(), family.steps.end(), [currentEnvironment](const SpaceFamilyStep& step) {
				return step.environment == currentEnvironment;
			});

			if (currentStep == family.steps.end()) {
				return family.steps[selectIndex(size)];
			}

			// Margin keeps reverb from flipping back and forth in a space close to a limit.
			constexpr float sizeMargin = 1.15f;
			const std::size_t currentIndex = static_cast<std::size_t>(currentStep - family.steps.begin());
			const std::size_t largerIndex = selectIndex(size / sizeMargin);
			const std::size_t smallerIndex = selectIndex(size * sizeMargin);

			if (largerIndex > currentIndex) {
				return family.steps[largerIndex];
			}

			if (smallerIndex < currentIndex) {
				return family.steps[smallerIndex];
			}

			return *currentStep;
		}

	}

	// Returns the environment for the measured space, based on the given environment.
	//
	// Thread: Main
	std::uint32_t DiscoverEnvironment(std::uint32_t environment, bool isFallback, void* space, void* cell) {
		static void* lastCell = nullptr;
		static std::uint32_t currentEnvironment = 0;  // ANAM, 0 = none
		static std::uint32_t pendingEnvironment = 0;  // ANAM, 0 = none
		static std::int64_t pendingTime = 0;

		const config::SpaceDiscoverySettings& settings = config::Get().spaceDiscovery;
		const SpaceMeasurement& measurement = GetSpaceMeasurement();

		// If cell changed, the previous pick no longer applies and the next pick is taken at once.
		if (cell != lastCell || !measurement.isComplete) {
			lastCell = cell;
			currentEnvironment = 0;
			pendingEnvironment = 0;
		}

		if (!measurement.isComplete) {
			return environment;
		}

		const bool isKeptSpace = settings.preferPlacedSpaces && !isFallback && IsPlacedSpace(space, cell);
		const SpaceFamily* family = FindSpaceFamily(environment);

		// If environment is not up for discovery, environment applies at once and is held when the player leaves.
		if (isKeptSpace || !family) {
			currentEnvironment = environment;
			pendingEnvironment = 0;

			return environment;
		}

		// If ceiling is low, a room preset sounds closer than a stone corridor.
		const bool isLowSpace = family->usesLowSpaceFamily && measurement.isLowSpace;

		if (isLowSpace) {
			family = &kLowSpaceFamily;
		}

		const auto baseStep = std::find_if(family->steps.begin(), family->steps.end(), [environment](const SpaceFamilyStep& step) {
			return step.environment == environment;
		});

		// The low space family may not contain the environment set for the cell.
		const bool hasBaseStep = baseStep != family->steps.end();
		std::size_t lowestIndex = 0;
		std::size_t highestIndex = family->steps.size() - 1;

		// If space is long, unfit small steps are skipped, so a tunnel never becomes a bathroom.
		// An unfit environment set for the cell is kept (e.g. metro cars).
		if (measurement.isLongSpace && hasBaseStep && baseStep->fitsLongSpace) {
			while (!family->steps[lowestIndex].fitsLongSpace) {
				++lowestIndex;
			}
		}

		// If environment was chosen for the cell, upgrades are limited, so a house never becomes a hall.
		if (!isFallback && hasBaseStep) {
			const std::size_t baseIndex = static_cast<std::size_t>(baseStep - family->steps.begin());
			highestIndex = std::min(highestIndex, baseIndex + static_cast<std::size_t>(settings.maxSteps));
		}

		const SpaceFamilyStep& nextStep = SelectStep(*family, measurement.size, lowestIndex, highestIndex, currentEnvironment);
		std::uint32_t nextEnvironment = nextStep.environment;

		// If low space is narrow, space is likely a tunnel with a bend and should keep a stone sound.
		if (isLowSpace && measurement.isNarrowSpace && nextStep.fitsLongSpace) {
			nextEnvironment = kNarrowSpaceEnvironment;
		}

		if (currentEnvironment == 0) {
			currentEnvironment = nextEnvironment;

			return currentEnvironment;
		}

		const std::int64_t timeNow = timing::Now();

		if (nextEnvironment != pendingEnvironment) {
			pendingEnvironment = nextEnvironment;
			pendingTime = timeNow;
		}

		// A new environment has to hold for a while, so a short pass through a doorway does not cut the reverb tail.
		if (timing::TicksToMilliseconds(static_cast<double>(timeNow - pendingTime)) >= settings.holdTime * 1000.0) {
			currentEnvironment = pendingEnvironment;
		}

		return currentEnvironment;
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

		const char* lowSpaceSuffix = "";
		const char* narrowSpaceSuffix = "";

		if (measurement.isLowSpace) {
			lowSpaceSuffix = ", Low Space";
		}

		if (measurement.isNarrowSpace) {
			narrowSpaceSuffix = ", Narrow Space";
		}

		char measurementText[160];
		std::snprintf(measurementText, sizeof(measurementText), "Space %.1f x %.1f x %.1f m, Size %.1f m, Long Space %.1f m, Open %.0f%%%s%s", measurement.width / unitsPerMeter, measurement.length / unitsPerMeter, measurement.height / unitsPerMeter, measurement.size / unitsPerMeter, measurement.longSpaceLength / unitsPerMeter, measurement.openShare * 100.0f, lowSpaceSuffix, narrowSpaceSuffix);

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
