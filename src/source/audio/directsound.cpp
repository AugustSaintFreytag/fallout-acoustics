#include "audio/directsound.h"

#include "utils/memory.h"

namespace sea::audio {

	namespace {

		const mem::ModuleRange& DSoundRange() {
			static const mem::ModuleRange range = mem::GetModuleRange("dsound.dll");

			return range;
		}

	}

	// Checks if the given address holds a DirectSound object.
	bool IsDSoundObject(std::uint32_t address) {
		if (address == 0) {
			return false;
		}

		std::uint32_t vtable = 0;

		if (!mem::SafeRead32(reinterpret_cast<void*>(address), vtable)) {
			return false;
		}

		// DSOAL replaces `dsound.dll`, so DSOAL objects pass as well.
		return DSoundRange().Contains(vtable);
	}

	// Checks if the given object supports the given interface.
	bool SupportsInterface(IUnknown* object, REFIID iid) {
		IUnknown* result = nullptr;

		if (FAILED(object->QueryInterface(iid, reinterpret_cast<void**>(&result))) || !result) {
			return false;
		}

		result->Release();

		return true;
	}

	// Checks if DSOAL replaces DirectSound.
	bool IsDSOALLoaded() {
		// `dsoal-aldrv.dll` is the OpenAL driver of DSOAL.
		return GetModuleHandleA("dsoal-aldrv.dll") != nullptr;
	}

	// Returns the EAX property set of a given DirectSound buffer.
	// Returns null if the buffer has none. 
	// 
	// Note: Property sets returned here need to be manually released.
	IKsPropertySet* GetPropertySetFromBuffer(std::uint32_t buffer) {
		if (!IsDSoundObject(buffer) || !IsDSOALLoaded()) {
			return nullptr;
		}

		IKsPropertySet* propertySet = nullptr;
		const HRESULT result = reinterpret_cast<IUnknown*>(buffer)->QueryInterface(IID_IKsPropertySet, reinterpret_cast<void**>(&propertySet));

		if (FAILED(result)) {
			return nullptr;
		}

		return propertySet;
	}

	// Returns the start of the `dsound.dll` address range, or 0 if not loaded.
	std::uintptr_t DSoundBegin() {
		return DSoundRange().begin;
	}

	std::uintptr_t DSoundEnd() {
		return DSoundRange().end;
	}

}
