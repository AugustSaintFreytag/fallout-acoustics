#include "reverb/space_measurement.h"

#include "config/settings.h"
#include "engine/addresses.h"
#include "engine/havok.h"
#include "engine/objects.h"
#include "occlusion/object_lists.h"
#include "occlusion/probe.h"
#include "utils/memory.h"
#include "utils/timing.h"
#include "utils/vector3.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <vector>

namespace sea::reverb {

	using mem::Field;

	namespace {

		constexpr std::size_t kNumberOfWallPairs = 8;
		constexpr std::size_t kNumberOfHeightPairs = 4;

		// Height of the ray origin above origin (feet on ground) of the player, in game units.
		constexpr float kHeadHeight = 112.0f;

		// Distance between width samples along a long space, in game units.
		constexpr float kLongSpaceSampleDistance = 105.0f;

		// Smallest ratio of length to width for a long space.
		constexpr float kMinLongSpaceRatio = 3.0f;

		// Largest height of a low space, in game units.
		constexpr float kMaxLowSpaceHeight = 315.0f;

		// Smallest ratio of length to width for a narrow space.
		constexpr float kMinNarrowSpaceRatio = 2.0f;

		struct RayPair {
			Vector3 direction;
			float length = 0.0f;
			bool isOpen = false;
		};

		// Ring buffer of ray pairs cast in the world.
		//
		// Thread: Main
		std::array<RayPair, kNumberOfWallPairs + kNumberOfHeightPairs> g_rayPairs;
		
		std::size_t g_nextPairIndex = 0;
		std::int64_t g_lastPairTime = 0;

		// Thread: Main
		SpaceMeasurement g_measurement;

		void* g_lastCell = nullptr;

		// Returns the direction of the ray pair at the given index.
		Vector3 PairDirection(std::size_t pairIndex) {
			constexpr float pi = std::numbers::pi_v<float>;

			if (pairIndex < kNumberOfWallPairs) {
				const float angle = pi * static_cast<float>(pairIndex) / static_cast<float>(kNumberOfWallPairs);

				return {std::cos(angle), std::sin(angle), 0.0f};
			}

			const std::size_t heightIndex = pairIndex - kNumberOfWallPairs;

			if (heightIndex == 0) {
				return {0.0f, 0.0f, 1.0f};
			}

			// Tilted pairs keep a single beam or lamp from deciding the height.
			constexpr float tilt = pi / 6.0f;
			const float angle = 2.0f * pi * static_cast<float>(heightIndex) / static_cast<float>(kNumberOfHeightPairs - 1);

			return {std::sin(tilt) * std::cos(angle), std::sin(tilt) * std::sin(angle), std::cos(tilt)};
		}

		// Measures the distance to the nearest wall, floor, or ceiling in the given direction.
		// Returns none if nothing was hit.
		std::optional<float> MeasureDistance(const Vector3& origin, const Vector3& direction) {
			const Vector3 end = origin + direction * config::Get().spaceDiscovery.maxDistance;
			std::vector<engine::RaycastResult> hits;
			int casts = 0;

			occlusion::CastThrough(origin, end, end, hits, casts, false);

			for (const engine::RaycastResult& hit : hits) {
				// If hit has no reference, hit is terrain.
				if (!hit.reference) {
					return Distance(origin, hit.point);
				}

				if (!occlusion::IsOccluderLayer(hit.layer) || occlusion::IsActor(hit.reference)) {
					continue;
				}

				if (occlusion::IsTooSmallToOcclude(hit.reference) || occlusion::IsBlacklistedOccluder(hit.reference)) {
					continue;
				}

				return Distance(origin, hit.point);
			}

			return std::nullopt;
		}

		// Measures the ray pair at the given index.
		void MeasurePair(std::size_t pairIndex, const Vector3& origin) {
			const float maxDistance = config::Get().spaceDiscovery.maxDistance;
			const Vector3 direction = PairDirection(pairIndex);
			const std::optional<float> forwardDistance = MeasureDistance(origin, direction);
			const std::optional<float> backDistance = MeasureDistance(origin, direction * -1.0f);

			RayPair& pair = g_rayPairs[pairIndex];
			pair.direction = direction;
			pair.isOpen = !forwardDistance || !backDistance;
			pair.length = forwardDistance.value_or(maxDistance) + backDistance.value_or(maxDistance);

			if (pairIndex >= kNumberOfWallPairs) {
				pair.length *= direction.z;
			}
		}

		void MeasureAllPairs(const Vector3& origin) {
			for (std::size_t pairIndex = 0; pairIndex < g_rayPairs.size(); ++pairIndex) {
				MeasurePair(pairIndex, origin);
			}

			g_nextPairIndex = 0;
		}

		// Returns the value at the given share of the sorted values, interpolated between neighbouring values.
		float Percentile(std::vector<float> values, float share) {
			std::sort(values.begin(), values.end());

			const float position = share * static_cast<float>(values.size() - 1);
			const std::size_t lowerIndex = static_cast<std::size_t>(position);
			const std::size_t upperIndex = std::min(lowerIndex + 1, values.size() - 1);
			const float fraction = position - static_cast<float>(lowerIndex);

			return values[lowerIndex] + (values[upperIndex] - values[lowerIndex]) * fraction;
		}

		// Measures the length of the stretch around the origin that keeps the given width.
		// Returns 0 if the longest ray pair is too short for a long space.
		float MeasureLongSpaceLength(const Vector3& origin, float width) {
			const auto longestPair = std::max_element(g_rayPairs.begin(), g_rayPairs.begin() + kNumberOfWallPairs, [](const RayPair& left, const RayPair& right) {
				return left.length < right.length;
			});

			if (longestPair->length < width * kMinLongSpaceRatio) {
				return 0.0f;
			}

			constexpr float minWidthShare = 0.6f;
			constexpr float maxWidthShare = 1.6f;
			constexpr float wallMargin = 20.0f;

			const float maxDistance = config::Get().spaceDiscovery.maxDistance;
			const Vector3 pairDirection = longestPair->direction;
			const Vector3 sideDirection = {-pairDirection.y, pairDirection.x, 0.0f};
			float totalLength = 0.0f;

			for (const Vector3& direction : {pairDirection, pairDirection * -1.0f}) {
				// Player may have moved since the pair was cast, so the distance is measured again.
				const float wallDistance = MeasureDistance(origin, direction).value_or(maxDistance);
				float steadyDistance = 0.0f;
				bool isLastSampleSteady = true;

				for (float distance = kLongSpaceSampleDistance; distance < wallDistance - wallMargin; distance += kLongSpaceSampleDistance) {
					const Vector3 sampleOrigin = origin + direction * distance;
					const float leftDistance = MeasureDistance(sampleOrigin, sideDirection).value_or(maxDistance);
					const float rightDistance = MeasureDistance(sampleOrigin, sideDirection * -1.0f).value_or(maxDistance);
					const float sampleWidth = leftDistance + rightDistance;
					const bool isSteady = sampleWidth >= width * minWidthShare && sampleWidth <= width * maxWidthShare;

					// A single sample may fall into a side door, two in a row mean the space has ended.
					if (!isSteady && !isLastSampleSteady) {
						break;
					}

					if (isSteady) {
						steadyDistance = distance;
					}

					isLastSampleSteady = isSteady;
				}

				// If width is steady up to the wall, the stretch ends at the wall.
				if (isLastSampleSteady) {
					steadyDistance = wallDistance;
				}

				totalLength += steadyDistance;
			}

			return totalLength;
		}

		// Calculates the measurement from all ray pairs and the given origin.
		SpaceMeasurement CalculateMeasurement(const Vector3& origin) {
			std::vector<float> wallLengths;
			std::vector<float> heightLengths;
			std::size_t numberOfOpenPairs = 0;

			for (std::size_t pairIndex = 0; pairIndex < g_rayPairs.size(); ++pairIndex) {
				const RayPair& pair = g_rayPairs[pairIndex];

				if (pairIndex < kNumberOfWallPairs) {
					wallLengths.push_back(pair.length);
				} else {
					heightLengths.push_back(pair.length);
				}

				if (pair.isOpen) {
					++numberOfOpenPairs;
				}
			}

			SpaceMeasurement measurement;

			measurement.width = Percentile(wallLengths, 0.25f);
			measurement.length = Percentile(wallLengths, 0.75f);
			measurement.height = Percentile(heightLengths, 0.5f);
			measurement.size = std::cbrt(measurement.width * measurement.length * measurement.height);
			measurement.longSpaceLength = MeasureLongSpaceLength(origin, measurement.width);
			measurement.isLongSpace = measurement.longSpaceLength > 0.0f && measurement.longSpaceLength >= measurement.width * kMinLongSpaceRatio;
			measurement.isLowSpace = !measurement.isLongSpace && measurement.height <= kMaxLowSpaceHeight;
			measurement.isNarrowSpace = measurement.isLowSpace && measurement.length >= measurement.width * kMinNarrowSpaceRatio;
			measurement.openShare = static_cast<float>(numberOfOpenPairs) / static_cast<float>(g_rayPairs.size());
			measurement.isComplete = true;

			return measurement;
		}

	}

	// Updates the measurement of the space around the player. 
	// Returns true after each full sweep.
	//
	// Thread: Main
	bool TickSpaceMeasurement() {
		const config::Settings& settings = config::Get();
		void* player = engine::GetPlayer();
		void* cell = engine::GetParentCell(player);

		const bool isActive = settings.spaceDiscovery.enabled || settings.debug.logSpaceDiscovery || settings.debug.showSpaceDiscovery;
		const bool isInterior = cell && (Field<std::uint8_t>(cell, engine::kCell_Flags) & 1);

		if (!isActive || !isInterior) {
			g_measurement = {};
			g_lastCell = nullptr;

			return false;
		}

		const Vector3 origin = engine::GetPosition(player) + Vector3{0.0f, 0.0f, kHeadHeight};
		const std::int64_t timeNow = timing::Now();

		// If player entered another cell, all ray pairs are measured at once to replace the old space.
		if (cell != g_lastCell) {
			g_lastCell = cell;
			g_lastPairTime = timeNow;
			MeasureAllPairs(origin);
			g_measurement = CalculateMeasurement(origin);

			return true;
		}

		const double pairInterval = settings.spaceDiscovery.sweepInterval * 1000.0 / static_cast<double>(g_rayPairs.size());

		if (timing::TicksToMilliseconds(static_cast<double>(timeNow - g_lastPairTime)) < pairInterval) {
			return false;
		}

		g_lastPairTime = timeNow;
		MeasurePair(g_nextPairIndex, origin);
		g_nextPairIndex = (g_nextPairIndex + 1) % g_rayPairs.size();

		if (g_nextPairIndex != 0) {
			return false;
		}

		g_measurement = CalculateMeasurement(origin);
		return true;
	}

	// Returns the measurement of the last full sweep.
	//
	// Thread: Main
	const SpaceMeasurement& GetSpaceMeasurement() {
		return g_measurement;
	}

}
