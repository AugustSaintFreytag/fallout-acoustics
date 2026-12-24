#include "reverb/listener.h"

#include "config/settings.h"
#include "engine/addresses.h"
#include "engine/environment.h"
#include "engine/objects.h"
#include "engine/scene.h"
#include "reverb/presets.h"
#include "reverb/space_discovery.h"
#include "reverb/space_measurement.h"
#include "utils/lockable.h"
#include "utils/log.h"
#include "utils/memory.h"

#include <atomic>

namespace sea::reverb {

	using mem::Field;

	namespace {

		// Thread: Main (Read, Write)
		// Thread: Audio (Read)
		std::atomic<std::uint32_t> g_listenerEnvironment{0};  // ANAM, 0 = unknown

		// Thread: Main (Read, Write)
		// Thread: Audio (Read)
		std::atomic<bool> g_listenerInExterior{false};

		// Camera position. Game units.
		//
		// Thread: Main (Write)
		// Thread: Audio (Read)
		Lockable<Vector3> g_listenerPosition;

		void UpdateListenerPosition() {
			Vector3 position;
			Vector3 forward;

			if (!engine::GetCameraTransform(position, forward)) {
				return;
			}

			auto listenerPosition = g_listenerPosition.Lock();
			*listenerPosition = position;
		}

		// Thread: Main
		std::uint32_t g_lastLoggedEnvironment = 0;
		void* g_lastLoggedSpace = nullptr;

	}

	// Updates environment and position of the listener.
	//
	// Thread: Main
	void UpdateListenerEnvironment() {
		void* player = engine::GetPlayer();
		void* cell = engine::GetParentCell(player);

		if (!cell) {
			return;
		}

		const bool isInterior = Field<std::uint8_t>(cell, engine::kCell_Flags) & 1;
		g_listenerInExterior.store(!isInterior, std::memory_order_relaxed);
		UpdateListenerPosition();

		void* space = mem::Global<void*>(engine::kCurrentAcousticSpace);
		const char* source = "current ASPC";

		// If engine has no current acoustic space, acoustic space of the cell is used.
		if (!space) {
			space = engine::GetCellAcousticSpace(cell);
			source = "cell ASPC";
		}

		std::uint32_t environment = 0;

		if (space) {
			environment = Field<std::uint32_t>(space, engine::kAspc_EnvironmentType);
		}

		const bool isFallback = environment == 0 || environment > kNumberOfEnvironments;

		// If no space or space with type `None`, use fallback for cell kind.
		if (isFallback) {
			const config::SpatializationSettings& settings = config::Get().spatialization;

			if (isInterior) {
				environment = settings.interiorFallback;
				source = "interior fallback";
			} else {
				environment = settings.exteriorFallback;
				source = "exterior fallback";
			}
		}

		const bool isSweepComplete = TickSpaceMeasurement();
		const std::uint32_t discoveredEnvironment = DiscoverEnvironment(environment, isFallback, space, cell);

		if (isSweepComplete) {
			ReportSpaceDiscovery(environment, discoveredEnvironment, space, cell);
		}

		if (config::Get().spaceDiscovery.enabled && discoveredEnvironment != environment) {
			environment = discoveredEnvironment;
			source = "Space Discovery";
		}

		g_listenerEnvironment.store(environment, std::memory_order_relaxed);

		if (environment == g_lastLoggedEnvironment && space == g_lastLoggedSpace) {
			return;
		}

		g_lastLoggedEnvironment = environment;
		g_lastLoggedSpace = space;

		if (space) {
			SEA_LOG("[Reverb] Listener Environment: %s (%s %s)", engine::EnvironmentTypeName(environment), source, engine::GetEditorId(space));
		} else {
			SEA_LOG("[Reverb] Listener Environment: %s (%s)", engine::EnvironmentTypeName(environment), source);
		}
	}

	// Returns the environment of the listener, or 0 if unknown.
	//
	// Thread: Any
	std::uint32_t GetListenerEnvironment() {
		return g_listenerEnvironment.load(std::memory_order_relaxed);
	}

	// Checks if the listener is in an exterior cell.
	//
	// Thread: Any
	bool IsListenerInExterior() {
		return g_listenerInExterior.load(std::memory_order_relaxed);
	}

	// Returns the position of the listener in game units.
	//
	// Thread: Any
	Vector3 GetListenerPosition() {
		auto listenerPosition = g_listenerPosition.Lock();

		return *listenerPosition;
	}

}
