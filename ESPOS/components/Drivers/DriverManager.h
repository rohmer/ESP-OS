#pragma once

#include <mutex>
#include <string_view>
#include <vector>

#include "Driver.h"

class DriverManager {
public:
    // The registry borrows drivers, which must outlive it.
    // Returns false if the UUID is already registered.
    bool register_driver(Driver &driver)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (find_by_uuid_locked(driver.uuid()) != nullptr) {
            return false;
        }
        drivers_.push_back(&driver);
        return true;
    }

    // Returns a snapshot in registration order.
    std::vector<Driver *> list_drivers() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return drivers_;
    }

    // Names are case-sensitive. If several match, returns the first registered.
    Driver *find_by_name(std::string_view name) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (Driver *driver : drivers_) {
            if (driver->name() == name) {
                return driver;
            }
        }
        return nullptr;
    }

    Driver *find_by_uuid(const Driver::Uuid &uuid) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return find_by_uuid_locked(uuid);
    }

private:
    Driver *find_by_uuid_locked(const Driver::Uuid &uuid) const
    {
        for (Driver *driver : drivers_) {
            if (driver->uuid() == uuid) {
                return driver;
            }
        }
        return nullptr;
    }

    mutable std::mutex mutex_;
    std::vector<Driver *> drivers_;
};
