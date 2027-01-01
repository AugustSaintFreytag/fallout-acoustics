#include "radio/drift.h"

#include "config/settings.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace sea::radio {

	namespace {

		// Advances slow random drift by given seconds. Returns drift, [0, 1].
		float UpdateDrift(std::minstd_rand& random, float seconds) {
			static float driftTarget = 0.0f;
			static float drift = 0.0f;
			static float secondsToNextDrift = 0.0f;

			secondsToNextDrift -= seconds;

			if (secondsToNextDrift <= 0.0f) {
				driftTarget = std::uniform_real_distribution<float>(0.0f, 1.0f)(random);
				secondsToNextDrift = std::uniform_real_distribution<float>(1.5f, 4.0f)(random);
			}

			constexpr float driftTime = 1.0f;  // Seconds
			drift += (driftTarget - drift) * (1.0f - std::exp(-seconds / driftTime));

			return drift;
		}

		// Advances random dips by given seconds. Returns depth of current dip, [0, 1].
		float UpdateDip(std::minstd_rand& random, float weakness, float seconds) {
			static float dipDepth = 0.0f;
			static float dip = 0.0f;
			static float secondsToDipEnd = 0.0f;

			constexpr float dipsPerSecond = 0.25f;  // At no signal
			secondsToDipEnd -= seconds;

			if (secondsToDipEnd <= 0.0f && std::uniform_real_distribution<float>(0.0f, 1.0f)(random) < dipsPerSecond * weakness * seconds) {
				dipDepth = std::uniform_real_distribution<float>(0.4f, 1.0f)(random);
				secondsToDipEnd = std::uniform_real_distribution<float>(0.15f, 0.6f)(random);
			}

			float dipTarget = 0.0f;
			float dipTime = 0.3f;  // Seconds

			if (secondsToDipEnd > 0.0f) {
				dipTarget = dipDepth;
				dipTime = 0.08f;
			}

			dip += (dipTarget - dip) * (1.0f - std::exp(-seconds / dipTime));

			return dip;
		}

	}

	// Advances slow drift and random dips by given seconds.
	// Returns share of signal lost to fading, [0, 0.9].
	float UpdateFading(float signalShare, float seconds) {
		static std::minstd_rand random{std::random_device{}()};

		const float weakness = 1.0f - signalShare;
		const float drift = UpdateDrift(random, seconds);
		const float dip = UpdateDip(random, weakness, seconds);
		const float strength = config::Get().radio.receptionFading * std::min(weakness * 1.5f, 1.0f);

		return std::clamp(strength * (0.3f * drift + 0.6f * dip), 0.0f, 0.9f);
	}

}
