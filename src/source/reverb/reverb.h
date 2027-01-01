#pragma once

#include "audio/directsound.h"

namespace sea::reverb {

	bool ToggleBypass();

	void RefreshEnvironment(IKsPropertySet* propertySet);

	bool IsBypassed();

	const char* OnSoundPlay(void* gameSound);

}
