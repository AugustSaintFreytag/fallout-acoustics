#pragma once
// Engine addresses and object layouts for FalloutNV.exe 1.4.0.525 (retail).
//   JIP   = reference/JIP-LN-NVSE
//   JG    = reference/JohnnyGuitarNVSE
//   ST    = reference/Stewie Tweaks 10.00 Source
//   xNVSE = reference/xNVSE
//   EXE   = disassembly

#include <cstdint>

namespace sea::engine {

	// Globals (GLOB)
	constexpr std::uintptr_t kPlayerSingleton = 0x11DEA3C;  // PlayerCharacter**  (JIP)
	constexpr std::uintptr_t kCurrentAcousticSpace = 0x11DCFB4;  // BGSAcousticSpace* (JG FalloutAudio::pCurrentSpace, JIP fix hook)
	constexpr std::uintptr_t kCurrentCellAcousticSpace = 0x11DCFB8;  // BGSAcousticSpace* (JG FalloutAudio::pCurrentCellSpace)
	constexpr std::uintptr_t kTESSingleton = 0x11DEA10;  // TES* (JIP)
	constexpr std::uintptr_t kSceneGraphSingleton = 0x11DEB7C;  // SceneGraph* (JIP hooks.h)
	constexpr std::uintptr_t kInterfaceManagerSingleton = 0x11D8A80;  // InterfaceManager** (JIP, xNVSE)
	constexpr std::uintptr_t kRadio_IsPlaying = 0x11DD434;  // bool, Pip-Boy radio on (EXE: returned by 0x798440)
	constexpr std::uintptr_t kRadio_StaticAtOuterRadius = 0x11DD584;  // float, value of `fRadioStaticAtOuterRadiusPct` (EXE: read at 0x833EFE)

	// Signal reads of Pip-Boy radio, `UInt8 __thiscall(void* stationData)`. (EXE: 0x833C20, called by 0x8331C0)
	constexpr std::uintptr_t kRadio_GetSignalCalls[] = {0x8331FD, 0x833343, 0x8333F1, 0x83344B};

	// `call FalloutRadio::UpdateStation` for each station, `void __cdecl(void* station)`. (EXE: 0x834260, called by 0x833D00)
	constexpr std::uintptr_t kRadio_UpdateStationCall = 0x8341B4;

	// Radio station state
	constexpr std::uintptr_t kStation_Signal = 0x14;  // UInt8, [0, 100] (EXE: read at 0x834ACD)
	constexpr std::uintptr_t kStation_Receivers = 0x1C;  // BSSimpleList<Receiver*>, first node inline (EXE: 0x834AE5)

	// Receiver, a placed radio tuned to a station
	constexpr std::uintptr_t kReceiver_BroadcastHandle = 0x04;  // BSSoundHandle, song or voice (EXE: 0x834CB9)
	constexpr std::uintptr_t kReceiver_StaticHandle = 0x10;  // BSSoundHandle (EXE: 0x834D32)
	constexpr std::uintptr_t kReceiver_IsActive = 0x1C;  // UInt8 (EXE: 0x834B12)

	// InterfaceManager
	constexpr std::uintptr_t kInterfaceManager_DebugSelection = 0xF0;  // TESObjectREFR*, console selection (xNVSE)

	// Functions
	constexpr std::uintptr_t kQueueUIMessage = 0x7052F0;  // Corner notification (JIP, xNVSE)
	constexpr std::uintptr_t kLookupFormByID = 0x4839C0;  // TESForm* __cdecl(UInt32 formId) (ST, ShowOff)

	// Debug text overlay of the engine.
	constexpr std::uintptr_t kDebugText_GetSingleton = 0xA0D9E0;  // DebugText* __cdecl(bool create) (JIP; EXE)

	// __thiscall(const char* text, float x, float y, UInt32 alignment, int line, float duration, int font, NiColorAlpha* color).
	// Queues text for the main loop. Calling with same params replaces text. (JIP DebugText::CreateLine; EXE: ret 0x20)
	constexpr std::uintptr_t kDebugText_Print = 0xA0F8B0;

	// NiAVObject* __thiscall TES::PickObject(PickData*, bool), nearest hit only. (JIP _GetRayCastObject; EXE: ret 8)
	constexpr std::uintptr_t kTES_PickObject = 0x458440;

	// BSSoundHandle (JG). Sound id at +0, queueing only.
	// Functions start with same 7 bytes: push ebp / mov ebp, esp / push ecx / mov [ebp-4], ecx. (EXE)
	constexpr std::uintptr_t kSoundHandle_ID = 0x00;  // UInt32, 0xFFFFFFFF = invalid
	constexpr std::uintptr_t kSoundHandle_Play = 0xAD8830;  // bool(bool loop) (EXE: ret 4)
	constexpr std::uintptr_t kSoundHandle_PlayAfter = 0xAD8870;  // bool(UInt32 delay, UInt32 flags) (EXE: ret 8)
	constexpr std::uintptr_t kSoundHandle_SetPosition = 0xAD8B60;  // bool(float x, float y, float z) (EXE: ret 0xC)
	constexpr std::uintptr_t kSoundHandle_FadeInPlay = 0xAD8D60;  // bool(UInt32 milliseconds) (EXE: ret 4)
	constexpr std::uintptr_t kSoundHandle_SetObjectToFollow = 0xAD8F20;  // void(NiAVObject*) (EXE: ret 4)

	constexpr std::uintptr_t kSoundHandle_SetVolume = 0xAD89E0;  // bool(float volume) (JG; EXE: ret 4)

	// Open/close sounds, `call BSSoundHandle::Play`.
	// BGSOpenCloseForm::HandleActivate (0x47A560, cdecl, JG): [ebp+0xC] = action ref. (EXE)
	constexpr std::uintptr_t kOpenCloseSoundPlayCall = 0x47A8FE;

	// Container menu sound (0x75BAF0, __thiscall(containerRef, bool open), ret 8): [ebp+8] = container ref.
	// Plays a 2D System copy when menu opens and closes. Animated container also plays positioned copies. (EXE)
	constexpr std::uintptr_t kContainerMenuSoundPlayCall = 0x75BC57;

	// Type flags of the caps sound when the player receives caps in barter, `push 0x101`. (EXE)
	constexpr std::uintptr_t kBarterCapsUpSoundFlagsPush = 0x730063;

	// Type flags of the caps sound when the player pays caps in barter, `push 0x101`. (EXE)
	constexpr std::uintptr_t kBarterCapsDownSoundFlagsPush = 0x73010B;

	// BSAudioManager function that queues a position message.
	// __thiscall(BSAudioManager*, UInt32 soundId, float x, float y, float z).
	// Starts with push ebp / mov ebp, esp / sub esp, 0x20. (EXE: ret 0x10)
	constexpr std::uintptr_t kAudioManager_SetPosition = 0xADB970;

	// BSAudioManager as a static object. 0x188 bytes. (JIP)
	constexpr std::uintptr_t kAudioManagerSingleton = 0x11F6EF0;

	// Map of all live sounds by sound id, NiTPointerMap<UInt32, BSGameSound*>. (EXE: ProcessMessage 0xADF3B3)
	// Hash size at +4, bucket array at +8, number of items at +0xC.
	// Items are next +0, key +4, sound +8. (EXE: SetAt 0xA0C6C0)
	constexpr std::uintptr_t kAudioManager_SoundMap = 0x54;
	constexpr std::uintptr_t kSoundMap_HashSize = 0x04;
	constexpr std::uintptr_t kSoundMap_Buckets = 0x08;
	constexpr std::uintptr_t kSoundMap_NumberOfItems = 0x0C;
	constexpr std::uintptr_t kSoundMapItem_Next = 0x00;
	constexpr std::uintptr_t kSoundMapItem_Key = 0x04;
	constexpr std::uintptr_t kSoundMapItem_Sound = 0x08;

	// Cache of short sounds, list at +0x94, number of entries at +0x9C, cached bytes. (EXE: AddToCache 0xADCD80)
	constexpr std::uintptr_t kAudioManager_NumberOfCacheEntries = 0x9C;
	constexpr std::uintptr_t kAudioManager_CacheBytes = 0xA0;  // UInt32, compared against limit in bytes (decomp)
	constexpr std::uintptr_t kAudioManager_NumberOfCacheLoadTasks = 0x12C;  // Number of entries in list at +0x124 (decomp, JIP list124)
	constexpr std::uintptr_t kAudioManager_Volumes = 0x140;  // float[12], sound categories: Master, Footsteps, Voice, Effects, Music, Radio, secondaries (JIP)
	constexpr std::uintptr_t kAudioManager_MuteMask = 0x170;  // UInt32, type flags muted for all sounds (EXE: mute message 0xADF6E2)
	constexpr std::uintptr_t kAudioManager_ListenerUnderwater = 0x175;  // UInt8 (EXE: IsListenerUnderwater 0xAD7C50)
	constexpr std::uintptr_t kAudioManager_PauseEntries = 0x178;  // 8-byte entries, state UInt16 at +4, 0 = free (decomp AddSlot)
	constexpr std::uintptr_t kAudioManager_NumberOfPauseEntries = 0x17C;
	constexpr std::uintptr_t kAudioManager_NextSoundId = 0x180;  // (JIP)
	constexpr std::uintptr_t kPauseEntry_Size = 0x08;
	constexpr std::uintptr_t kPauseEntry_State = 0x04;

	// Values of `bEnableAudioCache` and `iAudioCacheSize` settings. (EXE: AddToCache)
	constexpr std::uintptr_t kAudioCacheEnabledValue = 0x11F6EC0;  // UInt8
	constexpr std::uintptr_t kAudioCacheLimitValue = 0x11F6ED8;  // UInt32, KB

	// BSGameSound* __thiscall BSAudioManager::GetFromCache(UInt32 soundHash, UInt32 directoryHash, UInt32 typeFlags).
	// (EXE: ret 0xC, called at 0xADF2A8)
	constexpr std::uintptr_t kAudioManager_GetFromCache = 0xADD1E0;

	// Engine functions that request sounds from non-main threads. (EXE)
	constexpr std::uintptr_t kImpactMixer = 0x837550;  // Havok collision sounds (ST CollisionSoundExtender: "ImpactMixer")
	constexpr std::uintptr_t kActor_VoiceSoundFunction = 0x8A1BD0;  // Voice lines through BSSoundHandle::PlayAfter (JG)

	// Actor::VoiceSoundFunction (0x8A1BD0, JG) builds sound flags of a voice line in [ebp-0x240].
	// Call to kVoiceModulationCheck (bool __thiscall, ecx = speaking actor). (EXE)
	constexpr std::uintptr_t kVoiceModulationCall = 0x8A2831;

	// bool __thiscall(speaking actor), true adds the Modulated flag. (EXE)
	constexpr std::uintptr_t kVoiceModulationCheck = 0x880910;

	// `jne` (75 23) that skips kVoiceModulationCall for player.
	// [ebp-0x229] holds vtable +0x360. (EXE)
	constexpr std::uintptr_t kVoiceModulationPlayerSkip = 0x8A2829;

	// TESForm (Form)
	constexpr std::uintptr_t kForm_TypeID = 0x04;  // UInt8
	constexpr std::uintptr_t kForm_RefID = 0x0C;
	constexpr std::uintptr_t kFormVtbl_GetEditorID = 0x130;  // const char* (__thiscall*)() (JIP)
	constexpr std::uintptr_t kForm_GetFormByEditorID = 0x483A00;  // TESForm* (__cdecl*)(const char*) (JIP)

	constexpr std::uint8_t kFormType_TESSound = 0x0D;
	constexpr std::uint8_t kFormType_BGSAcousticSpace = 0x0E;
	constexpr std::uint8_t kFormType_TESObjectACTI = 0x15;
	constexpr std::uint8_t kFormType_BGSTerminal = 0x17;
	constexpr std::uint8_t kFormType_TESObjectARMO = 0x18;
	constexpr std::uint8_t kFormType_TESObjectCONT = 0x1B;
	constexpr std::uint8_t kFormType_TESObjectDOOR = 0x1C;
	constexpr std::uint8_t kFormType_TESObjectMISC = 0x1F;
	constexpr std::uint8_t kFormType_TESObjectSTAT = 0x20;
	constexpr std::uint8_t kFormType_BGSStaticCollection = 0x21;
	constexpr std::uint8_t kFormType_BGSMovableStatic = 0x22;
	constexpr std::uint8_t kFormType_TESObjectTREE = 0x25;
	constexpr std::uint8_t kFormType_TESFurniture = 0x27;
	constexpr std::uint8_t kFormType_TESNPC = 0x2A;
	constexpr std::uint8_t kFormType_TESCreature = 0x2B;
	constexpr std::uint8_t kFormType_TESObjectCELL = 0x39;
	constexpr std::uint8_t kFormType_TESObjectREFR = 0x3A;
	constexpr std::uint8_t kFormType_Character = 0x3B;
	constexpr std::uint8_t kFormType_Creature = 0x3C;

	// TESModel component in base form. Offset by form type, from top byte of JIP's kBaseComponentOffsets (× 4).
	constexpr std::uintptr_t kModelOffset_Static = 0x30;  // STAT, SCOL, MSTT, TREE
	constexpr std::uintptr_t kModelOffset_Activator = 0x3C;  // ACTI, TERM, DOOR, MISC, FURN
	constexpr std::uintptr_t kModelOffset_Container = 0x48;  // CONT
	constexpr std::uintptr_t kModel_PathData = 0x04;  // String.m_data, path relative to "meshes\" (JIP)

	// TESBoundObject, base of all placeable forms
	constexpr std::uintptr_t kBoundObject_Bounds = 0x24;  // SInt16[6], OBND min x, y, z then max x, y, z (JIP)

	// TESObjectREFR (REFR)
	constexpr std::uintptr_t kRefr_BaseForm = 0x20;  // TESForm* (JIP)
	constexpr std::uintptr_t kRefr_Rotation = 0x24;  // NiVector3, radians (JIP)
	constexpr std::uintptr_t kRefr_Position = 0x30;  // NiVector3 (JIP)
	constexpr std::uintptr_t kRefr_Scale = 0x3C;  // float (JIP)
	constexpr std::uintptr_t kRefr_ParentCell = 0x40;  // (JIP)
	constexpr std::uintptr_t kRefr_RenderState = 0x64;  // RenderState*, null without loaded 3D (JIP)
	constexpr std::uintptr_t kRenderState_RootNode = 0x14;  // NiNode* (JIP)

	// Actor (ACHR, ACRE)
	constexpr std::uintptr_t kActor_BaseProcess = 0x68;  // BaseProcess* (JIP)

	// Ray of JIP's _GetRayCastObject takes collision group of player and ignores player.
	// Pointer chain: player +0x68 (BaseProcess) +0x138 (bhkCharacterController) +0x594 +0x08 -> hkpWorldObject,
	// collision filter info (UInt32: layer, flags, group) at +0x2C. (JIP)
	constexpr std::uintptr_t kProcess_CharController = 0x138;  // (JIP HighProcess::charCtrl)
	constexpr std::uintptr_t kCharController_Unknown594 = 0x594;  // (JIP, unnamed)
	constexpr std::uintptr_t kHavokRef_Object = 0x08;  // bhkRefObject -> hkReferencedObject (JIP)
	constexpr std::uintptr_t kWorldObject_FilterInfo = 0x2C;  // hkpWorldObject: layer +0x2C, flags +0x2D, group +0x2E (JIP)

	// Character (ACHR)
	constexpr std::uintptr_t kCharacter_BipedAnim = 0x1B4;  // BipedAnim*, null without loaded 3D (JIP)

	// BipedAnim: models a character shows, one entry per biped slot.
	constexpr std::uintptr_t kBipedAnim_SlotData = 0x02C;  // Data[20], item (TESForm*) at +0 (JIP)
	constexpr std::uintptr_t kBipedAnim_SlotSize = 0x10;
	constexpr std::uint32_t kBipedAnim_NumberOfSlots = 20;

	// TESObjectARMO (ARMO), TESBipedModelForm at +0x70
	constexpr std::uintptr_t kArmor_SlotMask = 0x74;  // UInt32, biped slot bits (JIP)
	constexpr std::uintptr_t kArmor_BipedFlags = 0x78;  // UInt32 (JIP)
	constexpr std::uint32_t kBipedFlag_PowerArmor = 0x20;

	constexpr std::uint32_t kBipedSlot_Head = 1u << 0;
	constexpr std::uint32_t kBipedSlot_Hair = 1u << 1;
	constexpr std::uint32_t kBipedSlot_Headband = 1u << 9;
	constexpr std::uint32_t kBipedSlot_Hat = 1u << 10;
	constexpr std::uint32_t kBipedSlot_Eyeglasses = 1u << 11;
	constexpr std::uint32_t kBipedSlot_Mask = 1u << 14;
	constexpr std::uint32_t kBipedSlot_MouthObject = 1u << 16;

	// TESObjectCELL (CELL)
	constexpr std::uintptr_t kCell_FullNameData = 0x1C;  // TESFullName@18 -> String.m_data (JIP)
	constexpr std::uintptr_t kCell_Flags = 0x24;  // UInt8, bit 0 = interior (JIP)
	constexpr std::uintptr_t kCell_ExtraDataHead = 0x2C;  // ExtraDataList@28 -> m_data (JIP)
	constexpr std::uintptr_t kCell_ObjectList = 0xAC;  // tList<TESObjectREFR>, first node inline (JIP)

	// tList node
	constexpr std::uintptr_t kListNode_Data = 0x00;
	constexpr std::uintptr_t kListNode_Next = 0x04;

	// Scene Graph
	constexpr std::uintptr_t kSceneGraph_Camera = 0xAC;  // NiCamera* (JIP; NiNode is 0xAC bytes)
	constexpr std::uintptr_t kNiObject_Parent = 0x18;  // NiNode* (JIP NiAVObject)
	constexpr std::uintptr_t kNiObject_WorldBound = 0x20;  // NiBound* (JG)
	constexpr std::uintptr_t kNiBound_Center = 0x00;  // NiPoint3, world position (JG)
	constexpr std::uintptr_t kNiBound_Radius = 0x0C;  // float, game units (JG)
	constexpr std::uintptr_t kNiObject_WorldRotate = 0x68;  // NiMatrix33, row major (JIP)
	constexpr std::uintptr_t kNiObject_WorldTranslate = 0x8C;  // NiVector3 (JIP)
	constexpr std::uintptr_t kVtbl_BSFadeNode = 0x10A8F90;  // (JIP)
	constexpr std::uintptr_t kFadeNode_Reference = 0xCC;  // TESObjectREFR*, can be null (JIP NiAVObject::GetParentRef)
	constexpr std::uintptr_t kNiObjectNET_Controller = 0x0C;  // NiTimeController*, first of a chain (JIP)
	constexpr std::uintptr_t kTimeController_Next = 0x30;  // NiTimeController* (JIP)
	constexpr std::uintptr_t kVtbl_NiControllerManager = 0x109619C;  // Animated objects like open/close sequences (JIP)

	// Havok
	constexpr float kHavokScale = 0.1428571f;  // Game units -> Havok units (1/7) (JIP kUnitConv)

	// bool __thiscall bhkWorld::PickObject(PickData*). TES::PickObject reaches object through cell (0x553EE0).
	// Both bhkWorld vtables point to 0xC696D0. (JIP havok.h slot /*C8*/; EXE: ret 4)
	constexpr std::uintptr_t kVtbl_bhkWorld = 0x10C40B4;  // (JIP)
	constexpr std::uintptr_t kVtbl_bhkWorldM = 0x10C69F4;  // (JIP)
	constexpr std::uintptr_t kWorldVtbl_PickObject = 0xC8;
	constexpr std::uintptr_t kCdBody_Parent = 0x0C;  // hkCdBody*, null for root collidable (JIP)
	constexpr std::uintptr_t kRootCdBody_Layer = 0x1C;  // Root hkCdBody is hkpWorldObject +0x10. Layer at hkpWorldObject +0x2C. (JIP)

	// BSExtraData
	constexpr std::uintptr_t kExtra_Type = 0x04;  // UInt8 (JIP)
	constexpr std::uintptr_t kExtra_Next = 0x08;
	constexpr std::uint8_t kExtraType_CellAcousticSpace = 0x81;  // (JIP)
	constexpr std::uintptr_t kExtraCellAcousticSpace_Space = 0x0C;

	// MapMenu (Pip-Boy data tab). Owns holotape playback. `MapMenu::UpdateHolotape` is at 0x79A660. (EXE)
	// Voice notes play each line with flags 0x105 (2D, Voice, OneShot). JIP's `bVoiceModulationFix` adds Modulated. (EXE: 0x7974C9)
	constexpr std::uintptr_t kMapMenuSingleton = 0x11DA368;  // MapMenu* (JIP, JG, ST)
	constexpr std::uintptr_t kMapMenu_HolotapeSounds = 0x098;  // BSSimpleList<BSSoundHandle>, first node inline (JG; EXE)
	constexpr std::uintptr_t kMapMenu_HolotapeTotalTime = 0x0C0;  // float, ms. Line durations plus 500 ms per gap. Set once when all lines are loaded. (EXE: 0x79A784)

	// Node of a BSSimpleList<BSSoundHandle>. Handle is at +0. (EXE: 0x84E3A0)
	constexpr std::uintptr_t kSoundHandleNode_Next = 0x0C;

	// BGSAcousticSpace (ASPC)
	constexpr std::uintptr_t kAspc_IsInterior = 0x30;  // UInt8 (JIP, JG)
	constexpr std::uintptr_t kAspc_EnvironmentType = 0x4C;  // UInt32, ANAM value (JIP, JG)

	// BSGameSound / BSWin32GameSound (SOUN)
	constexpr std::uintptr_t kVtbl_BSWin32GameSound = 0x10A3BF4;  // (JIP, ST)
	constexpr std::uintptr_t kSoundVtbl_SetEnvironmentType = 0x18;  // void(UInt32), writes +0x154 (EXE: ret 4)
	constexpr std::uintptr_t kSoundVtbl_Play = 0x30;  // bool(bool loop), reads +0x198/+0x19C (EXE: ret 4)
	constexpr std::uintptr_t kSoundVtbl_SetVolume = 0x3C;  // bool(float volume) (JIP, JG slot 15)
	constexpr std::uintptr_t kSoundVtbl_Update = 0x44;  // bool(DWORD timeDelta) (JG slot 17; EXE: ret 4)
	constexpr std::uintptr_t kSoundVtbl_GetEmitterPosition = 0x54;  // void(NiPoint3&) (JG slot 21; EXE: ret 4, reads +0x218)

	constexpr std::uintptr_t kSound_ID = 0x004;
	constexpr std::uintptr_t kSound_TypeFlags = 0x008;  // SoundFlag bits (JG, JIP)
	constexpr std::uintptr_t kSound_StateFlags = 0x010;
	constexpr std::uint32_t kSoundState_Stopped = 0x10;  // (JIP)
	constexpr std::uint32_t kSoundState_Muted = 0x400;  // (JIP)
	constexpr std::uint32_t kSoundState_Loading = 0x1000;  // Set on a cache miss while load task runs (EXE: 0xADF34D)
	constexpr std::uintptr_t kSound_Duration = 0x014;  // UInt32, ms (JIP)
	constexpr std::uintptr_t kSound_StaticAttenuation = 0x018;  // UInt16, unit not verified (JIP: "dB * -1000")
	constexpr std::uintptr_t kSound_ReverbAttenuation = 0x01A;  // UInt16 (JG: usReverbAttenuation)
	constexpr std::uintptr_t kSound_FilePath = 0x036;  // char[]
	constexpr std::uintptr_t kSound_SourceSound = 0x134;  // TESSound*, set only when JIP's patch is active (JIP)
	constexpr std::uintptr_t kSound_MaxAttenuationDistance = 0x13C;  // float, game units (JIP)
	constexpr std::uintptr_t kSound_MinAttenuationDistance = 0x140;  // float, game units (JIP)
	constexpr std::uintptr_t kSound_EnvironmentType = 0x154;  // UInt32 (EXE: SetEnvironmentType writes it)

	// Infrastructure
	// Offset +0x1CC holds same object as +0x19C.
	constexpr std::uintptr_t kWin32Sound_Device = 0x198;  // IDirectSound8*
	constexpr std::uintptr_t kWin32Sound_Buffer = 0x19C;  // IDirectSoundBuffer8* (2D and 3D). Gives IKsPropertySet with DSOAL.
	constexpr std::uintptr_t kWin32Sound_Buffer3D = 0x1D4;  // IDirectSound3DBuffer*, 3D sounds only
	constexpr std::uintptr_t kWin32Sound_EmitterPosition = 0x218;  // NiPoint3. GetEmitterPosition reads it for 3D and 2DRadius sounds. (EXE)
	constexpr std::uintptr_t kWin32Sound_ProbeBegin = 0x198;  // Start of range holding DirectSound COM pointers
	constexpr std::uintptr_t kWin32Sound_ProbeEnd = 0x230;  // End of range. Object size from JIP. ST gives 0x2E0.

}
