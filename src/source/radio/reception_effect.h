#pragma once

#include "audio/directsound.h"

namespace sea::radio {

	void ApplyReceptionToSource(IKsPropertySet* propertySet, float reception, float level, float sendLevel);

	void ApplyReceptionToRadioSound(void* gameSound);

}
