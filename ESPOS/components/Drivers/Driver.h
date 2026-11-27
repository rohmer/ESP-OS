#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <utility>

class Driver {
public:
    using Uuid = std::array<std::uint8_t, 16>;

    virtual ~Driver() = default;

    const std::string &name() const noexcept { return name_; }
    const Uuid &uuid() const noexcept { return uuid_; }

protected:
    Driver(std::string name, Uuid uuid)
        : name_(std::move(name)), uuid_(uuid)
    {
    }

private:
    const std::string name_;
    const Uuid uuid_;
};
