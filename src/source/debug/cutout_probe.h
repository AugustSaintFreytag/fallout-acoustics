#pragma once

#include <cstdint>

namespace sea::debug {

	void OnCutoutPlayRequested(std::uint32_t soundId, std::uint32_t delayMilliseconds, std::uintptr_t caller);

	void OnCutoutSoundStarted(void* sound, bool played);

	void OnCacheLookup(std::uint32_t typeFlags, bool hit);

	void PollAudioCutoutProbe();

	void LogAudioCutoutSnapshot(const char* reason);

	void ResetAudioCutoutProbe();

}
