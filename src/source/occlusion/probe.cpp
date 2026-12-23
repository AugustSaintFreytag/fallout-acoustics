#include "occlusion/probe.h"

#include "config/settings.h"
#include "engine/addresses.h"
#include "engine/havok.h"
#include "engine/objects.h"
#include "occlusion/object_lists.h"

#include <algorithm>
#include <limits>
#include <vector>

namespace sea::occlusion {

	namespace {

		constexpr int kMaxHitsPerDirection = kMaxCastsPerProbe / 2 - 1;

		constexpr float kStepPastHit = 1.0f;  // Game units

		// Radius around the sound in which hits are ignored.
		constexpr float kSourceIgnoreRadius = 12.0f;  // Game units

		// Maximum distance between a sound and the origin of the emitter.
		constexpr float kEmitterOriginRadius = 8.0f;  // Game units

		// Maximum gap between two occluders of one layer.
		constexpr float kLayerMergeGap = 64.0f;  // Game units

		// Share of `fWallLevel` for a layer made of doors only.
		constexpr float kDoorWeight = 0.5f;

		// Collision layer of the ray, same as the sight ray of the engine's AI.
		constexpr std::uint8_t kRayLayer = engine::kLayer_LineOfSight;

		// Checks if a hit on the given collision layer can occlude.
		bool IsOccluderLayer(std::uint8_t layer) {
			switch (layer) {
				case engine::kLayer_Static:
				case engine::kLayer_AnimStatic:
				case engine::kLayer_Transparent:
				case engine::kLayer_Props:
				case engine::kLayer_Terrain:
				case engine::kLayer_Ground:
					return true;
				// Layer 0 is also the result of a failed layer read.
				default:
					return false;
			}
		}

		bool IsDoor(void* reference) {
			return engine::GetFormType(engine::GetBaseForm(reference)) == engine::kFormType_TESObjectDOOR;
		}

		// Checks if the given reference is too small to occlude.
		bool IsTooSmallToOcclude(void* reference) {
			// If reference is a door, size is ignored, as a closed door fills the whole frame.
			if (IsDoor(reference)) {
				return false;
			}

			const float horizontalSize = OccluderSize(reference);

			// If reference has no usable bounds, reference is kept as an occluder.
			if (horizontalSize <= 0.0f) {
				return false;
			}

			return horizontalSize < config::Get().occlusion.minOccluderSize;
		}

		bool IsActor(void* reference) {
			const std::uint8_t formType = engine::GetFormType(reference);
			bool isActor = formType == engine::kFormType_Character || formType == engine::kFormType_Creature;

			return isActor;
		}

		// Checks if the given reference is the emitter of a sound at the given position.
		bool IsEmitter(void* reference, const Vector3& sound) {
			if (!reference) {
				return false;
			}

			// The engine plays object sounds at the origin of the emitter.
			return Distance(engine::GetPosition(reference), sound) <= kEmitterOriginRadius;
		}

		// Collects all hits between two points, optionally up to the emitter.
		void CastThrough(const Vector3& from, const Vector3& to, const Vector3& sound, std::vector<engine::RaycastResult>& hits, int& casts, bool stopAtEmitter) {
			const Vector3 step = Normalize(to - from) * kStepPastHit;
			const float totalLength = Distance(from, to);
			Vector3 start = from;

			for (int hitIndex = 0; hitIndex <= kMaxHitsPerDirection; ++hitIndex) {
				// All ray layers gave the same hits in tests, so hits are filtered after the cast instead.
				const engine::RaycastResult hit = engine::CastRay(start, to, kRayLayer);
				++casts;

				if (!hit.hit) {
					return;
				}

				hits.push_back(hit);

				if (stopAtEmitter && IsEmitter(hit.reference, sound)) {
					return;
				}

				start = hit.point + step;

				if (Distance(from, start) >= totalLength) {
					return;
				}
			}
		}

		// Returns the weight of the given reference as an occluder.
		float GetOccluderWeight(void* reference) {
			if (IsDoor(reference)) {
				return kDoorWeight;
			}

			return 1.0f;
		}

		// Adds a hit at the given distance to the occluder of the given reference.
		void AddToOccluders(std::vector<Occluder>& occluders, void* reference, float distance, std::uint8_t collisionLayer) {
			for (Occluder& occluder : occluders) {
				if (occluder.reference == reference) {
					occluder.nearDistance = std::min(occluder.nearDistance, distance);
					occluder.farDistance = std::max(occluder.farDistance, distance);

					return;
				}
			}

			occluders.push_back({reference, collisionLayer, distance, distance, GetOccluderWeight(reference)});
		}

		// Merges occluders in close proximity into layers.
		std::vector<OcclusionLayer> MergeOccluders(std::vector<Occluder>& occluders) {
			std::sort(occluders.begin(), occluders.end(), [](const Occluder& left, const Occluder& right) {
				return left.nearDistance < right.nearDistance;
			});

			std::vector<OcclusionLayer> layers;

			for (const Occluder& occluder : occluders) {
				// Seams, back-to-back walls, and doors in frames count as one layer.
				// Back-to-back kit walls were seen 48 units apart along the ray.
				if (layers.empty() || occluder.nearDistance > layers.back().farDistance + kLayerMergeGap) {
					layers.push_back({{}, occluder.nearDistance, occluder.farDistance, 0.0f});
				}

				OcclusionLayer& layer = layers.back();

				layer.farDistance = std::max(layer.farDistance, occluder.farDistance);
				layer.weight = std::max(layer.weight, occluder.weight);
				layer.occluders.push_back(occluder);
			}

			return layers;
		}

		// Inserts a terrain layer into layers sorted by distance.
		void InsertTerrainLayer(std::vector<OcclusionLayer>& layers, const Occluder& terrain) {
			const auto position = std::find_if(layers.begin(), layers.end(), [&terrain](const OcclusionLayer& layer) {
				return layer.nearDistance > terrain.nearDistance;
			});

			layers.insert(position, {{terrain}, terrain.nearDistance, terrain.farDistance, terrain.weight});
		}

	}

	// Returns the horizontal size of the given reference in game units.
	float OccluderSize(void* reference) {
		const Vector3 boundsSize = engine::GetBoundsSize(engine::GetBaseForm(reference));
		const float horizontalSize = std::max(boundsSize.x, boundsSize.y);

		if (horizontalSize > 0.0f) {
			return horizontalSize * engine::GetScale(reference);
		}

		// Forms can lack object bounds, so the world bound is the fallback.
		Vector3 center;
		float radius = 0.0f;

		if (!engine::GetWorldBound(reference, center, radius)) {
			return 0.0f;
		}

		return radius * 2.0f;
	}

	// Probes physical layers between listener and sound.
	//
	// Thread: Main
	ProbeResult ProbeOcclusion(const Vector3& listener, const Vector3& source, void* knownEmitter) {
		ProbeResult result;

		if (!IsEmitter(knownEmitter, source)) {
			knownEmitter = nullptr;
		}

		if (IsExcludedEmitter(knownEmitter)) {
			result.emitter = knownEmitter;
			result.emitterExcluded = true;

			return result;
		}

		Vector3 target = source;
		Vector3 emitterCenter;
		float emitterRadius = 0.0f;

		if (knownEmitter && engine::GetWorldBound(knownEmitter, emitterCenter, emitterRadius)) {
			// Emitter origins can sit inside a wall or under the floor.
			target = emitterCenter;
		}

		std::vector<engine::RaycastResult> hits;

		CastThrough(listener, target, source, hits, result.casts, true);
		CastThrough(target, listener, source, hits, result.casts, false);

		float emitterDistance = std::numeric_limits<float>::max();  // Game units from listener to nearest emitter hit

		for (const engine::RaycastResult& hit : hits) {
			if (!IsEmitter(hit.reference, source)) {
				continue;
			}

			const float distance = Distance(listener, hit.point);

			if (distance < emitterDistance) {
				emitterDistance = distance;
				result.emitter = hit.reference;
			}
		}

		// Rays to the center can miss the emitter's collision.
		if (!result.emitter) {
			result.emitter = knownEmitter;
		}

		if (IsExcludedEmitter(result.emitter)) {
			result.emitterExcluded = true;
			return result;
		}

		std::vector<Occluder> occluders;
		bool hasTerrain = false;
		Occluder terrain;
		terrain.nearDistance = std::numeric_limits<float>::max();

		for (const engine::RaycastResult& hit : hits) {
			const float distance = Distance(listener, hit.point);

			// If hit is close to the sound or past the emitter, hit is part of the source and ignored.
			// Hits close to the sound are the surface below or behind the source.
			if (Distance(hit.point, target) <= kSourceIgnoreRadius || distance > emitterDistance) {
				continue;
			}

			// Terrain handling
			if (!hit.reference) {
				if (distance < terrain.nearDistance) {
					terrain.nearDistance = distance;
					terrain.farDistance = distance;
					terrain.collisionLayer = hit.layer;
				}

				hasTerrain = true;
				continue;
			}

			if (!IsOccluderLayer(hit.layer)) {
				continue;
			}

			if (IsActor(hit.reference) || IsEmitter(hit.reference, source) || IsTooSmallToOcclude(hit.reference)) {
				continue;
			}

			if (IsBlacklistedOccluder(hit.reference)) {
				continue;
			}

			AddToOccluders(occluders, hit.reference, distance, hit.layer);
		}

		result.layers = MergeOccluders(occluders);

		if (hasTerrain) {
			InsertTerrainLayer(result.layers, terrain);
		}

		for (const OcclusionLayer& layer : result.layers) {
			result.weight += layer.weight;
		}

		return result;
	}

}
