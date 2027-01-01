#pragma once

#include <Windows.h>
#include <cstdint>

namespace sea::effects {

	bool IsUnderwaterMufflingActive();

	void ApplyUnderwaterMuffling(void* sound, bool isPlay);

	void ApplyUnderwaterMufflingToBuffer(std::uintptr_t buffer, bool isExempt = false, bool isPlay = false);

}
