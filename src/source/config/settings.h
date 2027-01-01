#pragma once

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace sea::config {

	// Name of the config file with lists of statics by editor id.
	constexpr const char* kStaticsFileName = "SaintsAcousticsStatics.ini";

	// Name of the config file with lists of equipment by editor id.
	constexpr const char* kEquipmentFileName = "SaintsAcousticsEquipment.ini";

	// Send level in dB at and below which a sound gets no FX slot.
	constexpr float kSendOff = -100.0f;

	// Properties for levels and distance attenuation of sound sources.
	struct SourceSettings {
		// Levels in dB, [-100, +10]. 0 = unchanged.
		float radioLevel = 0.0f;  // Radios placed in the world
		float ambienceLevel = 0.0f;  // Region sounds and sounds in `sound\fx\amb\`
		float explosionsLevel = 0.0f;  // Sounds in `sound\fx\fx\explosion\`

		// Factor on the min and max attenuation distance of each 3D sound. 2.0 = sounds carry twice as far.
		float attenuationFactor = 1.0f;
	};

	// A set of reverb send levels for sound categories, in dB.
	struct SendLevels {
		float voice3D = 0.0f;	// NPCs and player
		float voice2D = -3.0f;	// NPCs in dialogue
		float weapons = 0.0f;	// Gunshots, reloads, jams
		float footsteps = -6.0f; // NPC and player footsteps
		float loops3D = -6.0f;	// Object ambient sounds
		float loops2D = kSendOff;	// Room tone, UI
		float region = kSendOff;	// Ambience, wind, weather
		float radio3D = 0.0f;	// Radio in world
		float radio2D = kSendOff;  // Radio in Pip-Boy, holotapes
		float default3D = 0.0f;	// Fallback
		float default2D = 0.0f; // Fallback
	};

	// Properties for reception-based radio distortion.
	struct RadioSettings {
		// Enable distortion for radio signals based on reception.
		bool receptionEffect = true;

		// Level of distorted signal at weak reception, in dB, [-48, +12].
		float receptionDistortion = 0.0f;

		// Extra level of static at weak reception, in dB, [-48, +12].
		float receptionStatic = 0.0f;

		// Strength of random drift at weak reception, [0, 1].
		float receptionFading = 1.0f;

		// Outer share of station range with dropping signal, [0, 1]. 0 = vanilla.
		float weakSignalRange = 0.35f;
	};

	// Properties for reverb: listener environment, wet level, and send levels.
	struct SpatializationSettings {
		// Toggles all reverb processing.
		bool enabled = true;

		// Final output of all reverb (in dB). Output volume of FX slots 0 and 2.
		float wetLevel = 0.0f;

		// Key that toggles the reverb bypass. DirectInput scan code (DIK_END), 0 = no key
		int bypassKey = 0xCF;

		std::uint32_t interiorFallback = 26;  // ANAM for an interior without an acoustic space (MediumRoom)
		std::uint32_t exteriorFallback = 18;  // ANAM for an exterior without an acoustic space (City)

		SendLevels sends;
	};

	// Properties for acoustic space discovery.
	struct SpaceDiscoverySettings {
		// Lets reverb follow auto-discovered environment.
		bool enabled = false;

		float sweepInterval = 0.5f;  // Seconds to measure all ray pairs once
		float maxDistance = 4096.0f;  // Game units. Length of each ray.
		float holdTime = 1.0f;  // Seconds a new environment has to hold before the switch

		int maxSteps = 2;

		// Keeps the environment of acoustic spaces placed inside a cell.
		bool preferPlacedSpaces = true;
	};

	// Properties for sound occlusion values.
	struct OcclusionSettings {
		bool enabled = false;

		// High-frequency attenuation of one wall layer between listener and sound, in dB.
		float wallLevel = 12.0f;

		// Highest attenuation of all wall layers together, in dB.
		float maxOcclusion = 60.0f;

		// Share of occlusion applied to low frequencies.
		float lfRatio = 0.25f;

		// Share of occlusion applied to the reverb send.
		float roomRatio = 1.0f;

		float maxDistance = 4096.0f;  // Game units. Sounds further away are not probed.
		
		float minOccluderSize = 128.0f;  // Game units. Smaller references never occlude, except doors.

		int rayBudget = 64;  // Casts per frame
		
		float refreshInterval = 0.1f;  // Seconds between probes of the same sound

		// Seconds for rising occlusion to reach 95% of the target.
		float attackTime = 0.06f;

		// Seconds for falling occlusion to reach 95% of the target.
		float releaseTime = 0.25f;

		int bypassKey = 0;  // DirectInput scan code, 0 = unbound

		// Cutoff of underwater muffling. 0 = off.
		float underwaterCutoff = 350.0f;  // Hz, [200, 800]
	};

	// Properties for loud sounds like gunfire and explosions.
	struct ImpactSettings {
		bool deverb = false;

		float keepFraction = 0.5f;  // Of the sound length, (0, 1]
		float fadeThreshold = 3.0f;  // dB below the peak. Fade starts once the level stays below.
		float maxFadeDelay = 0.25f;  // Seconds after the peak
		float decayRate = 120.0f;  // dB per second
		float repeatRejectLevel = 6.0f;  // dB below the peak. A later peak at this level counts as another shot.

		// Second reverb (FX slot 2) for gunfire and explosions in exteriors, derived from the listener environment preset.
		bool exteriorTail = false;
		float tailDecayFactor = 2.0f;
		float tailReflectionsDelay = 0.1f;  // Seconds, added
		float tailDiffusionFactor = 0.5f;
		float tailHFRatioFactor = 0.7f;
		float tailLateLevel = 12.0f;  // dB, added to the late reverb level

		// Send into the tail by distance between listener and sound. 2D sounds use the near level.
		float tailNearSend = -9.0f;  // dB
		float tailFarSend = 0.0f;  // dB
		float tailNearDistance = 1024.0f;  // Game units
		float tailFarDistance = 8192.0f;  // Game units

		// Toggles the threshold shift, a lower level during continuous gunfire of the player.
		bool thresholdShift = false;
		float thresholdShiftAttack = 0.5f;  // Seconds of continuous gunfire to reach full attenuation
		float thresholdShiftSustain = 0.25f;  // Seconds after gunfire stopped until the decay starts
		float thresholdShiftDecay = 1.0f;  // Seconds from full attenuation back to 0 dB
		float thresholdShiftAttenuation = -4.0f;  // dB at full attenuation, [-100, 0]
	};

	// Properties for filtering voices (cloth masks, gas masks, power armor helmets, intercoms) and holotapes.
	struct VocalSettings {
		bool enabled = true;

		// Filters holotape lines played by the Pip-Boy like playback from an old tape.
		bool holotapeFilter = true;
	};

	// Properties for engine behavior fixes.
	struct FixSettings {
		// Mutes playback of 2D open/close sounds for doors and containers that are assumed to have animation-driven sounds.
		bool openCloseSounds = true;

		// Seconds added to the total time the Pip-Boy shows for a holotape. [-10, +30]
		float holotapeDurationOffset = 0.0f;
	};

	// Properties for debugging.
	struct DebugSettings {
		// Key that reloads the config. DirectInput scan code (DIK_INSERT), 0 = no key
		int reloadKey = 0xD2;

		// ANAM to force use in all locations (0 = off).
		std::uint32_t forceEnvironment = 0;

		// Logs slot and source state from OpenAL Soft for the first n routed sounds.
		std::uint32_t numberOfReadbacks = 0;

		// Logs all sounds played by the engine.
		bool logSoundPlay = true;

		// Logs every sound environment change.
		bool logSoundEnvironment = true;

		// Scans the first n played sounds for DirectSound COM pointers.
		std::uint32_t numberOfLayoutProbes = 32;

		// Sends reverb and source properties of a sound as deferred sets.
		// The last set of each sound commits all deferred sets at one time.
		// EAX feature. Side effects not verified.
		bool deferEaxSets = false;

		// Logs time spent in reverb routing for each sound. Summary printed every 500 sounds.
		bool logRouteTiming = false;

		// Logs face cover of each speaking actor, with worn items in head equipment slots.
		// Face cover detection is used to determine pre-filters for voice modulation.
		bool logVoiceCover = true;

		// Logs each gunshot buffer once, deverbed or rejected, with the reason for a rejection.
		bool logGunshots = false;

		// Key used to cast rays from the camera along the view and log hits (0 to disable).
		int rayProbeKey = 0;

		// Ray layers to test when casting.
		std::vector<std::uint8_t> rayProbeLayers{37, 1, 6};

		// Maximum length of rays (in game units).
		float rayProbeRange = 4096.0f;

		// Hooks `BSSoundHandle` play and position functions. Logs request threads and delay until playback.
		bool probeSoundRequests = false;

		// Watches for requested sounds that never start to hunt down the sound cutout bug.
		bool probeAudioCutout = false;

		// Hotkey to log audio manager state (0 = no key).
		int audioCutoutKey = 0;

		// Hooks `BSWin32GameSound::Update`. Logs calling threads, intervals, and emitter positions.
		bool probeSoundUpdate = false;

		// Forces occlusion on all 3D sounds, to test which sounds get occlusion at all.
		// Value is EAX occlusion in mB for all 3D sounds (0 = off).
		int testOcclusion = 0;

		// Key to toggle the test occlusion while sounds play (0 = no key).
		int occlusionTestKey = 0;

		// Logs static architecture grid alignment in interior cells.
		// The idea is that most Gamebryo interiors are made of chunky statics
		// that can make the placement of walls predictable.
		bool probeGrid = false;

		// Hooks `bhkWorld::PickObject`. Logs which threads the engine uses to cast its own rays from
		// to run the "what am I looking at" check. Summary every 30 seconds.
		bool probePickThreads = false;

		// Logs each change of a sound's occlusion target, with the objects the rays hit.
		bool logOcclusion = false;

		// Plays a debug tone to auralize (cool term) occlusion between object and camera.
		bool occlusionBeep = false;

		// Logs signal and reception of radios, once per second.
		bool logReception = false;

		// Logs measured space and discovered environment after each sweep.
		bool logSpaceDiscovery = false;

		// Shows measured space and discovered environment as debug text on screen.
		bool showSpaceDiscovery = false;
	};

	struct Settings {
		SourceSettings sources;
		RadioSettings radio;
		SpatializationSettings spatialization;
		SpaceDiscoverySettings spaceDiscovery;
		OcclusionSettings occlusion;
		ImpactSettings impacts;
		VocalSettings vocals;
		FixSettings fixes;
		DebugSettings debug;
	};

	void Load(const std::string& iniPath);

	void Reload();

	const Settings& Get();

	std::unordered_set<std::uint32_t> ResolveObjectList(const char* fileName, const char* section);

}
