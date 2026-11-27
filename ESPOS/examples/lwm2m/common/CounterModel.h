#pragma once
#include <Lwm2m.h>
#include <array>
#include <cmath>
#include <cstring>

// Application state is fixed storage. The client copies descriptors, while this
// state and the callback context must remain alive until Client::reset().
struct CounterModel {
    std::int64_t counter{7};
    std::array<char, 64> label{'E', 'S', 'P', '-', 'O', 'S'};
    std::size_t labelSize{6};
    bool enabled{true};
    double temperature{23.5};
    std::array<std::uint8_t, 64> blob{1, 2, 3};
    std::size_t blobSize{3};
    std::uint8_t changed{0};
    unsigned executeCount{0};

    static lwm2m::Result read(lwm2m::Path path, lwm2m::Value& output, void* context) noexcept {
        auto& model = *static_cast<CounterModel*>(context);
        switch (path.resource) {
        case 0: output = lwm2m::Value::integer(model.counter); break;
        case 1: output = lwm2m::Value::string({model.label.data(), model.labelSize}); break;
        case 3: output = lwm2m::Value::boolean(model.enabled); break;
        case 4: output = lwm2m::Value::real(model.temperature); break;
        case 5: output = lwm2m::Value::opaque({model.blob.data(), model.blobSize}); break;
        default: return lwm2m::Result::failure(lwm2m::Status::InvalidArgument, "unknown resource");
        }
        return lwm2m::Result::success();
    }

    static lwm2m::Result write(lwm2m::Path path, const lwm2m::Value& value, void* context) noexcept {
        auto& model = *static_cast<CounterModel*>(context);
        switch (path.resource) {
        case 0:
            if (value.asInteger < 0 || value.asInteger > 1000000) return invalid();
            model.counter = value.asInteger;
            break;
        case 1:
            if (value.data.size() > model.label.size()) return invalid();
            if (!value.data.empty()) std::memcpy(model.label.data(), value.data.data(), value.data.size());
            model.labelSize = value.data.size();
            break;
        case 3: model.enabled = value.asBoolean; break;
        case 4:
            if (!std::isfinite(value.asFloat) || value.asFloat < -100 || value.asFloat > 150) return invalid();
            model.temperature = value.asFloat;
            break;
        case 5:
            if (value.data.size() > model.blob.size()) return invalid();
            if (!value.data.empty()) std::memcpy(model.blob.data(), value.data.data(), value.data.size());
            model.blobSize = value.data.size();
            break;
        default: return invalid();
        }
        model.changed |= static_cast<std::uint8_t>(1u << path.resource);
        return lwm2m::Result::success();
    }

    static lwm2m::Result increment(lwm2m::Path, lwm2m::Bytes arguments, void* context) noexcept {
        if (!arguments.empty()) return invalid();
        auto& model = *static_cast<CounterModel*>(context);
        if (model.counter == 1000000) return invalid();
        ++model.counter;
        ++model.executeCount;
        model.changed |= 1;
        return lwm2m::Result::success();
    }

    std::array<lwm2m::Resource, 6> resources() noexcept {
        using namespace lwm2m;
        return {{{{10250, 0, 0}, ValueType::Integer, read, write, nullptr, this},
                 {{10250, 0, 1}, ValueType::String, read, write, nullptr, this},
                 {{10250, 0, 2}, ValueType::Integer, nullptr, nullptr, increment, this},
                 {{10250, 0, 3}, ValueType::Boolean, read, write, nullptr, this},
                 {{10250, 0, 4}, ValueType::Float, read, write, nullptr, this},
                 {{10250, 0, 5}, ValueType::Opaque, read, write, nullptr, this}}};
    }

    // Call after poll(), never from a resource callback: client calls are
    // serialized and reentry is rejected. Retry flags remain set on failure.
    lwm2m::Result flushNotifications(lwm2m::Client& client) noexcept {
        for (std::uint16_t id = 0; id <= 5; ++id) {
            const auto mask = static_cast<std::uint8_t>(1u << id);
            if ((changed & mask) != 0) {
                const auto result = client.notify({10250, 0, id});
                if (!result) return result;
                changed &= static_cast<std::uint8_t>(~mask);
            }
        }
        return lwm2m::Result::success();
    }
private:
    static lwm2m::Result invalid() noexcept {
        return lwm2m::Result::failure(lwm2m::Status::InvalidArgument, "invalid counter value or arguments");
    }
};
