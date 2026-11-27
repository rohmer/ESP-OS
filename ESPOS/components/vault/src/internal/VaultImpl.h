#pragma once

#include "Vault.h"
#include "VaultMutex.h"

namespace vault {

struct VaultImpl {
	VaultImpl() noexcept : mutex(VaultMutex::create()) {
	}

	VaultConfig config{};
	bool initialized = false;
	VaultMutex mutex;
};

} // namespace vault
