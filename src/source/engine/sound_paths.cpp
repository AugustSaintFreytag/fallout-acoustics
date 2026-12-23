#include "engine/sound_paths.h"

#include <cctype>
#include <cstddef>
#include <string_view>

namespace sea::engine {

	namespace {

		constexpr std::size_t kMaxPathLength = 260;

		constexpr std::string_view kWeaponFolder = "sound\\fx\\wpn\\";
		constexpr std::string_view kAmbienceFolder = "sound\\fx\\amb\\";
		constexpr std::string_view kExplosionFolder = "sound\\fx\\fx\\explosion\\";
		constexpr std::string_view kFireMarker = "_fire";
		constexpr std::string_view kLoopMarker = "loop";
		constexpr std::string_view kLoopSuffix = "_lp";

		// Folder of breathing and grunts from Enhanced Movement.
		constexpr std::string_view kEnhancedMovementFolder = "sound\\fx\\emsprint\\";

		// Copies the given path into the buffer in lower case with backslashes.
		// Returns the length of the copy.
		std::size_t NormalizePath(const char* path, char* buffer) {
			std::size_t length = 0;

			while (length < kMaxPathLength && path[length] != '\0') {
				char character = static_cast<char>(std::tolower(static_cast<unsigned char>(path[length])));

				if (character == '/') {
					character = '\\';
				}

				buffer[length] = character;
				++length;
			}

			return length;
		}

		// Returns the file name of the given path without extension.
		std::string_view FileStem(std::string_view path) {
			const std::size_t slash = path.rfind('\\');

			if (slash != std::string_view::npos) {
				path.remove_prefix(slash + 1);
			}

			const std::size_t dot = path.rfind('.');

			if (dot != std::string_view::npos) {
				path.remove_suffix(path.size() - dot);
			}

			return path;
		}

		// Checks if the given file name has the fire marker as a whole word.
		bool HasFireMarker(std::string_view stem) {
			std::size_t position = stem.find(kFireMarker);

			while (position != std::string_view::npos) {
				const std::size_t next = position + kFireMarker.size();

				// If the marker ends a word, name is a match, like `_fire_2d` and `_fire01` but not `_firelance`.
				if (next == stem.size() || stem[next] == '_' || std::isdigit(static_cast<unsigned char>(stem[next]))) {
					return true;
				}

				position = stem.find(kFireMarker, next);
			}

			return false;
		}

	}

	// Returns the kind of gunfire for the given sound path.
	GunfireKind ClassifyGunfirePath(const char* path) {
		char buffer[kMaxPathLength];
		const std::string_view normalized(buffer, NormalizePath(path, buffer));

		// If outside of the weapon folder, sound is no gunfire. Vanilla and most mods keep weapon sounds there.
		if (normalized.find(kWeaponFolder) == std::string_view::npos) {
			return GunfireKind::None;
		}

		const std::string_view stem = FileStem(normalized);

		if (!HasFireMarker(stem)) {
			return GunfireKind::None;
		}

		if (stem.find(kLoopMarker) != std::string_view::npos || stem.ends_with(kLoopSuffix)) {
			return GunfireKind::Loop;
		}

		return GunfireKind::Shot;
	}

	// Checks if the given sound path is in the ambience folder.
	bool IsAmbiencePath(const char* path) {
		char buffer[kMaxPathLength];
		const std::string_view normalized(buffer, NormalizePath(path, buffer));

		return normalized.find(kAmbienceFolder) != std::string_view::npos;
	}

	// Checks if the given sound path is in the explosion folder.
	bool IsExplosionPath(const char* path) {
		char buffer[kMaxPathLength];
		const std::string_view normalized(buffer, NormalizePath(path, buffer));

		// Vanilla, DLCs, and TTW keep all explosion sounds in the explosion folder.
		return normalized.find(kExplosionFolder) != std::string_view::npos;
	}

	// Checks if the given sound path is a player vocal outside of voice lines.
	bool IsPlayerVocalPath(const char* path) {
		char buffer[kMaxPathLength];
		const std::string_view normalized(buffer, NormalizePath(path, buffer));

		// Enhanced Movement only plays vocals on the player.
		return normalized.find(kEnhancedMovementFolder) != std::string_view::npos;
	}

}
