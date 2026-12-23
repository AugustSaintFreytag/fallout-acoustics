#pragma once

#include "utils/lockable.h"

#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace sea::effects {

	// A record of filtered sound buffers with content hashes after filtering.
	struct FilteredBuffers {
		static constexpr std::size_t kMaxTrackedBuffers = 512;

		Lockable<std::unordered_map<std::uintptr_t, std::uint64_t>> contentHashes;

		bool Contains(std::uintptr_t buffer, std::uint64_t contentHash) {
			auto hashes = contentHashes.Lock();
			const auto entry = hashes->find(buffer);

			if (entry == hashes->end()) {
				return false;
			}

			// The engine reuses buffers. The same hash means the buffer holds no new data and is already filtered.
			return entry->second == contentHash;
		}

		void Remember(std::uintptr_t buffer, std::uint64_t contentHash) {
			auto hashes = contentHashes.Lock();

			// Released buffers are never removed, so the map is cleared when it grows too large.
			if (hashes->size() >= kMaxTrackedBuffers) {
				hashes->clear();
			}

			(*hashes)[buffer] = contentHash;
		}
	};

}
