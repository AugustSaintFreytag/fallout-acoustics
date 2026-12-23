#include "utils/log.h"

#include "utils/lockable.h"

#include <Windows.h>

#include <cstdarg>
#include <cstdio>

namespace sea::log {

	namespace {

		// An open log file and the time of opening.
		struct LogFile {
			std::FILE* file = nullptr;
			ULONGLONG startTime = 0;
		};

		// Thread: Any
		Lockable<LogFile> g_logFile;

	}

	// Opens the log file at the given path and overwrites previous content.
	void Open(const char* path) {
		auto logFile = g_logFile.Lock();

		if (logFile->file) {
			return;
		}

		// Other processes may read the log file while the game runs.
		logFile->file = _fsopen(path, "w", _SH_DENYWR);
		logFile->startTime = GetTickCount64();
	}

	// Writes one line to the log file.
	//
	// Thread: Any
	void Write(const char* format, ...) {
		// Longer lines get truncated.
		char line[1024];

		va_list arguments;
		va_start(arguments, format);
		std::vsnprintf(line, sizeof(line), format, arguments);
		va_end(arguments);

		auto logFile = g_logFile.Lock();

		if (!logFile->file) {
			return;
		}

		std::fprintf(logFile->file, "%8llu [%05lu] %s\n", GetTickCount64() - logFile->startTime, GetCurrentThreadId(), line);
		std::fflush(logFile->file);
	}

}
