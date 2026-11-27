#pragma once

#include <Grasp.h>

#if defined(ESP_PLATFORM) || defined(ESP32)
#include <grasp/freertos/Mutex.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace vault {

#if defined(ESP_PLATFORM) || defined(ESP32)
using VaultMutex = grasp::FreeRTOS::RecursiveMutex;
#else
// The control block follows grasp ownership; native OS mutex internals keep
// their corresponding OS creation/destruction contract. Initialization failure
// remains a fallible result even when C++ exceptions are disabled.
class VaultMutex {
    struct State {
#if defined(_WIN32)
        CRITICAL_SECTION mutex{};
#else
        pthread_mutex_t mutex{};
#endif
        bool initialized = false;
        State() noexcept = default;
        bool initialize() noexcept {
#if defined(_WIN32)
            initialized = InitializeCriticalSectionEx(&mutex, 0, 0) != 0;
#else
            pthread_mutexattr_t attributes;
            if (pthread_mutexattr_init(&attributes) != 0) return false;
            const int kind = pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_RECURSIVE);
            const int result = kind == 0 ? pthread_mutex_init(&mutex, &attributes) : kind;
            (void)pthread_mutexattr_destroy(&attributes);
            initialized = result == 0;
#endif
            return initialized;
        }
        ~State() noexcept {
            if (!initialized) return;
#if defined(_WIN32)
            DeleteCriticalSection(&mutex);
#else
            (void)pthread_mutex_destroy(&mutex);
#endif
        }
    };
    grasp::UniquePtr<State> state_;
  public:
    VaultMutex() noexcept = default;
    VaultMutex(const VaultMutex&) = delete;
    VaultMutex& operator=(const VaultMutex&) = delete;
    VaultMutex(VaultMutex&&) noexcept = default;
    VaultMutex& operator=(VaultMutex&&) noexcept = default;

    static VaultMutex create() noexcept {
        VaultMutex result;
        result.state_ = grasp::makeUnique<State>(grasp::Placement::Internal);
        if (result.state_ && !result.state_->initialize()) result.state_.reset();
        return result;
    }
    explicit operator bool() const noexcept { return static_cast<bool>(state_); }
    bool lock() noexcept {
        if (!state_) return false;
#if defined(_WIN32)
        EnterCriticalSection(&state_->mutex);
        return true;
#else
        return pthread_mutex_lock(&state_->mutex) == 0;
#endif
    }
    void unlock() noexcept {
        if (!state_) return;
#if defined(_WIN32)
        LeaveCriticalSection(&state_->mutex);
#else
        (void)pthread_mutex_unlock(&state_->mutex);
#endif
    }
    grasp::Region controlRegion() const noexcept { return grasp::regionOf(state_.get()); }
};
#endif

class VaultLock {
  public:
	VaultLock(VaultMutex &mutex, bool enabled)
	    : _mutex(mutex), _enabled(enabled), _locked(!enabled || mutex.lock()) {
	}

	~VaultLock() {
		if (_locked && _enabled) {
			_mutex.unlock();
		}
	}

	VaultLock(const VaultLock &) = delete;
	VaultLock &operator=(const VaultLock &) = delete;

	explicit operator bool() const {
		return _locked;
	}

  private:
	VaultMutex &_mutex;
	bool _enabled = true;
	bool _locked = false;
};

} // namespace vault
