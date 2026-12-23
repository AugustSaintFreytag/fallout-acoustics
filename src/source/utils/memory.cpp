#include "utils/memory.h"

#include <Windows.h>
#include <Psapi.h>

#include <cstddef>
#include <cstring>

namespace sea::mem {

	namespace {

		constexpr std::uint8_t kJumpOpcode = 0xE9;
		constexpr std::uint8_t kNopOpcode = 0x90;
		constexpr std::size_t kJumpSize = 5;

		constexpr std::size_t kTrampolinePoolSize = 4096;
		constexpr std::size_t kTrampolineAlignment = 16;

		// Thread: Main
		std::uint8_t* g_trampolinePool = nullptr;
		std::size_t g_trampolinePoolUsed = 0;

		// Allocates executable memory for a trampoline. Returns null if the pool is full.
		std::uint8_t* AllocateTrampoline(std::size_t size) {
			if (!g_trampolinePool) {
				g_trampolinePool = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, kTrampolinePoolSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));

				if (!g_trampolinePool) {
					return nullptr;
				}
			}

			const std::size_t alignedSize = (size + kTrampolineAlignment - 1) & ~(kTrampolineAlignment - 1);

			if (g_trampolinePoolUsed + alignedSize > kTrampolinePoolSize) {
				return nullptr;
			}

			std::uint8_t* trampoline = g_trampolinePool + g_trampolinePoolUsed;
			g_trampolinePoolUsed += alignedSize;

			return trampoline;
		}

		void WriteJump(std::uint8_t* instruction, std::uintptr_t target) {
			const std::uintptr_t nextInstruction = reinterpret_cast<std::uintptr_t>(instruction) + kJumpSize;

			const auto relativeTarget = static_cast<std::int32_t>(target - nextInstruction);

			instruction[0] = kJumpOpcode;
			std::memcpy(instruction + 1, &relativeTarget, sizeof(relativeTarget));
		}

	}

	// Reads 4 bytes from the given address. Returns false if the address cannot be read.
	bool SafeRead32(const void* address, std::uint32_t& out) {
		__try {
			out = *static_cast<const volatile std::uint32_t*>(address);

			return true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	// Replaces a pointer in read-only memory.
	// Returns the previous pointer, or null if the replacement failed.
	void* PatchPointer(std::uintptr_t slot, void* replacement) {
		auto* target = reinterpret_cast<void**>(slot);
		DWORD oldProtection = 0;

		if (!VirtualProtect(target, sizeof(void*), PAGE_READWRITE, &oldProtection)) {
			return nullptr;
		}

		void* previous = *target;
		*target = replacement;
		VirtualProtect(target, sizeof(void*), oldProtection, &oldProtection);

		return previous;
	}

	// Redirects a call instruction to the given replacement.
	// Returns false if the instruction is not a call to the expected target.
	bool PatchCall(std::uintptr_t callAddress, std::uintptr_t expectedTarget, void* replacement) {
		constexpr std::uint8_t kCallOpcode = 0xE8;
		constexpr std::size_t kCallSize = 5;

		auto* instruction = reinterpret_cast<std::uint8_t*>(callAddress);

		if (instruction[0] != kCallOpcode) {
			return false;
		}

		auto* relativeTarget = reinterpret_cast<std::int32_t*>(callAddress + 1);
		const std::uintptr_t nextInstruction = callAddress + kCallSize;

		// If another plugin patched the call before, the call is left alone.
		if (nextInstruction + *relativeTarget != expectedTarget) {
			return false;
		}

		DWORD oldProtection = 0;

		if (!VirtualProtect(relativeTarget, sizeof(std::int32_t), PAGE_EXECUTE_READWRITE, &oldProtection)) {
			return false;
		}

		*relativeTarget = static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(replacement) - nextInstruction);
		VirtualProtect(relativeTarget, sizeof(std::int32_t), oldProtection, &oldProtection);
		FlushInstructionCache(GetCurrentProcess(), instruction, kCallSize);

		return true;
	}

	// Overwrites code at the given address with the replacement bytes.
	// Returns false if the current bytes differ from the expected bytes.
	//
	// Thread: Main
	bool PatchBytes(std::uintptr_t address, const std::uint8_t* expectedBytes, const std::uint8_t* replacement, std::size_t length) {
		auto* code = reinterpret_cast<std::uint8_t*>(address);

		if (std::memcmp(code, expectedBytes, length) != 0) {
			return false;
		}

		DWORD oldProtection = 0;

		if (!VirtualProtect(code, length, PAGE_EXECUTE_READWRITE, &oldProtection)) {
			return false;
		}

		std::memcpy(code, replacement, length);
		VirtualProtect(code, length, oldProtection, &oldProtection);
		FlushInstructionCache(GetCurrentProcess(), code, length);

		return true;
	}

	// Redirects a function to the given hook.
	// Returns a trampoline to the original function, or null if the current bytes differ from the expected bytes.
	//
	// Thread: Main
	void* DetourFunction(std::uintptr_t address, const std::uint8_t* expectedBytes, std::size_t length, void* hook) {
		auto* function = reinterpret_cast<std::uint8_t*>(address);

		if (length < kJumpSize || std::memcmp(function, expectedBytes, length) != 0) {
			return nullptr;
		}

		std::uint8_t* trampoline = AllocateTrampoline(length + kJumpSize);

		if (!trampoline) {
			return nullptr;
		}

		// Replaced bytes must be whole instructions without relative addresses to run from the trampoline.
		std::memcpy(trampoline, function, length);
		WriteJump(trampoline + length, address + length);

		DWORD oldProtection = 0;

		if (!VirtualProtect(function, length, PAGE_EXECUTE_READWRITE, &oldProtection)) {
			return nullptr;
		}

		WriteJump(function, reinterpret_cast<std::uintptr_t>(hook));
		std::memset(function + kJumpSize, kNopOpcode, length - kJumpSize);

		VirtualProtect(function, length, oldProtection, &oldProtection);
		FlushInstructionCache(GetCurrentProcess(), function, length);

		return trampoline;
	}

	// Returns the file name of the module at the given address, or "?" if unknown.
	const char* ModuleNameAt(std::uintptr_t address, char* buffer, unsigned long size) {
		HMODULE module = nullptr;
		const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;

		if (!GetModuleHandleExA(flags, reinterpret_cast<LPCSTR>(address), &module) || !GetModuleFileNameA(module, buffer, size)) {
			return "?";
		}

		const char* fileName = std::strrchr(buffer, '\\');

		if (!fileName) {
			return buffer;
		}

		return fileName + 1;
	}

	// Returns the address range of a loaded module. Returns an empty range if not loaded.
	ModuleRange GetModuleRange(const char* moduleName) {
		ModuleRange range;
		// If no module name is given, the range is of the game executable.
		HMODULE module = GetModuleHandleA(moduleName);
		MODULEINFO moduleInfo{};

		if (!module || !GetModuleInformation(GetCurrentProcess(), module, &moduleInfo, sizeof(moduleInfo))) {
			return range;
		}

		range.begin = reinterpret_cast<std::uintptr_t>(moduleInfo.lpBaseOfDll);
		range.end = range.begin + moduleInfo.SizeOfImage;

		return range;
	}

}
