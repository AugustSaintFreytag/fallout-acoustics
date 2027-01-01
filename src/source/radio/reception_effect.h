#pragma once

#include "audio/directsound.h"

namespace sea::radio {

	// Properties of a source for reception. Levels in dB.
	struct ReceptionProperties {
		float reception = 1.0f;  // [0, 1]
		float directLevel = 0.0f;
		float reverbLevel = 0.0f;
		float distortionLevel = 0.0f;
		LONG occlusion = 0;  // mB, high frequencies
	};

	void ApplyReceptionToSource(IKsPropertySet* propertySet, const ReceptionProperties& properties);

	void ApplyReceptionToRadioSound(void* gameSound);

	void ResetDistortionEffect(IKsPropertySet* propertySet);

}
