#include "config/settings.h"

#include "engine/environment.h"
#include "engine/objects.h"
#include "utils/log.h"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_set>
#include <vector>

namespace sea::config {

	namespace {

		// Settings before the first `Load`.
		const Settings g_defaultSettings;

		// Thread: Main (Read, Write)
		// Thread: Any (Read)
		std::atomic<const Settings*> g_currentSettings{&g_defaultSettings};

		// All loaded settings, kept until exit.
		//
		// Thread: Main
		std::vector<std::unique_ptr<Settings>> g_loadedSettings;
		std::string g_iniPath;

		bool ReadBool(const char* iniPath, const char* section, const char* key, bool fallback) {
			const UINT value = GetPrivateProfileIntA(section, key, static_cast<INT>(fallback), iniPath);

			return value != 0;
		}

		float ReadFloat(const char* iniPath, const char* section, const char* key, float fallback) {
			char text[32];
			GetPrivateProfileStringA(section, key, "", text, sizeof(text), iniPath);

			char* parseEnd = nullptr;
			const float value = std::strtof(text, &parseEnd);

			if (parseEnd == text) {
				return fallback;
			}

			return value;
		}

		// Reads an integer, decimal or `0x` hex.
		// Returns the fallback if the key is missing or not a number.
		int ReadInt(const char* iniPath, const char* section, const char* key, int fallback) {
			char text[32];
			GetPrivateProfileStringA(section, key, "", text, sizeof(text), iniPath);

			char* parseEnd = nullptr;
			// `GetPrivateProfileInt` only reads decimal values.
			const long value = std::strtol(text, &parseEnd, 0);

			if (parseEnd == text) {
				return fallback;
			}

			return static_cast<int>(value);
		}

		// Reads a list of collision layers separated by commas or spaces.
		// Returns the fallback if the list has no valid layer.
		std::vector<std::uint8_t> ReadLayerList(const char* iniPath, const char* section, const char* key, const std::vector<std::uint8_t>& fallback) {
			char text[128];
			GetPrivateProfileStringA(section, key, "", text, sizeof(text), iniPath);

			std::vector<std::uint8_t> layers;
			const char* position = text;

			while (*position != '\0') {
				char* parseEnd = nullptr;
				const long value = std::strtol(position, &parseEnd, 0);

				if (parseEnd == position) {
					++position;
					continue;
				}

				if (value > 0 && value < 128) {
					layers.push_back(static_cast<std::uint8_t>(value));
				}

				position = parseEnd;
			}

			if (layers.empty()) {
				return fallback;
			}

			return layers;
		}

		// Reads an environment by name.
		// Returns the fallback if the key is missing or unknown.
		std::uint32_t ReadEnvironment(const char* iniPath, const char* section, const char* key, std::uint32_t fallback) {
			char text[32];
			GetPrivateProfileStringA(section, key, "", text, sizeof(text), iniPath);

			if (text[0] == '\0') {
				return fallback;
			}

			return engine::EnvironmentTypeFromName(text, fallback);
		}

		// Reads a source level in dB, clamped to the EAX source range.
		float ReadSourceLevel(const char* iniPath, const char* key, float fallback) {
			return std::clamp(ReadFloat(iniPath, "Sources", key, fallback), -100.0f, 10.0f);
		}

		void LoadSources(const char* iniPath, Settings& settings) {
			SourceSettings& sources = settings.sources;

			sources.radioLevel = ReadSourceLevel(iniPath, "fRadioLevel", sources.radioLevel);
			sources.ambienceLevel = ReadSourceLevel(iniPath, "fAmbienceLevel", sources.ambienceLevel);
			sources.explosionsLevel = ReadSourceLevel(iniPath, "fExplosionsLevel", sources.explosionsLevel);

			const float factor = ReadFloat(iniPath, "Sources", "fDistanceAttenuationFactor", sources.attenuationFactor);
			sources.attenuationFactor = std::clamp(factor, 0.1f, 10.0f);
		}

		void LoadSpatialization(const char* iniPath, Settings& settings) {
			SpatializationSettings& spatialization = settings.spatialization;
			const char* section = "Spatialization";

			spatialization.enabled = ReadBool(iniPath, section, "bEnabled", spatialization.enabled);
			spatialization.wetLevel = ReadFloat(iniPath, section, "fWetLevel", spatialization.wetLevel);
			spatialization.bypassKey = ReadInt(iniPath, section, "iBypassKey", spatialization.bypassKey);
			spatialization.interiorFallback = ReadEnvironment(iniPath, section, "sInteriorFallback", spatialization.interiorFallback);
			spatialization.exteriorFallback = ReadEnvironment(iniPath, section, "sExteriorFallback", spatialization.exteriorFallback);

			SendLevels& sends = spatialization.sends;

			sends.voice3D = ReadFloat(iniPath, section, "fVoice3D", sends.voice3D);
			sends.voice2D = ReadFloat(iniPath, section, "fVoice2D", sends.voice2D);
			sends.weapons = ReadFloat(iniPath, section, "fWeapons", sends.weapons);
			sends.footsteps = ReadFloat(iniPath, section, "fFootsteps", sends.footsteps);
			sends.loops3D = ReadFloat(iniPath, section, "fLoops3D", sends.loops3D);
			sends.loops2D = ReadFloat(iniPath, section, "fLoops2D", sends.loops2D);
			sends.region = ReadFloat(iniPath, section, "fRegion", sends.region);
			sends.radio3D = ReadFloat(iniPath, section, "fRadio3D", sends.radio3D);
			sends.radio2D = ReadFloat(iniPath, section, "fRadio2D", sends.radio2D);
			sends.default3D = ReadFloat(iniPath, section, "fDefault3D", sends.default3D);
			sends.default2D = ReadFloat(iniPath, section, "fDefault2D", sends.default2D);
		}

		void LoadSpaceDiscovery(const char* iniPath, Settings& settings) {
			SpaceDiscoverySettings& spaceDiscovery = settings.spaceDiscovery;
			const char* section = "SpaceDiscovery";

			spaceDiscovery.enabled = ReadBool(iniPath, section, "bEnabled", spaceDiscovery.enabled);

			const float sweepInterval = ReadFloat(iniPath, section, "fSweepInterval", spaceDiscovery.sweepInterval);
			spaceDiscovery.sweepInterval = std::clamp(sweepInterval, 0.1f, 10.0f);

			const float maxDistance = ReadFloat(iniPath, section, "fMaxDistance", spaceDiscovery.maxDistance);
			spaceDiscovery.maxDistance = std::clamp(maxDistance, 256.0f, 16384.0f);

			const float holdTime = ReadFloat(iniPath, section, "fHoldTime", spaceDiscovery.holdTime);
			spaceDiscovery.holdTime = std::clamp(holdTime, 0.0f, 10.0f);

			spaceDiscovery.maxSteps = std::max(ReadInt(iniPath, section, "iMaxSteps", spaceDiscovery.maxSteps), 0);
			spaceDiscovery.preferPlacedSpaces = ReadBool(iniPath, section, "bPreferPlacedSpaces", spaceDiscovery.preferPlacedSpaces);
		}

		void LoadOcclusion(const char* iniPath, Settings& settings) {
			OcclusionSettings& occlusion = settings.occlusion;

			occlusion.enabled = ReadBool(iniPath, "Occlusion", "bEnabled", occlusion.enabled);
			occlusion.wallLevel = ReadFloat(iniPath, "Occlusion", "fWallLevel", occlusion.wallLevel);
			occlusion.maxOcclusion = ReadFloat(iniPath, "Occlusion", "fMaxOcclusion", occlusion.maxOcclusion);
			occlusion.lfRatio = ReadFloat(iniPath, "Occlusion", "fLFRatio", occlusion.lfRatio);
			occlusion.roomRatio = ReadFloat(iniPath, "Occlusion", "fRoomRatio", occlusion.roomRatio);
			occlusion.maxDistance = ReadFloat(iniPath, "Occlusion", "fMaxDistance", occlusion.maxDistance);
			occlusion.minOccluderSize = ReadFloat(iniPath, "Occlusion", "fMinOccluderSize", occlusion.minOccluderSize);
			occlusion.rayBudget = ReadInt(iniPath, "Occlusion", "iRayBudget", occlusion.rayBudget);
			occlusion.refreshInterval = ReadFloat(iniPath, "Occlusion", "fRefreshInterval", occlusion.refreshInterval);
			occlusion.attackTime = ReadFloat(iniPath, "Occlusion", "fAttackTime", occlusion.attackTime);
			occlusion.releaseTime = ReadFloat(iniPath, "Occlusion", "fReleaseTime", occlusion.releaseTime);
			occlusion.bypassKey = ReadInt(iniPath, "Occlusion", "iBypassKey", occlusion.bypassKey);

			const float underwaterCutoff = ReadFloat(iniPath, "Occlusion", "fUnderwaterCutoff", occlusion.underwaterCutoff);
			occlusion.underwaterCutoff = 0.0f;

			if (underwaterCutoff > 0.0f) {
				occlusion.underwaterCutoff = std::clamp(underwaterCutoff, 200.0f, 800.0f);
			}
		}

		void LoadImpacts(const char* iniPath, Settings& settings) {
			ImpactSettings& impacts = settings.impacts;

			impacts.deverb = ReadBool(iniPath, "Impacts", "bDeverb", impacts.deverb);

			const float keepFraction = ReadFloat(iniPath, "Impacts", "fKeepFraction", impacts.keepFraction);
			impacts.keepFraction = std::clamp(keepFraction, 0.05f, 1.0f);

			const float fadeThreshold = ReadFloat(iniPath, "Impacts", "fFadeThreshold", impacts.fadeThreshold);
			impacts.fadeThreshold = std::max(fadeThreshold, 0.0f);

			const float maxFadeDelay = ReadFloat(iniPath, "Impacts", "fMaxFadeDelay", impacts.maxFadeDelay);
			impacts.maxFadeDelay = std::max(maxFadeDelay, 0.0f);

			const float decayRate = ReadFloat(iniPath, "Impacts", "fDecayRate", impacts.decayRate);
			impacts.decayRate = std::max(decayRate, 1.0f);

			const float repeatRejectLevel = ReadFloat(iniPath, "Impacts", "fRepeatRejectLevel", impacts.repeatRejectLevel);
			impacts.repeatRejectLevel = std::max(repeatRejectLevel, 0.0f);

			impacts.exteriorTail = ReadBool(iniPath, "Impacts", "bExteriorTail", impacts.exteriorTail);

			const float tailDecayFactor = ReadFloat(iniPath, "Impacts", "fTailDecayFactor", impacts.tailDecayFactor);
			impacts.tailDecayFactor = std::clamp(tailDecayFactor, 0.1f, 10.0f);

			const float tailReflectionsDelay = ReadFloat(iniPath, "Impacts", "fTailReflectionsDelay", impacts.tailReflectionsDelay);
			impacts.tailReflectionsDelay = std::clamp(tailReflectionsDelay, 0.0f, 0.3f);

			const float tailDiffusionFactor = ReadFloat(iniPath, "Impacts", "fTailDiffusionFactor", impacts.tailDiffusionFactor);
			impacts.tailDiffusionFactor = std::clamp(tailDiffusionFactor, 0.0f, 10.0f);

			const float tailHFRatioFactor = ReadFloat(iniPath, "Impacts", "fTailHFRatioFactor", impacts.tailHFRatioFactor);
			impacts.tailHFRatioFactor = std::clamp(tailHFRatioFactor, 0.0f, 10.0f);

			impacts.tailLateLevel = ReadFloat(iniPath, "Impacts", "fTailLateLevel", impacts.tailLateLevel);
			impacts.tailNearSend = ReadFloat(iniPath, "Impacts", "fTailNearSend", impacts.tailNearSend);
			impacts.tailFarSend = ReadFloat(iniPath, "Impacts", "fTailFarSend", impacts.tailFarSend);

			const float tailNearDistance = ReadFloat(iniPath, "Impacts", "fTailNearDistance", impacts.tailNearDistance);
			impacts.tailNearDistance = std::max(tailNearDistance, 0.0f);

			const float tailFarDistance = ReadFloat(iniPath, "Impacts", "fTailFarDistance", impacts.tailFarDistance);
			impacts.tailFarDistance = std::max(tailFarDistance, impacts.tailNearDistance + 1.0f);

			impacts.thresholdShift = ReadBool(iniPath, "Impacts", "bThresholdShift", impacts.thresholdShift);

			const float shiftAttack = ReadFloat(iniPath, "Impacts", "fThresholdShiftAttack", impacts.thresholdShiftAttack);
			impacts.thresholdShiftAttack = std::max(shiftAttack, 0.0f);

			const float shiftSustain = ReadFloat(iniPath, "Impacts", "fThresholdShiftSustain", impacts.thresholdShiftSustain);
			impacts.thresholdShiftSustain = std::max(shiftSustain, 0.0f);

			const float shiftDecay = ReadFloat(iniPath, "Impacts", "fThresholdShiftDecay", impacts.thresholdShiftDecay);
			impacts.thresholdShiftDecay = std::max(shiftDecay, 0.0f);

			const float shiftAttenuation = ReadFloat(iniPath, "Impacts", "fThresholdShiftAttenuation", impacts.thresholdShiftAttenuation);
			impacts.thresholdShiftAttenuation = std::clamp(shiftAttenuation, -100.0f, 0.0f);
		}

		void LoadVocals(const char* iniPath, Settings& settings) {
			VocalSettings& vocals = settings.vocals;

			vocals.enabled = ReadBool(iniPath, "Vocals", "bEnabled", vocals.enabled);
			vocals.holotapeFilter = ReadBool(iniPath, "Vocals", "bHolotapeFilter", vocals.holotapeFilter);
		}

		void LoadFixes(const char* iniPath, Settings& settings) {
			FixSettings& fixes = settings.fixes;

			fixes.openCloseSounds = ReadBool(iniPath, "Fixes", "bFixDoubleOpenCloseSounds", fixes.openCloseSounds);

			const float holotapeDurationOffset = ReadFloat(iniPath, "Fixes", "fHolotapeDurationOffset", fixes.holotapeDurationOffset);
			fixes.holotapeDurationOffset = std::clamp(holotapeDurationOffset, -10.0f, 30.0f);
		}

		void LoadDebug(const char* iniPath, Settings& settings) {
			DebugSettings& debug = settings.debug;

			debug.reloadKey = ReadInt(iniPath, "Debug", "iReloadKey", debug.reloadKey);
			debug.forceEnvironment = ReadEnvironment(iniPath, "Debug", "sForceEnvironment", debug.forceEnvironment);
			debug.numberOfReadbacks = static_cast<std::uint32_t>(ReadInt(iniPath, "Debug", "iNumberOfReadbacks", debug.numberOfReadbacks));
			debug.logSoundPlay = ReadBool(iniPath, "Debug", "bLogSoundPlay", debug.logSoundPlay);
			debug.logSoundEnvironment = ReadBool(iniPath, "Debug", "bLogSoundEnvironment", debug.logSoundEnvironment);
			debug.numberOfLayoutProbes = static_cast<std::uint32_t>(ReadInt(iniPath, "Debug", "iNumberOfLayoutProbes", debug.numberOfLayoutProbes));
			debug.deferEaxSets = ReadBool(iniPath, "Debug", "bDeferEaxSets", debug.deferEaxSets);
			debug.logRouteTiming = ReadBool(iniPath, "Debug", "bLogRouteTiming", debug.logRouteTiming);
			debug.logVoiceCover = ReadBool(iniPath, "Debug", "bLogVoiceCover", debug.logVoiceCover);
			debug.logGunshots = ReadBool(iniPath, "Debug", "bLogGunshots", debug.logGunshots);

			debug.rayProbeKey = ReadInt(iniPath, "Debug", "iRayProbeKey", debug.rayProbeKey);
			debug.rayProbeLayers = ReadLayerList(iniPath, "Debug", "sRayProbeLayers", debug.rayProbeLayers);
			debug.rayProbeRange = ReadFloat(iniPath, "Debug", "fRayProbeRange", debug.rayProbeRange);
			debug.probeSoundRequests = ReadBool(iniPath, "Debug", "bProbeSoundRequests", debug.probeSoundRequests);
			debug.probeAudioCutout = ReadBool(iniPath, "Debug", "bProbeAudioCutout", debug.probeAudioCutout);
			debug.audioCutoutKey = ReadInt(iniPath, "Debug", "iAudioCutoutKey", debug.audioCutoutKey);
			debug.probeSoundUpdate = ReadBool(iniPath, "Debug", "bProbeSoundUpdate", debug.probeSoundUpdate);
			debug.testOcclusion = ReadInt(iniPath, "Debug", "iTestOcclusion", debug.testOcclusion);
			debug.occlusionTestKey = ReadInt(iniPath, "Debug", "iOcclusionTestKey", debug.occlusionTestKey);
			debug.probeGrid = ReadBool(iniPath, "Debug", "bProbeGrid", debug.probeGrid);
			debug.probePickThreads = ReadBool(iniPath, "Debug", "bProbePickThreads", debug.probePickThreads);
			debug.logOcclusion = ReadBool(iniPath, "Debug", "bLogOcclusion", debug.logOcclusion);
			debug.occlusionBeep = ReadBool(iniPath, "Debug", "bOcclusionBeep", debug.occlusionBeep);
			debug.logReception = ReadBool(iniPath, "Debug", "bLogReception", debug.logReception);
			debug.logSpaceDiscovery = ReadBool(iniPath, "Debug", "bLogSpaceDiscovery", debug.logSpaceDiscovery);
			debug.showSpaceDiscovery = ReadBool(iniPath, "Debug", "bShowSpaceDiscovery", debug.showSpaceDiscovery);
		}

		void LogSettings(const Settings& settings) {
			const SourceSettings& sources = settings.sources;

			SEA_LOG("Config sources: Radio=%.1fdB Ambience=%.1fdB Explosions=%.1fdB AttenuationFactor=%.2f", sources.radioLevel, sources.ambienceLevel, sources.explosionsLevel, sources.attenuationFactor);

			const RadioSettings& radio = settings.radio;

			SEA_LOG("Config radio: ReceptionEffect=%d ReceptionDistortion=%+.1fdB ReceptionStatic=%+.1fdB ReceptionFading=%.2f WeakSignalRange=%.2f Log=%d", radio.receptionEffect, radio.receptionDistortion, radio.receptionStatic, radio.receptionFading, radio.weakSignalRange, settings.debug.logReception);

			const SpatializationSettings& spatialization = settings.spatialization;
			const SendLevels& sends = spatialization.sends;

			SEA_LOG("Config spatialization: Enabled=%d Wet=%.1fdB BypassKey=0x%X InteriorFallback=%s ExteriorFallback=%s", spatialization.enabled, spatialization.wetLevel, spatialization.bypassKey, engine::EnvironmentTypeName(spatialization.interiorFallback), engine::EnvironmentTypeName(spatialization.exteriorFallback));

			SEA_LOG("Config sends (dB): Voice3D=%.1f Voice2D=%.1f Weapons=%.1f Footsteps=%.1f Loops3D=%.1f Loops2D=%.1f Region=%.1f Radio3D=%.1f Radio2D=%.1f Default3D=%.1f Default2D=%.1f", sends.voice3D, sends.voice2D, sends.weapons, sends.footsteps, sends.loops3D, sends.loops2D, sends.region, sends.radio3D, sends.radio2D, sends.default3D, sends.default2D);

			const SpaceDiscoverySettings& spaceDiscovery = settings.spaceDiscovery;

			SEA_LOG("Config space discovery: Enabled=%d Sweep=%.2fs MaxDistance=%.0f HoldTime=%.2fs MaxSteps=%d preferPlacedSpaces=%d Log=%d Show=%d", spaceDiscovery.enabled, spaceDiscovery.sweepInterval, spaceDiscovery.maxDistance, spaceDiscovery.holdTime, spaceDiscovery.maxSteps, spaceDiscovery.preferPlacedSpaces, settings.debug.logSpaceDiscovery, settings.debug.showSpaceDiscovery);

			const OcclusionSettings& occlusion = settings.occlusion;

			SEA_LOG("Config occlusion: Enabled=%d Wall=%.1fdB Max=%.1fdB LFRatio=%.2f RoomRatio=%.2f MaxDistance=%.0f MinOccluderSize=%.0f RayBudget=%d Refresh=%.2fs Attack=%.2fs Release=%.2fs BypassKey=0x%X", occlusion.enabled, occlusion.wallLevel, occlusion.maxOcclusion, occlusion.lfRatio, occlusion.roomRatio, occlusion.maxDistance, occlusion.minOccluderSize, occlusion.rayBudget, occlusion.refreshInterval, occlusion.attackTime, occlusion.releaseTime, occlusion.bypassKey);

			const ImpactSettings& impacts = settings.impacts;

			SEA_LOG("Config impacts: Deverb=%d Keep=%.2f FadeThreshold=%.1fdB MaxFadeDelay=%.3fs Decay=%.0fdB/s RepeatLevel=%.1fdB", impacts.deverb, impacts.keepFraction, impacts.fadeThreshold, impacts.maxFadeDelay, impacts.decayRate, impacts.repeatRejectLevel);

			SEA_LOG("Config impacts tail: Enabled=%d DecayFactor=%.2f ReflectionsDelay=+%.3fs DiffusionFactor=%.2f HFRatioFactor=%.2f LateLevel=%+.1fdB Send=%.1fdB..%.1fdB Distance=%.0f..%.0f", impacts.exteriorTail, impacts.tailDecayFactor, impacts.tailReflectionsDelay, impacts.tailDiffusionFactor, impacts.tailHFRatioFactor, impacts.tailLateLevel, impacts.tailNearSend, impacts.tailFarSend, impacts.tailNearDistance, impacts.tailFarDistance);

			SEA_LOG("Config impacts threshold shift: Enabled=%d Attack=%.2fs Sustain=%.2fs Decay=%.2fs Attenuation=%.1fdB", impacts.thresholdShift, impacts.thresholdShiftAttack, impacts.thresholdShiftSustain, impacts.thresholdShiftDecay, impacts.thresholdShiftAttenuation);

			SEA_LOG("Config vocals: Enabled=%d HolotapeFilter=%d", settings.vocals.enabled, settings.vocals.holotapeFilter);
			SEA_LOG("Config fixes: OpenCloseSounds=%d HolotapeDurationOffset=%+.1fs", settings.fixes.openCloseSounds, settings.fixes.holotapeDurationOffset);

			const DebugSettings& debug = settings.debug;
			const char* forceEnvironmentName = "off";

			if (debug.forceEnvironment) {
				forceEnvironmentName = engine::EnvironmentTypeName(debug.forceEnvironment);
			}

			SEA_LOG("Config debug: ReloadKey=0x%X Force=%s Readback=%u LogSoundPlay=%d LogSoundEnvironment=%d NumberOfLayoutProbes=%u DeferEaxSets=%d LogRouteTiming=%d LogVoiceCover=%d LogGunshots=%d", debug.reloadKey, forceEnvironmentName, debug.numberOfReadbacks, debug.logSoundPlay, debug.logSoundEnvironment, debug.numberOfLayoutProbes, debug.deferEaxSets, debug.logRouteTiming, debug.logVoiceCover, debug.logGunshots);

			char layerText[64] = "";
			std::size_t layerTextLength = 0;

			for (const std::uint8_t layer : debug.rayProbeLayers) {
				const int written = std::snprintf(layerText + layerTextLength, sizeof(layerText) - layerTextLength, " %u", layer);

				if (written < 0 || layerTextLength + written >= sizeof(layerText)) {
					break;
				}

				layerTextLength += written;
			}

			SEA_LOG("Config occlusion probes: RayProbeKey=0x%X Layers=[%s ] Range=%.0f SoundRequests=%d SoundUpdate=%d TestOcclusion=%d mB TestKey=0x%X Grid=%d PickThreads=%d LogOcclusion=%d Beep=%d", debug.rayProbeKey, layerText, debug.rayProbeRange, debug.probeSoundRequests, debug.probeSoundUpdate, debug.testOcclusion, debug.occlusionTestKey, debug.probeGrid, debug.probePickThreads, debug.logOcclusion, debug.occlusionBeep);

			SEA_LOG("Config cutout probe: Enabled=%d Key=0x%X", debug.probeAudioCutout, debug.audioCutoutKey);
		}

		void ReadSettings(const char* iniPath, Settings& settings) {
			LoadSources(iniPath, settings);

			RadioSettings& radio = settings.radio;
			radio.receptionEffect = ReadBool(iniPath, "Radio", "bReceptionEffect", radio.receptionEffect);
			radio.receptionDistortion = std::clamp(ReadFloat(iniPath, "Radio", "fReceptionDistortion", radio.receptionDistortion), -48.0f, 12.0f);
			radio.receptionStatic = std::clamp(ReadFloat(iniPath, "Radio", "fReceptionStatic", radio.receptionStatic), -48.0f, 12.0f);
			radio.receptionFading = std::clamp(ReadFloat(iniPath, "Radio", "fReceptionFading", radio.receptionFading), 0.0f, 1.0f);
			radio.weakSignalRange = std::clamp(ReadFloat(iniPath, "Radio", "fWeakSignalRange", radio.weakSignalRange), 0.0f, 1.0f);

			LoadSpatialization(iniPath, settings);
			LoadSpaceDiscovery(iniPath, settings);
			LoadOcclusion(iniPath, settings);
			LoadImpacts(iniPath, settings);
			LoadVocals(iniPath, settings);
			LoadFixes(iniPath, settings);
			LoadDebug(iniPath, settings);
		}

		// Makes the given settings current.
		void PublishSettings(std::unique_ptr<Settings> settings) {
			g_currentSettings.store(settings.get(), std::memory_order_release);
			// Another thread can still read the previous settings during a reload, so all settings are kept.
			g_loadedSettings.push_back(std::move(settings));
		}

		// A setting that only applies at load time.
		struct LoadTimeSwitch {
			const char* key;
			bool previous;
			bool next;
		};

		// Logs each load-time switch that differs between the given previous and next settings.
		void LogLoadTimeChanges(const Settings& previous, const Settings& next) {
			const LoadTimeSwitch switches[] = {
				{"[Vocals] bEnabled", previous.vocals.enabled, next.vocals.enabled},
				{"[Occlusion] bEnabled", previous.occlusion.enabled, next.occlusion.enabled},
				{"[Occlusion] fUnderwaterCutoff", previous.occlusion.underwaterCutoff > 0.0f, next.occlusion.underwaterCutoff > 0.0f},
				{"[Fixes] bFixDoubleOpenCloseSounds", previous.fixes.openCloseSounds, next.fixes.openCloseSounds},
				{"[Debug] bLogSoundEnvironment", previous.debug.logSoundEnvironment, next.debug.logSoundEnvironment},
				{"[Debug] bProbeSoundRequests", previous.debug.probeSoundRequests, next.debug.probeSoundRequests},
				{"[Debug] bProbeSoundUpdate", previous.debug.probeSoundUpdate, next.debug.probeSoundUpdate},
				{"[Debug] bProbeAudioCutout", previous.debug.probeAudioCutout, next.debug.probeAudioCutout},
				{"[Debug] iTestOcclusion", previous.debug.testOcclusion != 0, next.debug.testOcclusion != 0},
				{"[Debug] bProbePickThreads", previous.debug.probePickThreads, next.debug.probePickThreads},
			};

			for (const LoadTimeSwitch& loadTimeSwitch : switches) {
				if (loadTimeSwitch.previous != loadTimeSwitch.next) {
					SEA_LOG("Config: %s changed. It needs a restart to apply.", loadTimeSwitch.key);
				}
			}
		}

	}

	// Loads settings from the config at the given path.
	//
	// Thread: Main
	void Load(const std::string& iniPath) {
		g_iniPath = iniPath;

		auto settings = std::make_unique<Settings>();
		ReadSettings(g_iniPath.c_str(), *settings);

		SEA_LOG("Config loaded from '%s'.", g_iniPath.c_str());
		LogSettings(*settings);
		PublishSettings(std::move(settings));
	}

	// Reloads settings from the config.
	//
	// Thread: Main
	void Reload() {
		auto settings = std::make_unique<Settings>();
		ReadSettings(g_iniPath.c_str(), *settings);

		SEA_LOG("Config reloaded from '%s'.", g_iniPath.c_str());
		// Hooks are only installed at load time, so a changed load-time switch needs a restart.
		LogLoadTimeChanges(Get(), *settings);
		LogSettings(*settings);
		PublishSettings(std::move(settings));
	}

	// Returns the current settings.
	// Returned settings stay valid until exit, also after a reload.
	//
	// Thread: Any
	const Settings& Get() {
		return *g_currentSettings.load(std::memory_order_acquire);
	}

	namespace {

		// Maximum number of missing editor ids logged per list.
		constexpr std::size_t kMaxLoggedMissing = 16;

		// Reads editor ids from a section of a config file.
		std::vector<std::string> ReadObjectList(const char* fileName, const char* section) {
			const std::size_t directoryEnd = g_iniPath.find_last_of("\\/");
			std::string listPath = fileName;

			if (directoryEnd != std::string::npos) {
				listPath = g_iniPath.substr(0, directoryEnd + 1) + fileName;
			}

			std::vector<char> buffer(32767);
			const DWORD length = GetPrivateProfileSectionA(section, buffer.data(), static_cast<DWORD>(buffer.size()), listPath.c_str());

			std::vector<std::string> editorIds;

			for (const char* line = buffer.data(); line < buffer.data() + length && *line; line += std::strlen(line) + 1) {
				std::string entry(line);
				// Text after `;`, `#`, or `=` is ignored.
				entry = entry.substr(0, entry.find_first_of(";#="));

				const std::size_t first = entry.find_first_not_of(" \t");
				const std::size_t last = entry.find_last_not_of(" \t");

				if (first != std::string::npos) {
					editorIds.push_back(entry.substr(first, last - first + 1));
				}
			}

			return editorIds;
		}

	}

	// Resolves editor ids from a section of a config file to form ids.
	//
	// Thread: Main
	std::unordered_set<std::uint32_t> ResolveObjectList(const char* fileName, const char* section) {
		const std::vector<std::string> editorIds = ReadObjectList(fileName, section);
		std::unordered_set<std::uint32_t> formIds;
		std::size_t numberOfMissing = 0;

		for (const std::string& editorId : editorIds) {
			void* form = engine::GetFormByEditorId(editorId.c_str());

			if (form) {
				formIds.insert(engine::GetFormId(form));
				continue;
			}

			if (++numberOfMissing <= kMaxLoggedMissing) {
				SEA_LOG("[Objects] Could not find form for editor id '%s' in [%s] of %s, will be skipped.", editorId.c_str(), section, fileName);
			}
		}

		SEA_LOG("[Objects] Resolved %zu of %zu editor ids in [%s] of %s.", formIds.size(), editorIds.size(), section, fileName);

		return formIds;
	}

}
