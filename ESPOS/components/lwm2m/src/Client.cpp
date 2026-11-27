#include "lwm2m/Client.h"
#include "WakaamaHooks.h"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-enum-enum-conversion"
#endif
extern "C" {
#include "liblwm2m.h"
#include "er-coap-13/er-coap-13.h"
void transaction_step(lwm2m_context_t*, time_t, time_t*);
void prv_deleteTransactionList(lwm2m_context_t*);
}
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
#include <algorithm>
#include <cmath>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>
#include "BootstrapProtocol.h"

namespace {
struct Bridge {
    void* owner{};
    void* (*connect)(void*, std::uint16_t) noexcept{};
    void (*close)(void*, void*) noexcept{};
    std::uint8_t (*send)(void*, void*, lwm2m::Bytes) noexcept{};
    bool (*equal)(void*, void*, void*) noexcept{};
};
}
extern "C" void* lwm2m_connect_server(std::uint16_t id, void* user) {
    auto* bridge = static_cast<Bridge*>(user);
    return bridge && bridge->connect ? bridge->connect(bridge->owner, id) : nullptr;
}
extern "C" void lwm2m_close_connection(void* session, void* user) {
    auto* bridge = static_cast<Bridge*>(user);
    if (bridge && bridge->close) bridge->close(bridge->owner, session);
}
extern "C" std::uint8_t lwm2m_buffer_send(void* session, std::uint8_t* buffer, std::size_t count, void* user) {
    auto* bridge = static_cast<Bridge*>(user);
    return bridge && bridge->send ? bridge->send(bridge->owner, session, {buffer, count}) : COAP_503_SERVICE_UNAVAILABLE;
}
extern "C" bool lwm2m_session_is_equal(void* left, void* right, void* user) {
    auto* bridge = static_cast<Bridge*>(user);
    return bridge && bridge->equal && bridge->equal(bridge->owner, left, right);
}
extern "C" void lwm2m_session_remove(void*) {}

namespace lwm2m {
namespace {
constexpr std::size_t MaxResources = 128;
constexpr std::size_t MaxPacket = 2048;
constexpr std::uint32_t MaxWaitMs = 60000;
Result invalid(const char* message) noexcept { return Result::failure(Status::InvalidArgument, message); }
Result busy() noexcept { return Result::failure(Status::Busy, "LwM2M engine is in use"); }
Result notReady() noexcept { return Result::failure(Status::NotReady, "client is not registered"); }
struct PacketWipe {
    std::uint8_t* data;
    std::size_t size;
    ~PacketWipe() noexcept {
        volatile std::uint8_t* target = data;
        for (std::size_t index = 0; index < size; ++index) target[index] = 0;
    }
};
bool validMemoryPlacement(grasp::Placement placement) noexcept {
    return placement == grasp::Placement::Default || placement == grasp::Placement::Internal ||
        placement == grasp::Placement::PreferExternal || placement == grasp::Placement::RequireExternal;
}
bool validText(std::string_view value, std::size_t limit, bool allowEmpty = true) noexcept {
    if (value.size() > limit || (!allowEmpty && value.empty()) || (value.size() && !value.data())) return false;
    return value.find('\0') == std::string_view::npos;
}
bool validUtf8(Bytes value) noexcept {
    for (std::size_t i = 0; i < value.size();) {
        const auto first = value[i++];
        if (first < 0x80) continue;
        unsigned remaining;
        std::uint32_t code;
        std::uint32_t minimum;
        if (first >= 0xc2 && first <= 0xdf) { remaining = 1; code = first & 0x1f; minimum = 0x80; }
        else if (first >= 0xe0 && first <= 0xef) { remaining = 2; code = first & 0x0f; minimum = 0x800; }
        else if (first >= 0xf0 && first <= 0xf4) { remaining = 3; code = first & 7; minimum = 0x10000; }
        else return false;
        if (remaining > value.size() - i) return false;
        while (remaining--) {
            const auto next = value[i++];
            if ((next & 0xc0) != 0x80) return false;
            code = (code << 6) | (next & 0x3f);
        }
        if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
    }
    return true;
}
bool endpointCharacter(unsigned char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
        (value >= '0' && value <= '9') || value == '-' || value == '_' || value == '.' || value == '~';
}
Result validateUri(std::string_view value, const Endpoint& endpoint, SecurityMode mode) noexcept {
    if (!validText(value, 255, false)) return invalid("invalid server URI length");
    const bool secure = mode == SecurityMode::PreSharedKey;
    if (!value.starts_with("coap://") && !value.starts_with("coaps://")) return invalid("server URI must use coap:// or coaps://");
    if ((secure && !value.starts_with("coaps://")) || (!secure && !value.starts_with("coap://")))
        return Result::failure(Status::Unsupported, "URI scheme must match the configured security mode");
    auto authority = value.substr(secure ? 8 : 7);
    if (authority.empty() || authority.find_first_of("/?#@%\\") != std::string_view::npos) return invalid("server URI must contain only an authority");
    std::string_view host;
    std::string_view port;
    if (authority.front() == '[') {
        const auto close = authority.find(']');
        if (close == std::string_view::npos || close == 1 || endpoint.family != AddressFamily::IPv6) return invalid("invalid IPv6 authority");
        host = authority.substr(1, close - 1);
        for (char character : host) if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f') ||
            (character >= 'A' && character <= 'F') || character == ':' || character == '.')) return invalid("invalid IPv6 authority");
        if (close + 1 != authority.size()) {
            if (authority[close + 1] != ':') return invalid("invalid URI port");
            port = authority.substr(close + 2);
            if (port.empty()) return invalid("empty URI port");
        }
    } else {
        const auto colon = authority.find(':');
        host = authority.substr(0, colon);
        if (host.empty()) return invalid("empty server host");
        for (char character : host) if (!(endpointCharacter(static_cast<unsigned char>(character)) && character != '~')) return invalid("invalid server host");
        if (colon != std::string_view::npos) {
            port = authority.substr(colon + 1);
            if (port.empty()) return invalid("empty URI port");
        }
    }
    unsigned number = secure ? 5684 : 5683;
    if (!port.empty()) {
        number = 0;
        if (port.size() > 5) return invalid("invalid URI port");
        for (char character : port) {
            if (character < '0' || character > '9') return invalid("invalid URI port");
            number = number * 10 + static_cast<unsigned>(character - '0');
        }
    }
    if (!number || number > 65535 || number != endpoint.port) return invalid("URI port must match the configured endpoint");
    return Result::success();
}
Result resolveServer(DatagramTransport& transport, const ProvisionedServer& record, Endpoint& endpoint) noexcept {
    const auto valid = validateProvisionedServer(record);
    if (!valid) return valid;
    const auto authority = record.uri().substr(record.mode == SecurityMode::PreSharedKey ? 8 : 7);
    std::string_view host = authority, port;
    if (authority.front() == '[') {
        const auto close = authority.find(']');
        host = authority.substr(1, close - 1);
        if (close + 1 < authority.size()) port = authority.substr(close + 2);
    } else {
        const auto colon = authority.find(':');
        if (colon != std::string_view::npos) { host = authority.substr(0, colon); port = authority.substr(colon + 1); }
    }
    unsigned number = record.mode == SecurityMode::PreSharedKey ? 5684 : 5683;
    if (!port.empty()) {
        const auto parsed = std::from_chars(port.data(), port.data() + port.size(), number);
        if (parsed.ec != std::errc{} || parsed.ptr != port.data() + port.size()) return invalid("invalid provisioned URI port");
    }
    return transport.resolvePeer(host, static_cast<std::uint16_t>(number), endpoint);
}
std::uint8_t responseCode(const Result& result, std::uint8_t success) noexcept {
    if (result) return success;
    if (result.coapCode >= 128 && result.coapCode <= 191) return result.coapCode;
    switch (result.status) {
    case Status::InvalidArgument: case Status::Malformed: return COAP_400_BAD_REQUEST;
    case Status::Unsupported: return COAP_405_METHOD_NOT_ALLOWED;
    case Status::MessageTooLarge: return COAP_413_ENTITY_TOO_LARGE;
    case Status::Busy: case Status::ResourceLimit: return COAP_503_SERVICE_UNAVAILABLE;
    default: return COAP_500_INTERNAL_SERVER_ERROR;
    }
}
bool pathLess(Path left, Path right) noexcept {
    if (left.object != right.object) return left.object < right.object;
    if (left.instance != right.instance) return left.instance < right.instance;
    return left.resource < right.resource;
}
// Reject invalid framing before the provider's parser sees packet bytes.
bool validPacket(Bytes packet) noexcept {
    if (packet.size() < 4 || (packet[0] >> 6) != 1 || (packet[0] & 15) > 8 || packet.size() < 4u + (packet[0] & 15)) return false;
    const unsigned type = (packet[0] >> 4) & 3;
    if (packet[1] == 0) return packet.size() == 4 && (packet[0] & 15) == 0 && type != COAP_TYPE_NON;
    if (packet[1] < 32 && type > COAP_TYPE_NON) return false;
    if (packet[1] >= 32 && (type == COAP_TYPE_RST || (packet[1] >> 5) == 1 || (packet[1] >> 5) == 3 || (packet[1] >> 5) >= 6)) return false;
    std::size_t offset = 4u + (packet[0] & 15);
    std::size_t optionNumber = 0;
    while (offset < packet.size()) {
        const auto option = packet[offset++];
        if (option == 255) return offset < packet.size();
        std::size_t delta = option >> 4;
        std::size_t length = option & 15;
        auto extend = [&](std::size_t& number) {
            if (number == 15) return false;
            if (number == 13) {
                if (offset == packet.size()) return false;
                number = 13u + packet[offset++];
            } else if (number == 14) {
                if (packet.size() - offset < 2) return false;
                number = 269u + (static_cast<std::size_t>(packet[offset]) << 8) + packet[offset + 1];
                offset += 2;
            }
            return true;
        };
        if (!extend(delta) || !extend(length) || optionNumber + delta > 65535 || length > packet.size() - offset) return false;
        optionNumber += delta;
        switch (optionNumber) {
        case 1: case 4: if (length > 8) return false; break;
        case 5: if (length) return false; break;
        case 6: case 23: case 27: if (length > 3) return false; break;
        case 7: case 12: case 17: if (length > 2) return false; break;
        case 14: case 28: case 60: if (length > 4) return false; break;
        case 3: case 8: case 11: case 15: case 20: case 39: if (length > 255) return false; break;
        default: break;
        }
        offset += length;
    }
    return true;
}
} // namespace

struct Client::Impl {
    detail::AllocationBudget budget{};
    DatagramTransport* transport{};
    Endpoint endpoint{};
    Config config{};
    lwm2m_context_t* engine{};
    Resource* resources{};
    std::size_t resourceCount{};
    struct ObjectNode { lwm2m_object_t object{}; };
    ObjectNode* objects{};
    std::size_t objectCount{};
    lwm2m_list_t* instances{};
    std::size_t instanceCount{};
    std::uint8_t* packet{};
    struct Duplicate { std::uint64_t createdMs{}; std::size_t responseSize{}; std::uint16_t mid{}; bool occupied{}; };
    Duplicate* duplicates{};
    std::uint8_t* duplicateResponses{};
    std::size_t currentDuplicate{std::numeric_limits<std::size_t>::max()};
    char endpointName[129]{};
    char serverUri[256]{};
    std::uint8_t pskIdentity[MaxPskIdentityBytes]{}, pskKey[MaxPskKeyBytes]{};
    char manufacturer[65]{}, model[65]{}, serialNumber[65]{}, firmwareVersion[65]{};
    struct Session { bool active{}; } session{};
    Bridge bridge{};
    State state{State::Configured};
    Result ioResult{};
    bool activeOperation{}, closing{}, stopRequested{}, deregisterAcknowledged{};
    std::uint8_t rejectedCode{};
    std::size_t operationFailures{};
    struct Bootstrap {
        detail::BootstrapStage stage{};
        ProvisioningStore* store{};
        std::array<std::uint8_t, 4> requestToken{};
        std::uint16_t requestMid{};
        std::uint64_t deadline{}, retransmitAt{}, handoffAt{};
        unsigned transmissions{};
        bool requestAccepted{}, committed{}, acknowledgementSent{}, requirePsk{};
    };
    Bootstrap* bootstrap{};

    void begin() noexcept { activeOperation = true; ioResult = {}; rejectedCode = 0; operationFailures = budget.failures; }
    Result finish(Result result = {}) noexcept {
        activeOperation = false;
        if (!ioResult) { state = State::Failed; return ioResult; }
        return result;
    }
    static void* connect(void* owner, std::uint16_t id) noexcept {
        auto& self = *static_cast<Impl*>(owner);
        if (self.closing || id != self.config.securityInstanceId || !self.ioResult) return nullptr;
        self.session.active = true;
        return &self.session;
    }
    static void close(void* owner, void* handle) noexcept {
        auto& self = *static_cast<Impl*>(owner);
        if (handle == &self.session) self.session.active = false;
    }
    static std::uint8_t send(void* owner, void* handle, Bytes data) noexcept {
        auto& self = *static_cast<Impl*>(owner);
        if (self.closing || !self.ioResult || handle != &self.session || !self.session.active) return COAP_503_SERVICE_UNAVAILABLE;
        if (data.size() > self.config.maxPacketBytes) {
            self.ioResult = Result::failure(Status::MessageTooLarge, "outbound packet exceeds capacity");
            return COAP_413_ENTITY_TOO_LARGE;
        }
        // Retain the response before the send, so a lost ACK never repeats
        // an application write or execution on a retransmitted request.
        if (self.currentDuplicate < self.config.duplicateCacheEntries && data.size() >= 4 && data[1] >= 64 &&
            (((data[0] >> 4) & 3) == COAP_TYPE_ACK || ((data[0] >> 4) & 3) == COAP_TYPE_NON)) {
            auto& duplicate = self.duplicates[self.currentDuplicate];
            const auto mid = static_cast<std::uint16_t>((static_cast<unsigned>(data[2]) << 8) | data[3]);
            if (duplicate.mid == mid || ((data[0] >> 4) & 3) == COAP_TYPE_NON) {
                std::memcpy(self.duplicateResponses + self.currentDuplicate * self.config.maxPacketBytes, data.data(), data.size());
                duplicate.responseSize = data.size();
            }
        }
        const auto result = self.transport->sendTo(data, self.endpoint, self.config.sendTimeoutMs);
        if (!result || result.count != data.size()) {
            self.ioResult = Result::failure(result ? Status::TransportError : result.status, "datagram send failed");
            return COAP_503_SERVICE_UNAVAILABLE;
        }
        return COAP_NO_ERROR;
    }
    static bool equal(void* owner, void* left, void* right) noexcept {
        const auto& self = *static_cast<Impl*>(owner);
        return left == &self.session && right == &self.session;
    }
    const Resource* find(Path path) const noexcept {
        for (std::size_t i = 0; i < resourceCount; ++i) if (resources[i].path == path) return resources + i;
        return nullptr;
    }
    bool hasInstance(std::uint16_t object, std::uint16_t instance) const noexcept {
        if (object == 0) return instance == config.securityInstanceId;
        if (object == 1) return instance == config.serverInstanceId;
        if (object <= 3) return instance == 0 && object != 2;
        for (std::size_t i = 0; i < resourceCount; ++i) if (resources[i].path.object == object && resources[i].path.instance == instance) return true;
        return false;
    }
    static bool copyString(std::string_view source, char* destination, std::size_t capacity) noexcept {
        if (source.size() >= capacity) return false;
        if (!source.empty() && source.data() != destination) std::memcpy(destination, source.data(), source.size());
        destination[source.size()] = 0;
        return true;
    }
    void setConfig(const Config& value) noexcept {
        config = value;
        copyString(value.endpointName, endpointName, sizeof endpointName);
        copyString(value.serverUri, serverUri, sizeof serverUri);
        copyString(value.device.manufacturer, manufacturer, sizeof manufacturer);
        copyString(value.device.model, model, sizeof model);
        copyString(value.device.serialNumber, serialNumber, sizeof serialNumber);
        copyString(value.device.firmwareVersion, firmwareVersion, sizeof firmwareVersion);
        config.endpointName = endpointName; config.serverUri = serverUri;
        if (value.security.identity.data() != pskIdentity) {
            std::fill(std::begin(pskIdentity), std::end(pskIdentity), std::uint8_t{});
            if (!value.security.identity.empty()) std::memcpy(pskIdentity, value.security.identity.data(), value.security.identity.size());
        }
        if (value.security.key.data() != pskKey) {
            volatile std::uint8_t* secret = pskKey;
            for (std::size_t i = 0; i < sizeof pskKey; ++i) secret[i] = 0;
            if (!value.security.key.empty()) std::memcpy(pskKey, value.security.key.data(), value.security.key.size());
        }
        config.security.identity = {pskIdentity, value.security.identity.size()};
        config.security.key = {pskKey, value.security.key.size()};
        config.device.manufacturer = manufacturer; config.device.model = model;
        config.device.serialNumber = serialNumber; config.device.firmwareVersion = firmwareVersion;
    }
    std::uint8_t encode(const Value& value, ValueType expected, lwm2m_data_t& output) noexcept {
        if (value.type != expected) return COAP_500_INTERNAL_SERVER_ERROR;
        switch (expected) {
        case ValueType::Integer: lwm2m_data_encode_int(value.asInteger, &output); break;
        case ValueType::Float:
            if (!std::isfinite(value.asFloat)) return COAP_500_INTERNAL_SERVER_ERROR;
            lwm2m_data_encode_float(value.asFloat, &output); break;
        case ValueType::Boolean: lwm2m_data_encode_bool(value.asBoolean, &output); break;
        case ValueType::String: case ValueType::Opaque:
            if (value.data.size() > config.maxValueBytes || (value.data.size() && !value.data.data())) return COAP_413_ENTITY_TOO_LARGE;
            if (expected == ValueType::String && !validUtf8(value.data)) return COAP_500_INTERNAL_SERVER_ERROR;
            if (expected == ValueType::String) lwm2m_data_encode_nstring(reinterpret_cast<const char*>(value.data.data()), value.data.size(), &output);
            else lwm2m_data_encode_opaque(value.data.data(), value.data.size(), &output);
            if (value.data.size() && (!output.value.asBuffer.buffer || output.value.asBuffer.length != value.data.size())) return COAP_500_INTERNAL_SERVER_ERROR;
            break;
        }
        return COAP_205_CONTENT;
    }
    bool decode(const lwm2m_data_t& input, ValueType expected, Value& output) const noexcept {
        output.type = expected;
        switch (expected) {
        case ValueType::Integer: return lwm2m_data_decode_int(&input, &output.asInteger) != 0;
        case ValueType::Float: return lwm2m_data_decode_float(&input, &output.asFloat) && std::isfinite(output.asFloat);
        case ValueType::Boolean: return lwm2m_data_decode_bool(&input, &output.asBoolean) != 0;
        case ValueType::String: case ValueType::Opaque:
            if (input.type != LWM2M_TYPE_STRING && input.type != LWM2M_TYPE_OPAQUE) return false;
            if (input.value.asBuffer.length > config.maxValueBytes || (input.value.asBuffer.length && !input.value.asBuffer.buffer)) return false;
            output.data = {input.value.asBuffer.buffer, input.value.asBuffer.length};
            return expected != ValueType::String || validUtf8(output.data);
        }
        return false;
    }
    std::uint8_t readOne(Path path, lwm2m_data_t& data) noexcept {
        if (path.object == 0) {
            switch (path.resource) {
            case 0: return encode(Value::string(config.serverUri), ValueType::String, data);
            case 1: lwm2m_data_encode_bool(false, &data); break;
            case 2: lwm2m_data_encode_int(static_cast<std::uint8_t>(config.security.mode), &data); break;
            case 3: lwm2m_data_encode_opaque(config.security.identity.data(), config.security.identity.size(), &data); break;
            case 5: lwm2m_data_encode_opaque(config.security.key.data(), config.security.key.size(), &data); break;
            case 4: lwm2m_data_encode_opaque(nullptr, 0, &data); break;
            case 10: lwm2m_data_encode_int(config.shortServerId, &data); break;
            default: return COAP_404_NOT_FOUND;
            }
        } else if (path.object == 1) {
            switch (path.resource) {
            case 0: lwm2m_data_encode_int(config.shortServerId, &data); break;
            case 1: lwm2m_data_encode_int(config.lifetimeSeconds, &data); break;
            case 2: case 3: lwm2m_data_encode_int(0, &data); break;
            case 6: lwm2m_data_encode_bool(false, &data); break;
            case 7: lwm2m_data_encode_string("U", &data); if (!data.value.asBuffer.buffer) return COAP_500_INTERNAL_SERVER_ERROR; break;
            case 8: return COAP_405_METHOD_NOT_ALLOWED;
            default: return COAP_404_NOT_FOUND;
            }
        } else if (path.object == 3) {
            switch (path.resource) {
            case 0: return encode(Value::string(config.device.manufacturer), ValueType::String, data);
            case 1: return encode(Value::string(config.device.model), ValueType::String, data);
            case 2: return encode(Value::string(config.device.serialNumber), ValueType::String, data);
            case 3: return encode(Value::string(config.device.firmwareVersion), ValueType::String, data);
            case 4: return COAP_405_METHOD_NOT_ALLOWED;
            case 11: {
                auto* child = lwm2m_data_new(1);
                if (!child) return COAP_500_INTERNAL_SERVER_ERROR;
                child->id = 0; lwm2m_data_encode_int(0, child);
                lwm2m_data_encode_instances(child, 1, &data); break;
            }
            case 16: lwm2m_data_encode_string("U", &data); if (!data.value.asBuffer.buffer) return COAP_500_INTERNAL_SERVER_ERROR; break;
            default: return COAP_404_NOT_FOUND;
            }
        } else {
            const auto* resource = find(path);
            if (!resource) return COAP_404_NOT_FOUND;
            if (!resource->read) return COAP_405_METHOD_NOT_ALLOWED;
            Value value;
            const auto result = resource->read(path, value, resource->context);
            if (!result) return responseCode(result, COAP_205_CONTENT);
            return encode(value, resource->type, data);
        }
        return COAP_205_CONTENT;
    }
    std::size_t listResources(std::uint16_t object, std::uint16_t instance, std::uint16_t* output, bool discover) const noexcept {
        if (object == 0) {
            constexpr std::uint16_t ids[]{0, 1, 2, 3, 4, 5, 10};
            std::copy(std::begin(ids), std::end(ids), output); return std::size(ids);
        }
        if (object == 1) {
            constexpr std::uint16_t ids[]{0, 1, 2, 3, 6, 7, 8};
            const auto count = discover ? std::size(ids) : std::size(ids) - 1;
            std::copy_n(ids, count, output); return count;
        }
        if (object == 3) {
            constexpr std::uint16_t ids[]{0, 1, 2, 3, 11, 16, 4};
            const auto count = discover ? std::size(ids) : std::size(ids) - 1;
            std::copy_n(ids, count, output); return count;
        }
        std::size_t count = 0;
        for (std::size_t i = 0; i < resourceCount; ++i) if (resources[i].path.object == object &&
            resources[i].path.instance == instance && (discover || resources[i].read)) output[count++] = resources[i].path.resource;
        return count;
    }
    static std::uint8_t read(lwm2m_context_t*, std::uint16_t instance, int* count, lwm2m_data_t** output, lwm2m_object_t* object) noexcept {
        auto& self = *static_cast<Impl*>(object->userData);
        if (self.budget.failures != self.operationFailures) return COAP_503_SERVICE_UNAVAILABLE;
        if (!self.hasInstance(object->objID, instance)) return COAP_404_NOT_FOUND;
        if (*count == 0) {
            std::uint16_t ids[MaxResources]{};
            const auto size = self.listResources(object->objID, instance, ids, false);
            if (!size) return COAP_405_METHOD_NOT_ALLOWED;
            *output = lwm2m_data_new(static_cast<int>(size));
            if (!*output) return COAP_500_INTERNAL_SERVER_ERROR;
            *count = static_cast<int>(size);
            for (std::size_t i = 0; i < size; ++i) (*output)[i].id = ids[i];
        }
        if (*count < 0 || static_cast<std::size_t>(*count) > MaxResources || !*output) return COAP_400_BAD_REQUEST;
        for (int i = 0; i < *count; ++i) {
            const auto result = self.readOne({object->objID, instance, (*output)[i].id}, (*output)[i]);
            if (result != COAP_205_CONTENT) return result;
        }
        return COAP_205_CONTENT;
    }
    static std::uint8_t discover(lwm2m_context_t*, std::uint16_t instance, int* count, lwm2m_data_t** output, lwm2m_object_t* object) noexcept {
        auto& self = *static_cast<Impl*>(object->userData);
        if (self.budget.failures != self.operationFailures) return COAP_503_SERVICE_UNAVAILABLE;
        if (!self.hasInstance(object->objID, instance)) return COAP_404_NOT_FOUND;
        std::uint16_t ids[MaxResources]{};
        const auto size = self.listResources(object->objID, instance, ids, true);
        if (*count == 0) {
            if (!size) return COAP_404_NOT_FOUND;
            *output = lwm2m_data_new(static_cast<int>(size));
            if (!*output) return COAP_500_INTERNAL_SERVER_ERROR;
            *count = static_cast<int>(size);
            for (std::size_t i = 0; i < size; ++i) (*output)[i].id = ids[i];
        } else {
            if (*count < 0 || static_cast<std::size_t>(*count) > MaxResources || !*output) return COAP_400_BAD_REQUEST;
            for (int i = 0; i < *count; ++i) if (std::find(ids, ids + size, (*output)[i].id) == ids + size) return COAP_404_NOT_FOUND;
        }
        return COAP_205_CONTENT;
    }
    static std::uint8_t write(lwm2m_context_t*, std::uint16_t instance, int count, lwm2m_data_t* input, lwm2m_object_t* object, lwm2m_write_type_t) noexcept {
        auto& self = *static_cast<Impl*>(object->userData);
        if (self.budget.failures != self.operationFailures) return COAP_503_SERVICE_UNAVAILABLE;
        if (!self.hasInstance(object->objID, instance)) return COAP_404_NOT_FOUND;
        if (count != 1 || !input) return COAP_405_METHOD_NOT_ALLOWED; // atomic single-resource profile
        const Path path{object->objID, instance, input[0].id};
        if (path.object == 1 && path.resource == 1) {
            std::int64_t lifetime;
            if (!lwm2m_data_decode_int(input, &lifetime) || lifetime < 30 || lifetime > std::numeric_limits<std::int32_t>::max()) return COAP_400_BAD_REQUEST;
            self.config.lifetimeSeconds = static_cast<std::uint32_t>(lifetime);
            return COAP_204_CHANGED;
        }
        if (path.object <= 3) return COAP_405_METHOD_NOT_ALLOWED;
        const auto* resource = self.find(path);
        if (!resource) return COAP_404_NOT_FOUND;
        if (!resource->write) return COAP_405_METHOD_NOT_ALLOWED;
        Value value;
        if (!self.decode(input[0], resource->type, value)) return COAP_400_BAD_REQUEST;
        return responseCode(resource->write(path, value, resource->context), COAP_204_CHANGED);
    }
    static std::uint8_t execute(lwm2m_context_t*, std::uint16_t instance, std::uint16_t id, std::uint8_t* input, int count, lwm2m_object_t* object) noexcept {
        auto& self = *static_cast<Impl*>(object->userData);
        if (self.budget.failures != self.operationFailures) return COAP_503_SERVICE_UNAVAILABLE;
        if (!self.hasInstance(object->objID, instance)) return COAP_404_NOT_FOUND;
        if (count < 0 || static_cast<std::size_t>(count) > self.config.maxValueBytes || (count && !input)) return COAP_413_ENTITY_TOO_LARGE;
        const Path path{object->objID, instance, id};
        const Bytes arguments{input, static_cast<std::size_t>(count)};
        if (path.object == 1 && id == 8) {
            if (!arguments.empty()) return COAP_400_BAD_REQUEST;
            return static_cast<std::uint8_t>(lwm2m_update_registration(self.engine, self.config.shortServerId, false) ? COAP_503_SERVICE_UNAVAILABLE : COAP_204_CHANGED);
        }
        if (path.object == 3 && id == 4) {
            if (!arguments.empty()) return COAP_400_BAD_REQUEST;
            return self.config.device.reboot ? responseCode(self.config.device.reboot(path, arguments, self.config.device.context), COAP_204_CHANGED) : COAP_405_METHOD_NOT_ALLOWED;
        }
        const auto* resource = self.find(path);
        if (!resource) return COAP_404_NOT_FOUND;
        return resource->execute ? responseCode(resource->execute(path, arguments, resource->context), COAP_204_CHANGED) : COAP_405_METHOD_NOT_ALLOWED;
    }
    void initializeObject(ObjectNode& node, std::uint16_t id) noexcept {
        node.object.objID = id;
        node.object.userData = this;
        node.object.readFunc = &read;
        node.object.discoverFunc = &discover;
        node.object.writeFunc = &write;
        node.object.executeFunc = &execute;
    }
    void addInstance(ObjectNode& object, std::uint16_t id) noexcept {
        auto* current = object.object.instanceList;
        while (current) { if (current->id == id) return; current = current->next; }
        auto& node = instances[instanceCount++];
        node.id = id;
        object.object.instanceList = lwm2m_list_add(object.object.instanceList, &node);
    }
    void refreshState() noexcept {
        if (state == State::Failed) return;
        const auto* server = engine ? engine->serverList : nullptr;
        if (stopRequested) {
            state = !server || server->status == STATE_DEREGISTERED ? State::Stopped : State::Deregistering;
            return;
        }
        if (!server) return;
        switch (server->status) {
        case STATE_REGISTERED: case STATE_REG_UPDATE_NEEDED: case STATE_REG_FULL_UPDATE_NEEDED: case STATE_REG_UPDATE_PENDING:
            state = State::Registered; break;
        case STATE_REG_FAILED: state = State::Failed; break;
        default: state = State::Registering; break;
        }
    }
    void captureTransactionResult(Bytes input) noexcept {
        if (input[1] < 64) return;
        const auto tokenLength = input[0] & 15;
        const auto mid = static_cast<std::uint16_t>((static_cast<unsigned>(input[2]) << 8) | input[3]);
        for (auto* transaction = engine->transactionList; transaction; transaction = transaction->next) {
            const auto* request = static_cast<const coap_packet_t*>(transaction->message);
            if (!request || request->token_len != static_cast<unsigned>(tokenLength) || std::memcmp(request->token, input.data() + 4, tokenLength)) continue;
            if (((input[0] >> 4) & 3) == COAP_TYPE_ACK && transaction->mID != mid) continue;
            if (input[1] >= 128) rejectedCode = input[1];
            if (stopRequested && request->code == COAP_DELETE && input[1] == COAP_202_DELETED) deregisterAcknowledged = true;
            break;
        }
    }
    bool admitRequest(Bytes data) noexcept {
        currentDuplicate = std::numeric_limits<std::size_t>::max();
        const unsigned type = (data[0] >> 4) & 3;
        if ((type != COAP_TYPE_CON && type != COAP_TYPE_NON) || data[1] < 1 || data[1] > 4) return true;
        const auto mid = static_cast<std::uint16_t>((static_cast<unsigned>(data[2]) << 8) | data[3]);
        const auto now = detail::monotonicMs();
        std::size_t empty = config.duplicateCacheEntries;
        for (std::size_t i = 0; i < config.duplicateCacheEntries; ++i) {
            auto& duplicate = duplicates[i];
            if (duplicate.occupied && now - duplicate.createdMs >= 247000) duplicate.occupied = false;
            if (!duplicate.occupied) { if (empty == config.duplicateCacheEntries) empty = i; continue; }
            if (duplicate.mid != mid) continue;
            if (type == COAP_TYPE_CON && duplicate.responseSize) (void)send(this, &session, {duplicateResponses + i * config.maxPacketBytes, duplicate.responseSize});
            return false;
        }
        if (empty == config.duplicateCacheEntries) {
            if (type == COAP_TYPE_NON) return false;
            std::uint8_t response[12]{};
            const auto tokenLength = data[0] & 15;
            response[0] = static_cast<std::uint8_t>(0x60 | tokenLength);
            response[1] = COAP_503_SERVICE_UNAVAILABLE;
            response[2] = data[2]; response[3] = data[3];
            std::memcpy(response + 4, data.data() + 4, tokenLength);
            (void)send(this, &session, {response, static_cast<std::size_t>(4 + tokenLength)});
            return false;
        }
        currentDuplicate = empty;
        duplicates[empty] = {now, 0, mid, true};
        return true;
    }
    Result sendBootstrapRequest() noexcept {
        std::array<std::uint8_t, 160> request{};
        auto& bs = *bootstrap;
        request[0] = 0x44; request[1] = COAP_POST;
        request[2] = static_cast<std::uint8_t>(bs.requestMid >> 8);
        request[3] = static_cast<std::uint8_t>(bs.requestMid);
        std::copy(bs.requestToken.begin(), bs.requestToken.end(), request.begin() + 4);
        std::size_t size = 8;
        request[size++] = 0xb2; request[size++] = 'b'; request[size++] = 's';
        const auto querySize = config.endpointName.size() + 3;
        if (querySize < 13) request[size++] = static_cast<std::uint8_t>(0x40 | querySize);
        else { request[size++] = 0x4d; request[size++] = static_cast<std::uint8_t>(querySize - 13); }
        request[size++] = 'e'; request[size++] = 'p'; request[size++] = '=';
        std::memcpy(request.data() + size, config.endpointName.data(), config.endpointName.size());
        size += config.endpointName.size();
        const auto sent = send(this, &session, {request.data(), size});
        if (sent != COAP_NO_ERROR) return ioResult;
        const auto now = detail::monotonicMs();
        const auto shift = std::min(bs.transmissions, 4u);
        bs.retransmitAt = now + (std::uint64_t{2000} << shift);
        ++bs.transmissions;
        return {};
    }
    Result bootstrapResponse(const detail::BootstrapFrame& request, std::uint8_t code,
        std::string_view payload = {}) noexcept {
        std::array<std::uint8_t, 512> output{};
        const auto tokenSize = request.token.size();
        output[0] = static_cast<std::uint8_t>((request.type == COAP_TYPE_CON ? 0x60 : 0x50) | tokenSize);
        output[1] = code;
        const auto mid = request.type == COAP_TYPE_CON ? request.mid : engine->nextMID++;
        output[2] = static_cast<std::uint8_t>(mid >> 8); output[3] = static_cast<std::uint8_t>(mid);
        if (tokenSize) std::memcpy(output.data() + 4, request.token.data(), tokenSize);
        std::size_t size = 4 + tokenSize;
        if (!payload.empty()) {
            output[size++] = 0xc1; output[size++] = 40; // application/link-format.
            output[size++] = 255;
            if (payload.size() > output.size() - size) return Result::failure(Status::MessageTooLarge, "bootstrap discovery exceeds capacity");
            std::memcpy(output.data() + size, payload.data(), payload.size()); size += payload.size();
        }
        if (send(this, &session, {output.data(), size}) != COAP_NO_ERROR) return ioResult;
        return {};
    }
    Result bootstrapPacket(Bytes input) noexcept {
        const auto frame = detail::bootstrapFrame(input);
        auto& bs = *bootstrap;
        if (frame.code >= 64) {
            if (frame.token.size() != bs.requestToken.size() ||
                !std::equal(frame.token.begin(), frame.token.end(), bs.requestToken.begin()) ||
                (frame.type == COAP_TYPE_ACK && frame.mid != bs.requestMid)) return {};
            if (frame.code != COAP_204_CHANGED) {
                state = State::Failed;
                return Result::failure(Status::ServerError, "bootstrap request was rejected", frame.code);
            }
            if (frame.type == COAP_TYPE_CON) {
                const std::uint8_t ack[]{0x60, 0, static_cast<std::uint8_t>(frame.mid >> 8), static_cast<std::uint8_t>(frame.mid)};
                if (send(this, &session, ack) != COAP_NO_ERROR) return ioResult;
            }
            bs.requestAccepted = true;
            return {};
        }
        if (frame.code == 0) return {}; // Empty ACK waits for a matching separate response.
        if (!bs.requestAccepted) return bootstrapResponse(frame, COAP_401_UNAUTHORIZED);
        if (!frame.validPath || frame.hasBlock || frame.unknownCritical) return bootstrapResponse(frame, COAP_402_BAD_OPTION);
        if (frame.bootstrapPath && frame.code == COAP_POST) {
            if (!frame.payload.empty()) return bootstrapResponse(frame, COAP_400_BAD_REQUEST);
            if (!bs.committed) {
                const auto valid = detail::validateBootstrapStage(bs.stage, bs.requirePsk);
                if (!valid) return bootstrapResponse(frame, COAP_400_BAD_REQUEST);
                const auto stored = bs.store->commit(bs.stage.record);
                if (!stored) {
                    (void)bootstrapResponse(frame, COAP_500_INTERNAL_SERVER_ERROR);
                    state = State::Failed;
                    return Result::failure(stored.status, "bootstrap provisioning could not be durably committed", COAP_500_INTERNAL_SERVER_ERROR);
                }
                bs.committed = true;
            }
            const auto sent = bootstrapResponse(frame, COAP_204_CHANGED);
            if (sent && !bs.acknowledgementSent) {
                bs.acknowledgementSent = true;
                bs.handoffAt = detail::monotonicMs() + config.bootstrapHandoffDelayMs;
            }
            return sent;
        }
        if (bs.committed) return bootstrapResponse(frame, COAP_405_METHOD_NOT_ALLOWED);
        if (frame.bootstrapPath) return bootstrapResponse(frame, COAP_400_BAD_REQUEST);
        if (frame.code == COAP_DELETE) {
            if (!frame.payload.empty() || frame.pathCount > 2) return bootstrapResponse(frame, COAP_400_BAD_REQUEST);
            if (frame.pathCount == 0) bs.stage.clear();
            else if (frame.path[0] == 0) {
                if (frame.pathCount == 2 && frame.path[1] == config.securityInstanceId) return bootstrapResponse(frame, COAP_405_METHOD_NOT_ALLOWED);
                if (frame.pathCount == 1 || (bs.stage.securityPresent && bs.stage.record.securityInstanceId == frame.path[1])) {
                    bs.stage.record.serverUri.fill(0); bs.stage.record.uriSize = 0;
                    bs.stage.record.identity.fill(0); bs.stage.record.identitySize = 0;
                    volatile std::uint8_t* key = bs.stage.record.key.data();
                    for (std::size_t i = 0; i < bs.stage.record.key.size(); ++i) key[i] = 0;
                    bs.stage.record.keySize = 0; bs.stage.securityFields = 0; bs.stage.securityPresent = false; bs.stage.securityShortId = 0;
                }
            } else if (frame.path[0] == 1) {
                if (frame.pathCount == 1 || (bs.stage.serverPresent && bs.stage.record.serverInstanceId == frame.path[1])) {
                    bs.stage.serverFields = 0; bs.stage.serverPresent = false; bs.stage.serverShortId = 0;
                }
            } // Static application objects are retained, as permitted for Bootstrap-Delete.
            return bootstrapResponse(frame, COAP_202_DELETED);
        }
        if (frame.code == COAP_PUT) {
            const auto failures = budget.failures;
            const auto response = detail::bootstrapWrite(bs.stage, frame, config.securityInstanceId, bs.requirePsk);
            return bootstrapResponse(frame, budget.failures != failures ? COAP_503_SERVICE_UNAVAILABLE : response);
        }
        if (frame.code == COAP_GET && frame.accept == 40 && frame.pathCount <= 1 &&
            (!frame.pathCount || frame.path[0] <= 1)) {
            char description[192];
            const auto length = std::snprintf(description, sizeof description, "</0>;lwm2m=\"1.0\",</0/%u>;ssid=0,</1>,</3/0>", config.securityInstanceId);
            if (length <= 0 || static_cast<std::size_t>(length) >= sizeof description) return bootstrapResponse(frame, COAP_500_INTERNAL_SERVER_ERROR);
            return bootstrapResponse(frame, COAP_205_CONTENT, {description, static_cast<std::size_t>(length)});
        }
        return bootstrapResponse(frame, COAP_405_METHOD_NOT_ALLOWED);
    }
    void cleanup() noexcept {
        closing = true;
        if (engine) {
            // Upstream close destroys servers before invoking outstanding
            // transaction callbacks. Drain them while their owners still exist.
            prv_deleteTransactionList(engine);
            for (auto* server = engine->serverList; server; server = server->next) server->status = STATE_DEREGISTERED;
            lwm2m_close(engine);
            engine = nullptr;
        }
        lwm2m_free(resources); resources = nullptr;
        lwm2m_free(objects); objects = nullptr;
        lwm2m_free(instances); instances = nullptr;
        lwm2m_free(packet); packet = nullptr;
        lwm2m_free(duplicates); duplicates = nullptr;
        lwm2m_free(duplicateResponses); duplicateResponses = nullptr;
        if (bootstrap) { bootstrap->~Bootstrap(); lwm2m_free(bootstrap); bootstrap = nullptr; }
        volatile std::uint8_t* secret = pskKey;
        for (std::size_t i = 0; i < sizeof pskKey; ++i) secret[i] = 0;
        std::fill(std::begin(pskIdentity), std::end(pskIdentity), std::uint8_t{});
    }
};

Result Client::configure(DatagramTransport& transport, const Endpoint& endpoint, const Config& config, std::span<const Resource> resources) noexcept {
    if (impl_) return result_ = Result::failure(Status::Busy, "reset the current client before configuring");
    if (!endpoint.valid() || endpoint.multicast()) return result_ = invalid("a unicast server endpoint is required");
    const auto uriResult = validateUri(config.serverUri, endpoint, config.security.mode);
    if (!uriResult) return result_ = uriResult;
    if (config.security.mode != SecurityMode::NoSec && config.security.mode != SecurityMode::PreSharedKey)
        return result_ = invalid("unsupported security mode");
    if (config.security.mode == SecurityMode::NoSec) {
        if (!config.allowInsecure) return result_ = Result::failure(Status::Unsupported, "NoSec requires allowInsecure=true");
        if (transport.isSecure()) return result_ = Result::failure(Status::Unsupported, "NoSec requires a plaintext transport");
        if (!config.security.identity.empty() || !config.security.key.empty()) return result_ = invalid("NoSec must not contain PSK credentials");
    } else {
        if (!transport.isSecure()) return result_ = Result::failure(Status::Unsupported, "PSK requires a DTLS transport");
        if (config.security.identity.empty() || config.security.identity.size() > MaxPskIdentityBytes || !config.security.identity.data() ||
            config.security.key.size() < MinPskKeyBytes || config.security.key.size() > MaxPskKeyBytes || !config.security.key.data())
            return result_ = invalid("PSK identity/key lengths are invalid");
    }
    if (!validText(config.endpointName, 128, false)) return result_ = invalid("endpoint name must be 1..128 characters");
    for (unsigned char character : config.endpointName) if (!endpointCharacter(character)) return result_ = invalid("endpoint name must use URI unreserved characters");
    if (config.securityInstanceId == 65535 || config.serverInstanceId == 65535) return result_ = invalid("invalid core object instance ID");
    if (!config.shortServerId || config.shortServerId == 65535 || config.lifetimeSeconds < 30 || config.lifetimeSeconds > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) return result_ = invalid("invalid server ID or lifetime");
    if (config.maxPacketBytes < 128 || config.maxPacketBytes > MaxPacket || !config.maxValueBytes || config.maxValueBytes > 1024 ||
        !config.maxResources || config.maxResources > MaxResources || resources.size() > config.maxResources ||
        !config.duplicateCacheEntries || config.duplicateCacheEntries > 32 ||
        config.memoryBudgetBytes < 8192 || config.memoryBudgetBytes > 16 * 1024 * 1024 || config.maxAllocationBlocks < 8 || config.maxAllocationBlocks > 4096 ||
        !config.sendTimeoutMs || config.sendTimeoutMs > MaxWaitMs || !config.handshakeTimeoutMs || config.handshakeTimeoutMs > MaxWaitMs ||
        config.bootstrapTimeoutMs < 1000 || config.bootstrapTimeoutMs > 3600000 || config.bootstrapHandoffDelayMs > 10000 || !config.maxDatagramsPerPoll || config.maxDatagramsPerPoll > 64 || !validMemoryPlacement(config.placement)) return result_ = invalid("invalid capacity or timeout");
    if (!validText(config.device.manufacturer, 64) || !validText(config.device.model, 64) ||
        !validText(config.device.serialNumber, 64) || !validText(config.device.firmwareVersion, 64) ||
        !validUtf8(bytes(config.device.manufacturer)) || !validUtf8(bytes(config.device.model)) ||
        !validUtf8(bytes(config.device.serialNumber)) || !validUtf8(bytes(config.device.firmwareVersion))) return result_ = invalid("device strings must be UTF-8 with at most 64 bytes");
    if (resources.size() && !resources.data()) return result_ = invalid("null resource array");
    for (std::size_t i = 0; i < resources.size(); ++i) {
        const auto& resource = resources[i];
        if (!resource.path.valid() || resource.path.object < 4 || resource.type > ValueType::Opaque ||
            (!resource.read && !resource.write && !resource.execute) || (resource.execute && (resource.read || resource.write))) return result_ = invalid("invalid resource descriptor");
        for (std::size_t j = 0; j < i; ++j) if (resources[j].path == resource.path) return result_ = invalid("duplicate resource path");
    }
    auto* storage = grasp::allocate(sizeof(Impl), grasp::Placement::Internal);
    if (!storage) return result_ = Result::failure(Status::NoMemory, "client allocation failed");
    auto* self = new (storage) Impl;
    self->budget.limitBytes = config.memoryBudgetBytes;
    self->budget.limitBlocks = config.maxAllocationBlocks;
    self->budget.placement = config.placement;
    Result result;
    {
    detail::EngineScope scope(self->budget);
    if (!scope.acquired()) { self->~Impl(); grasp::free(self); return result_ = busy(); }
    self->transport = &transport; self->endpoint = endpoint; self->setConfig(config);
    self->bridge = {self, &Impl::connect, &Impl::close, &Impl::send, &Impl::equal};
    self->resourceCount = resources.size();
    self->packet = static_cast<std::uint8_t*>(lwm2m_malloc(config.maxPacketBytes));
    if (!resources.empty()) self->resources = static_cast<Resource*>(lwm2m_malloc(resources.size_bytes()));
    const auto capacity = resources.size() + 3;
    self->objects = static_cast<Impl::ObjectNode*>(lwm2m_malloc(capacity * sizeof(Impl::ObjectNode)));
    self->instances = static_cast<lwm2m_list_t*>(lwm2m_malloc(capacity * sizeof(lwm2m_list_t)));
    self->duplicates = static_cast<Impl::Duplicate*>(lwm2m_malloc(config.duplicateCacheEntries * sizeof(Impl::Duplicate)));
    self->duplicateResponses = static_cast<std::uint8_t*>(lwm2m_malloc(config.duplicateCacheEntries * config.maxPacketBytes));
    if (!self->packet || (!resources.empty() && !self->resources) || !self->objects || !self->instances ||
        !self->duplicates || !self->duplicateResponses) result = Result::failure(Status::NoMemory, "client buffers exceed memory budget");
    else {
        if (!resources.empty()) std::memcpy(self->resources, resources.data(), resources.size_bytes());
        if (self->resourceCount > 1) std::sort(self->resources, self->resources + self->resourceCount, [](const Resource& a, const Resource& b) { return pathLess(a.path, b.path); });
        const std::uint16_t builtin[]{0, 1, 3};
        for (auto id : builtin) {
            auto& node = self->objects[self->objectCount++]; self->initializeObject(node, id); self->addInstance(node, id == 0 ? config.securityInstanceId : id == 1 ? config.serverInstanceId : 0);
        }
        for (std::size_t i = 0; i < self->resourceCount; ++i) {
            const auto path = self->resources[i].path;
            auto* node = &self->objects[self->objectCount - 1];
            if (node->object.objID != path.object) { node = &self->objects[self->objectCount++]; self->initializeObject(*node, path.object); }
            self->addInstance(*node, path.instance);
        }
        self->engine = lwm2m_init(&self->bridge);
        if (!self->engine) result = Result::failure(Status::NoMemory, "engine allocation failed");
        else {
            lwm2m_object_t* list[MaxResources + 3]{};
            for (std::size_t i = 0; i < self->objectCount; ++i) list[i] = &self->objects[i].object;
            const int code = lwm2m_configure(self->engine, self->endpointName, nullptr, nullptr,
                static_cast<std::uint16_t>(self->objectCount), list);
            if (code != 0 || self->budget.failures) result = Result::failure(Status::NoMemory, "engine configuration failed", static_cast<std::uint8_t>(code));
        }
    }
    if (!result) { self->cleanup(); self->~Impl(); grasp::free(self); return result_ = result; }
    impl_ = self;
    }
    // DNS and DTLS handshakes run without the process-wide engine gate.
    self->activeOperation = true;
    result = transport.openSession(endpoint, self->config.security, config.handshakeTimeoutMs);
    if (result && config.security.mode == SecurityMode::PreSharedKey &&
        !transport.authenticatedFor(endpoint, self->config.security.identity, self->config.security.key))
        result = Result::failure(Status::AuthenticationFailed, "DTLS peer/credentials were not authenticated");
    self->activeOperation = false;
    if (!result) { self->state = State::Failed; (void)reset(); return result_ = result; }
    return result_ = Result::success();
}

Result Client::configureBootstrap(DatagramTransport& transport, const Endpoint& bootstrapServer,
    const Config& config, ProvisioningStore& store, std::span<const Resource> resources) noexcept {
    const auto configured = configure(transport, bootstrapServer, config, resources);
    if (!configured) return configured;
    auto& self = *impl_;
    Result result;
    {
        detail::EngineScope scope(self.budget);
        if (!scope.acquired()) { self.state = State::Failed; return result_ = busy(); }
        auto* memory = lwm2m_malloc(sizeof(Impl::Bootstrap));
        if (!memory) result = Result::failure(Status::NoMemory, "bootstrap staging allocation failed");
        else {
            self.bootstrap = new (memory) Impl::Bootstrap;
            auto& bs = *self.bootstrap;
            bs.store = &store;
            bs.requirePsk = config.security.mode == SecurityMode::PreSharedKey;
            bs.requestMid = self.engine->nextMID++;
            const auto token = static_cast<std::uint32_t>(bs.requestMid) ^ static_cast<std::uint32_t>(detail::monotonicMs());
            for (unsigned i = 0; i < bs.requestToken.size(); ++i) bs.requestToken[i] = static_cast<std::uint8_t>(token >> (i * 8));
            bs.deadline = detail::monotonicMs() + config.bootstrapTimeoutMs;
            self.session.active = true;
            self.state = State::Bootstrapping;
        }
    }
    if (!result) { (void)reset(); return result_ = result; }
    return result_ = {};
}

Result Client::restore(DatagramTransport& transport, const Config& baseConfig,
    ProvisioningStore& store, std::span<const Resource> resources) noexcept {
    if (impl_) return result_ = busy();
    ProvisionedServer record;
    auto result = store.load(record);
    if (!result) return result_ = result;
    result = validateProvisionedServer(record);
    if (!result) return result_ = result;
    if (baseConfig.security.mode == SecurityMode::PreSharedKey && record.mode != SecurityMode::PreSharedKey)
        return result_ = Result::failure(Status::AuthenticationFailed, "a secure client cannot restore a NoSec profile");
    Endpoint endpoint;
    result = resolveServer(transport, record, endpoint);
    if (!result) return result_ = result.status == Status::NotReady
        ? Result::failure(Status::TransportError, "provisioned server resolver is not ready") : result;
    Config restored = baseConfig;
    restored.serverUri = record.uri(); restored.security = record.security();
    restored.securityInstanceId = record.securityInstanceId; restored.serverInstanceId = record.serverInstanceId;
    restored.shortServerId = record.shortServerId; restored.lifetimeSeconds = record.lifetimeSeconds;
    result = configure(transport, endpoint, restored, resources);
    if (result.status == Status::NotReady)
        return result_ = Result::failure(Status::TransportError, "provisioned session transport is not ready");
    return result;
}

Result Client::poll(std::uint32_t timeoutMs) noexcept {
    if (!impl_) return result_ = Result::failure(Status::NotReady, "client is not configured");
    auto& self = *impl_;
    if (self.activeOperation) return busy();
    if (timeoutMs > MaxWaitMs) return result_ = invalid("poll timeout exceeds 60000 ms");
    if (self.state == State::Failed) return result_;
    if (self.state == State::Stopped) return result_ = Result::success();
    if (self.bootstrap && self.bootstrap->acknowledgementSent && detail::monotonicMs() >= self.bootstrap->handoffAt) {
        self.activeOperation = true;
        const auto& record = self.bootstrap->stage.record;
        Endpoint management;
        auto result = resolveServer(*self.transport, record, management);
        if (result) {
            self.transport->closeSession();
            result = self.transport->openSession(management, record.security(), self.config.handshakeTimeoutMs);
        }
        if (result && record.mode == SecurityMode::PreSharedKey &&
            !self.transport->authenticatedFor(management, record.identityBytes(), record.keyBytes()))
            result = Result::failure(Status::AuthenticationFailed, "provisioned DTLS peer/credentials were not authenticated");
        self.activeOperation = false;
        if (!result) { self.state = State::Failed; return result_ = result; }
        detail::EngineScope scope(self.budget);
        if (!scope.acquired()) return busy();
        Config managementConfig = self.config;
        managementConfig.serverUri = record.uri(); managementConfig.security = record.security();
        managementConfig.securityInstanceId = record.securityInstanceId; managementConfig.serverInstanceId = record.serverInstanceId;
        managementConfig.shortServerId = record.shortServerId; managementConfig.lifetimeSeconds = record.lifetimeSeconds;
        self.setConfig(managementConfig);
        self.endpoint = management;
        self.objects[0].object.instanceList->id = self.config.securityInstanceId;
        self.objects[1].object.instanceList->id = self.config.serverInstanceId;
        self.bootstrap->~Bootstrap(); lwm2m_free(self.bootstrap); self.bootstrap = nullptr;
        std::fill_n(self.duplicates, self.config.duplicateCacheEntries, Impl::Duplicate{});
        self.session.active = false; self.state = State::Configured;
        return result_ = {};
    }
    if (self.config.security.mode == SecurityMode::PreSharedKey &&
        !self.transport->authenticatedFor(self.endpoint, self.config.security.identity, self.config.security.key)) {
        self.state = State::Failed;
        return result_ = Result::failure(Status::AuthenticationFailed, "DTLS session is no longer authenticated");
    }
    detail::EngineScope scope(self.budget);
    if (!scope.acquired()) return busy();
    self.begin();
    const auto failures = self.budget.failures;
    if (self.bootstrap) {
        auto& bs = *self.bootstrap;
        if (!bs.committed && detail::monotonicMs() >= bs.deadline) {
            self.state = State::Failed;
            return result_ = self.finish(Result::failure(Status::Timeout, "bootstrap provisioning timed out"));
        }
        if (!bs.requestAccepted && detail::monotonicMs() >= bs.retransmitAt) {
            if (bs.transmissions >= 5) {
                self.state = State::Failed;
                return result_ = self.finish(Result::failure(Status::Timeout, "bootstrap request was not acknowledged"));
            }
            const auto sent = self.sendBootstrapRequest();
            if (!sent) return result_ = self.finish(sent);
        }
        const auto begin = detail::monotonicMs();
        for (std::uint16_t index = 0; index < self.config.maxDatagramsPerPoll && self.ioResult; ++index) {
            const auto now = detail::monotonicMs();
            const auto elapsed = now - begin;
            auto wait = index == 0 && elapsed < timeoutMs ? static_cast<std::uint32_t>(timeoutMs - elapsed) : 0;
            const auto until = bs.committed ? bs.handoffAt : bs.deadline;
            wait = static_cast<std::uint32_t>(std::min<std::uint64_t>(wait, until > now ? until - now : 0));
            if (!bs.requestAccepted) wait = static_cast<std::uint32_t>(std::min<std::uint64_t>(wait, bs.retransmitAt > now ? bs.retransmitAt - now : 0));
            Endpoint sender;
            const auto received = self.transport->receive({self.packet, self.config.maxPacketBytes}, sender, wait);
            if (received.status == Status::Timeout) break;
            if (!received) {
                if (received.status == Status::MessageTooLarge) continue;
                self.ioResult = Result::failure(received.status, "bootstrap receive failed"); break;
            }
            if (received.count > self.config.maxPacketBytes) { self.ioResult = Result::failure(Status::TransportError, "invalid bootstrap receive length"); break; }
            const PacketWipe wipe{self.packet, received.count};
            if (sender != self.endpoint || !received.count) continue;
            const Bytes input{self.packet, received.count};
            if (!validPacket(input) || !self.admitRequest(input)) continue;
            const auto handled = self.bootstrapPacket(input);
            self.currentDuplicate = std::numeric_limits<std::size_t>::max();
            if (!handled) { self.state = State::Failed; return result_ = self.finish(handled); }
            if (self.budget.failures != failures) {
                self.state = State::Failed;
                return result_ = self.finish(Result::failure(Status::NoMemory, "bootstrap memory budget exhausted"));
            }
        }
        return result_ = self.finish();
    }
    time_t timeout = static_cast<time_t>((timeoutMs + 999) / 1000);
    const int code = self.stopRequested ? (transaction_step(self.engine, lwm2m_gettime(), &timeout), 0) : lwm2m_step(self.engine, &timeout);
    if (code) {
        self.state = State::Failed;
        return result_ = self.finish(Result::failure(self.budget.failures != failures ? Status::NoMemory : Status::ServerError,
            "LwM2M session step failed", static_cast<std::uint8_t>(code)));
    }
    const auto begin = detail::monotonicMs();
    const std::uint64_t wait = timeout <= 0 ? 0 : std::min<std::uint64_t>(timeoutMs, static_cast<std::uint64_t>(timeout) * 1000);
    for (std::uint16_t i = 0; i < self.config.maxDatagramsPerPoll && self.ioResult; ++i) {
        const auto elapsed = detail::monotonicMs() - begin;
        const auto remaining = elapsed < wait ? static_cast<std::uint32_t>(wait - elapsed) : 0;
        Endpoint sender;
        const auto received = self.transport->receive({self.packet, self.config.maxPacketBytes}, sender, i == 0 ? remaining : 0);
        if (received.status == Status::Timeout) break;
        if (!received) {
            if (received.status == Status::MessageTooLarge) continue; // atomically discard oversized datagram
            self.ioResult = Result::failure(received.status, "datagram receive failed"); break;
        }
        if (received.count > self.config.maxPacketBytes) { self.ioResult = Result::failure(Status::TransportError, "invalid receive length"); break; }
        if (!(sender == self.endpoint) || !received.count) continue;
        const Bytes data{self.packet, received.count};
        if (!validPacket(data)) continue;
        if (!self.admitRequest(data)) continue;
        self.captureTransactionResult(data);
        lwm2m_handle_packet(self.engine, self.packet, static_cast<int>(received.count), &self.session);
        self.currentDuplicate = std::numeric_limits<std::size_t>::max();
        if (self.rejectedCode) { self.state = State::Failed; break; }
    }
    if (self.ioResult && self.state != State::Failed) {
        timeout = 0;
        const int next = self.stopRequested ? (transaction_step(self.engine, lwm2m_gettime(), &timeout), 0) : lwm2m_step(self.engine, &timeout);
        if (next) { self.state = State::Failed; self.ioResult = Result::failure(Status::ServerError, "LwM2M session step failed", static_cast<std::uint8_t>(next)); }
    }
    self.refreshState();
    if (self.budget.failures != failures) { self.state = State::Failed; return result_ = self.finish(Result::failure(Status::NoMemory, "LwM2M memory budget exhausted")); }
    if (self.rejectedCode) return result_ = self.finish(Result::failure(Status::ServerError, "server rejected the operation", self.rejectedCode));
    if (self.stopRequested && self.state == State::Stopped && !self.deregisterAcknowledged) {
        self.state = State::Failed;
        return result_ = self.finish(Result::failure(Status::Timeout, "deregistration was not acknowledged"));
    }
    if (self.state == State::Failed && self.ioResult) return result_ = self.finish(Result::failure(Status::SessionLost, "registration failed or expired"));
    return result_ = self.finish();
}

Result Client::updateRegistration(bool withObjects) noexcept {
    if (!impl_) return result_ = notReady();
    auto& self = *impl_;
    if (self.activeOperation) return busy();
    if (self.state != State::Registered || self.stopRequested) return result_ = notReady();
    detail::EngineScope scope(self.budget);
    if (!scope.acquired()) return busy();
    self.begin();
    const int code = lwm2m_update_registration(self.engine, self.config.shortServerId, withObjects);
    return result_ = self.finish(code ? Result::failure(Status::ServerError, "could not queue registration update", static_cast<std::uint8_t>(code)) : Result::success());
}
Result Client::deregister() noexcept {
    if (!impl_) return result_ = notReady();
    auto& self = *impl_;
    if (self.activeOperation) return busy();
    if (self.state == State::Stopped || self.state == State::Deregistering) return result_ = Result::success();
    if (self.state != State::Registered) return result_ = notReady();
    detail::EngineScope scope(self.budget);
    if (!scope.acquired()) return busy();
    self.begin();
    const auto failures = self.budget.failures;
    lwm2m_deregister(self.engine);
    self.stopRequested = true;
    self.refreshState();
    if (self.budget.failures != failures) { self.state = State::Failed; return result_ = self.finish(Result::failure(Status::NoMemory, "deregistration allocation failed")); }
    return result_ = self.finish();
}
Result Client::notify(Path path) noexcept {
    if (!impl_) return result_ = notReady();
    auto& self = *impl_;
    if (self.activeOperation) return busy();
    if (self.state != State::Registered || self.stopRequested) return result_ = notReady();
    if (!path.valid()) return result_ = invalid("notify needs a resource path");
    const auto* resource = self.find(path);
    if (!resource || !resource->read) return result_ = invalid("notify needs a configured readable resource");
    detail::EngineScope scope(self.budget);
    if (!scope.acquired()) return busy();
    lwm2m_uri_t uri;
    LWM2M_URI_RESET(&uri);
    uri.objectId = path.object; uri.instanceId = path.instance; uri.resourceId = path.resource;
    lwm2m_resource_value_changed(self.engine, &uri);
    return result_ = Result::success();
}
Result Client::reset() noexcept {
    if (!impl_) return result_ = Result::success();
    auto* self = impl_;
    if (self->activeOperation) return busy();
    auto* transport = self->transport;
    {
        detail::EngineScope scope(self->budget);
        if (!scope.acquired()) return busy();
        self->cleanup();
        self->~Impl(); grasp::free(self); impl_ = nullptr;
    }
    transport->closeSession();
    return result_ = Result::success();
}
Client::~Client() {
    if (impl_) {
        auto* self = impl_;
        auto* transport = self->transport;
        {
            detail::EngineScope scope(self->budget, true);
            self->cleanup(); self->~Impl(); grasp::free(self);
        }
        transport->closeSession();
    }
}
State Client::state() const noexcept { return impl_ ? impl_->state : State::Unconfigured; }
bool Client::configured() const noexcept { return impl_ != nullptr; }
bool Client::registered() const noexcept { return impl_ && impl_->state == State::Registered; }
Result Client::lastResult() const noexcept { return result_; }
MemoryUsage Client::memoryUsage() const noexcept {
    if (!impl_) return {};
    const auto& budget = impl_->budget;
    return {budget.usedBytes, budget.peakBytes, budget.usedBlocks, budget.peakBlocks, budget.failures};
}
} // namespace lwm2m
