#pragma once

#include <mutex>

namespace sea {

	// Exclusive access to the value of a lockable until the end of the scope.
	template <typename Value>
	struct LockedValue {
		LockedValue(std::mutex& valueMutex, Value& valueToAccess) : guard(valueMutex), value(valueToAccess) {}

		Value* operator->() const {
			return &value;
		}

		Value& operator*() const& {
			return value;
		}

		// A temporary locked value unlocks at the end of the statement, so a reference would outlive the lock.
		Value& operator*() const&& = delete;

	private:
		std::lock_guard<std::mutex> guard;
		Value& value;
	};

	// A value that can only be accessed while locked.
	template <typename Value>
	struct Lockable {
		// Locks the value and returns access to the locked value.
		//
		// Thread: Any
		[[nodiscard]] LockedValue<Value> Lock() {
			return LockedValue<Value>(mutex, value);
		}

	private:
		std::mutex mutex;
		Value value{};
	};

}
