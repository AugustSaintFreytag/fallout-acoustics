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

	// Opens the log file at `path` and overwrites it. 
	// Other processes may read it while the game runs.
	void Open(const char* path) {
		auto logFile = g_logFile.Lock();

		if (logFile->file) {
			return;
		}

		logFile->file = _fsopen(path, "w", _SH_DENYWR);
		logFile->startTime = GetTickCount64();
	}

	// Writes one line with the milliseconds since `Open` and the thread ID. 
	// Lines longer than 1023 characters get truncated.
	//
	// Thread: Any
	void Write(const char* format, ...) {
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
