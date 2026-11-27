#pragma once
#include <lwm2m/ProvisioningStore.h>
#include <array>
#include <charconv>
#include <cstring>
#include <limits>

namespace lwm2m::detail {
// Borrowed views into one structurally validated CoAP packet.
struct BootstrapFrame {
    std::uint8_t type{}, code{};
    std::uint16_t mid{};
    Bytes token{}, payload{};
    std::array<std::uint16_t, 3> path{};
    unsigned pathCount{};
    bool bootstrapPath{}, validPath{true}, hasFormat{}, hasBlock{}, unknownCritical{};
    std::uint32_t format{}, accept{0xffffffffu};
};
inline BootstrapFrame bootstrapFrame(Bytes input) noexcept {
    BootstrapFrame frame;
    frame.type = static_cast<std::uint8_t>((input[0] >> 4) & 3);
    frame.code = input[1]; frame.mid = static_cast<std::uint16_t>((input[2] << 8) | input[3]);
    const auto tokenSize = static_cast<std::size_t>(input[0] & 15);
    frame.token = input.subspan(4, tokenSize);
    std::size_t offset = 4 + tokenSize, optionNumber = 0;
    auto extended = [&](std::size_t value) {
        if (value == 13) return static_cast<std::size_t>(13u + input[offset++]);
        if (value == 14) {
            const auto value16 = static_cast<std::size_t>((input[offset] << 8) | input[offset + 1]);
            offset += 2; return 269u + value16;
        }
        return value;
    };
    while (offset < input.size()) {
        const auto head = input[offset++];
        if (head == 255) { frame.payload = input.subspan(offset); break; }
        optionNumber += extended(head >> 4);
        const auto length = extended(head & 15);
        const auto value = input.subspan(offset, length); offset += length;
        if (optionNumber == 11) {
            if (frame.pathCount == 0 && text(value) == "bs") { frame.bootstrapPath = true; ++frame.pathCount; continue; }
            if (frame.bootstrapPath || frame.pathCount >= frame.path.size() || value.empty()) { frame.validPath = false; continue; }
            unsigned number = 0;
            for (auto character : value) {
                if (character < '0' || character > '9' || number > 6553) { frame.validPath = false; break; }
                number = number * 10 + character - '0';
            }
            if (number >= 65535) frame.validPath = false;
            frame.path[frame.pathCount++] = static_cast<std::uint16_t>(number);
        } else if (optionNumber == 12 || optionNumber == 17) {
            std::uint32_t number = 0;
            for (auto byte : value) number = (number << 8) | byte;
            if (optionNumber == 12) { if (frame.hasFormat) frame.validPath = false; frame.hasFormat = true; frame.format = number; }
            else { if (frame.accept != 0xffffffffu) frame.validPath = false; frame.accept = number; }
        } else if (optionNumber == 23 || optionNumber == 27) frame.hasBlock = true;
        else if (optionNumber != 3 && optionNumber != 7 && optionNumber != 15 && (optionNumber & 1)) frame.unknownCritical = true;
    }
    return frame;
}

struct BootstrapStage {
    ProvisionedServer record{};
    std::uint32_t securityFields{}, serverFields{};
    std::uint16_t securityShortId{}, serverShortId{};
    bool securityPresent{}, serverPresent{};
    void clear() noexcept { record.clear(); securityFields = serverFields = 0; securityShortId = serverShortId = 0; securityPresent = serverPresent = false; }
};

// The only dynamic work in these helpers uses the scoped Wakaama/Grasp hooks.
// A copied stage is committed only after the complete Bootstrap-Write validates.
inline std::uint8_t bootstrapResource(BootstrapStage& stage, bool security, const lwm2m_data_t& value, bool requirePsk) noexcept {
    auto scalarInt = [&](std::int64_t& number) { return lwm2m_data_decode_int(&value, &number) != 0; };
    auto raw = [&]() -> Bytes {
        if (value.type != LWM2M_TYPE_OPAQUE && value.type != LWM2M_TYPE_STRING) return {};
        return {value.value.asBuffer.buffer, value.value.asBuffer.length};
    };
    std::int64_t number = 0;
    bool boolean = false;
    const auto data = raw();
    const bool bufferType = value.type == LWM2M_TYPE_STRING || value.type == LWM2M_TYPE_OPAQUE;
    if (security) {
        switch (value.id) {
        case 0:
            if (!bufferType || data.empty() || data.size() >= stage.record.serverUri.size() || !data.data() ||
                text(data).find('\0') != std::string_view::npos) return COAP_400_BAD_REQUEST;
            if (requirePsk && !text(data).starts_with("coaps://")) return COAP_400_BAD_REQUEST;
            std::memcpy(stage.record.serverUri.data(), data.data(), data.size());
            stage.record.serverUri[data.size()] = 0; stage.record.uriSize = static_cast<std::uint16_t>(data.size());
            break;
        case 1:
            if (!lwm2m_data_decode_bool(&value, &boolean) || boolean) return COAP_400_BAD_REQUEST;
            break;
        case 2:
            if (!scalarInt(number) || (number != 0 && number != 3) || (requirePsk && number != 0)) return COAP_400_BAD_REQUEST;
            stage.record.mode = static_cast<SecurityMode>(number);
            break;
        case 3:
            if (!bufferType || data.size() > stage.record.identity.size() || (data.size() && !data.data())) return COAP_400_BAD_REQUEST;
            stage.record.identity.fill(0);
            if (!data.empty()) std::memcpy(stage.record.identity.data(), data.data(), data.size());
            stage.record.identitySize = static_cast<std::uint16_t>(data.size());
            break;
        case 4: if (!bufferType || !data.empty()) return COAP_400_BAD_REQUEST; break; // No server public key in PSK/NoSec.
        case 5:
            if (!bufferType || data.size() > stage.record.key.size() || (data.size() && !data.data())) return COAP_400_BAD_REQUEST;
            stage.record.key.fill(0);
            if (!data.empty()) std::memcpy(stage.record.key.data(), data.data(), data.size());
            stage.record.keySize = static_cast<std::uint16_t>(data.size());
            break;
        case 10:
            if (!scalarInt(number) || number <= 0 || number >= 65535) return COAP_400_BAD_REQUEST;
            stage.securityShortId = static_cast<std::uint16_t>(number); break;
        case 11: case 12:
            if (!scalarInt(number) || number < 0 || number > std::numeric_limits<std::int32_t>::max()) return COAP_400_BAD_REQUEST;
            break; // Provisioned account holdoff is irrelevant to the active factory bootstrap account.
        default: return COAP_405_METHOD_NOT_ALLOWED;
        }
        stage.securityFields |= 1u << value.id;
    } else {
        switch (value.id) {
        case 0:
            if (!scalarInt(number) || number <= 0 || number >= 65535) return COAP_400_BAD_REQUEST;
            stage.serverShortId = static_cast<std::uint16_t>(number); break;
        case 1:
            if (!scalarInt(number) || number < 30 || number > std::numeric_limits<std::int32_t>::max()) return COAP_400_BAD_REQUEST;
            stage.record.lifetimeSeconds = static_cast<std::uint32_t>(number); break;
        case 2: case 3:
            if (!scalarInt(number) || number != 0) return COAP_400_BAD_REQUEST;
            break; // Initial profile uses the default observation periods.
        case 6:
            if (!lwm2m_data_decode_bool(&value, &boolean) || boolean) return COAP_400_BAD_REQUEST;
            break;
        case 7: if (text(data) != "U") return COAP_400_BAD_REQUEST; break;
        default: return COAP_405_METHOD_NOT_ALLOWED;
        }
        stage.serverFields |= 1u << value.id;
    }
    return COAP_204_CHANGED;
}
inline std::uint8_t bootstrapInstance(BootstrapStage& stage, bool security, std::uint16_t instance,
    int count, lwm2m_data_t* values, std::uint16_t bootstrapId, bool requirePsk) noexcept {
    if (instance == 65535 || (security && instance == bootstrapId) || count <= 0 || !values) return COAP_400_BAD_REQUEST;
    bool& present = security ? stage.securityPresent : stage.serverPresent;
    auto& instanceId = security ? stage.record.securityInstanceId : stage.record.serverInstanceId;
    if (present && instanceId != instance) return COAP_405_METHOD_NOT_ALLOWED;
    for (int index = 0; index < count; ++index) {
        for (int previous = 0; previous < index; ++previous) if (values[previous].id == values[index].id) return COAP_400_BAD_REQUEST;
        const auto code = bootstrapResource(stage, security, values[index], requirePsk);
        if (code != COAP_204_CHANGED) return code;
    }
    instanceId = instance; present = true;
    return COAP_204_CHANGED;
}
inline std::uint8_t bootstrapWrite(BootstrapStage& target, const BootstrapFrame& frame,
    std::uint16_t bootstrapId, bool requirePsk) noexcept {
    if (!frame.validPath || frame.bootstrapPath || !frame.pathCount || frame.path[0] > 1 || frame.payload.empty()) return COAP_400_BAD_REQUEST;
    BootstrapStage candidate = target;
    const bool security = frame.path[0] == 0;
    lwm2m_data_t* data = nullptr;
    int count = 0;
    lwm2m_data_t scalar{};
    if (frame.hasFormat && frame.format == 11542) {
        lwm2m_uri_t uri;
        LWM2M_URI_RESET(&uri); uri.objectId = frame.path[0];
        if (frame.pathCount >= 2) uri.instanceId = frame.path[1];
        if (frame.pathCount >= 3) uri.resourceId = frame.path[2];
        count = lwm2m_data_parse(&uri, const_cast<std::uint8_t*>(frame.payload.data()), frame.payload.size(), LWM2M_CONTENT_TLV, &data);
        if (count <= 0 || !data) return COAP_400_BAD_REQUEST;
    } else if (frame.pathCount == 3 && (!frame.hasFormat || frame.format == 0 || frame.format == 42)) {
        scalar.id = frame.path[2]; scalar.type = frame.format == 42 ? LWM2M_TYPE_OPAQUE : LWM2M_TYPE_STRING;
        scalar.value.asBuffer.buffer = const_cast<std::uint8_t*>(frame.payload.data()); scalar.value.asBuffer.length = frame.payload.size();
        data = &scalar; count = 1;
    } else return COAP_415_UNSUPPORTED_CONTENT_FORMAT;
    std::uint8_t code = COAP_400_BAD_REQUEST;
    if (frame.pathCount == 1) {
        for (int index = 0; index < count; ++index) {
            if (data[index].type != LWM2M_TYPE_OBJECT_INSTANCE) { code = COAP_400_BAD_REQUEST; break; }
            code = bootstrapInstance(candidate, security, data[index].id, static_cast<int>(data[index].value.asChildren.count),
                data[index].value.asChildren.array, bootstrapId, requirePsk);
            if (code != COAP_204_CHANGED) break;
        }
    } else {
        if (frame.pathCount != 3 || (count == 1 && data[0].id == frame.path[2]))
            code = bootstrapInstance(candidate, security, frame.path[1], count, data, bootstrapId, requirePsk);
    }
    if (data != &scalar) lwm2m_data_free(count, data);
    if (code == COAP_204_CHANGED) target = candidate;
    return code;
}
inline Result validateBootstrapStage(BootstrapStage& stage, bool requirePsk) noexcept {
    constexpr std::uint32_t securityRequired = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 10);
    constexpr std::uint32_t serverRequired = (1u << 0) | (1u << 1) | (1u << 7);
    if (!stage.securityPresent || !stage.serverPresent ||
        (stage.securityFields & securityRequired) != securityRequired || (stage.serverFields & serverRequired) != serverRequired ||
        stage.securityShortId != stage.serverShortId)
        return Result::failure(Status::InvalidArgument, "bootstrap profile is incomplete or server IDs differ");
    if (stage.record.mode == SecurityMode::PreSharedKey &&
        (stage.securityFields & ((1u << 3) | (1u << 5))) != ((1u << 3) | (1u << 5)))
        return Result::failure(Status::InvalidArgument, "bootstrap PSK fields are incomplete");
    if (requirePsk && stage.record.mode != SecurityMode::PreSharedKey)
        return Result::failure(Status::AuthenticationFailed, "secure bootstrap cannot provision NoSec");
    stage.record.shortServerId = stage.serverShortId;
    return validateProvisionedServer(stage.record);
}
} // namespace lwm2m::detail
