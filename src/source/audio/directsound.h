#pragma once

#include <Windows.h>
#include <mmsystem.h>  // WAVEFORMATEX. WIN32_LEAN_AND_MEAN removes it from Windows.h
#include <dsound.h>

#include <cstdint>

namespace sea::audio {

	bool IsDSoundObject(std::uint32_t address);

	bool SupportsInterface(IUnknown* object, REFIID iid);

	bool IsDSOALLoaded();

	IKsPropertySet* GetPropertySetFromBuffer(std::uint32_t buffer);

	std::uintptr_t DSoundBegin();
	std::uintptr_t DSoundEnd();

}
