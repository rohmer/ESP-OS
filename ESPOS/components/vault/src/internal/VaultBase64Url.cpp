#include "VaultBase64Url.h"

#include <limits>

namespace {
constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

int decodeChar(char c) {
	if (c >= 'A' && c <= 'Z') {
		return c - 'A';
	}
	if (c >= 'a' && c <= 'z') {
		return c - 'a' + 26;
	}
	if (c >= '0' && c <= '9') {
		return c - '0' + 52;
	}
	if (c == '-') {
		return 62;
	}
	if (c == '_') {
		return 63;
	}
	return -1;
}
} // namespace

namespace vault::internal {

size_t base64UrlEncodedLength(size_t inputSize) {
	const size_t maximum = std::numeric_limits<size_t>::max();
	const size_t groups = inputSize / 3;
	const size_t tail = inputSize % 3 == 0 ? 0 : inputSize % 3 + 1;
	if (groups > maximum / 4) return maximum;
	const size_t full = groups * 4;
	return full > maximum - tail ? maximum : full + tail;
}

VaultResult base64UrlEncode(
    const uint8_t *input, size_t inputSize, char *output, size_t outputSize, size_t &written
) {
	written = 0;
	if (output != nullptr && outputSize != 0) output[0] = '\0';
	if ((input == nullptr && inputSize > 0) || output == nullptr) {
		return VaultResult::failure(VaultCode::InvalidArgument, "invalid base64url input");
	}

	const size_t required = base64UrlEncodedLength(inputSize);
	if (outputSize <= required) {
		return VaultResult::failure(
		    VaultCode::BufferTooSmall,
		    "base64url output buffer is too small"
		);
	}

	size_t out = 0;
	for (size_t i = 0; i < inputSize; i += 3) {
		const uint32_t b0 = input[i];
		const bool hasB1 = i + 1 < inputSize;
		const bool hasB2 = i + 2 < inputSize;
		const uint32_t b1 = hasB1 ? input[i + 1] : 0;
		const uint32_t b2 = hasB2 ? input[i + 2] : 0;
		const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;

		output[out++] = kAlphabet[(triple >> 18) & 0x3F];
		output[out++] = kAlphabet[(triple >> 12) & 0x3F];
		if (hasB1) {
			output[out++] = kAlphabet[(triple >> 6) & 0x3F];
		}
		if (hasB2) {
			output[out++] = kAlphabet[triple & 0x3F];
		}
	}

	output[out] = '\0';
	written = out;
	return VaultResult::success();
}

VaultResult base64UrlDecode(
    const char *input, size_t inputSize, uint8_t *output, size_t outputSize, size_t &written
) {
	written = 0;
	if ((input == nullptr && inputSize > 0) || output == nullptr) {
		return VaultResult::failure(VaultCode::InvalidArgument, "invalid base64url input");
	}
	if ((inputSize % 4) == 1) {
		return VaultResult::failure(VaultCode::InvalidHash, "invalid base64url length");
	}
	const size_t remainder = inputSize % 4;
	const size_t required = (inputSize / 4) * 3 + (remainder * 6) / 8;
	if (outputSize < required) {
		return VaultResult::failure(VaultCode::BufferTooSmall, "base64url output buffer is too small");
	}
	// Validate before touching output so failure never exposes partially decoded
	// values. Unused low bits must be zero for a unique, unpadded encoding.
	for (size_t i = 0; i < inputSize; ++i) {
		if (decodeChar(input[i]) < 0) {
			return VaultResult::failure(VaultCode::InvalidHash, "invalid base64url character");
		}
	}
	if (inputSize != 0) {
		const auto last = static_cast<unsigned>(decodeChar(input[inputSize - 1]));
		if ((remainder == 2 && (last & 0x0FU) != 0) ||
		    (remainder == 3 && (last & 0x03U) != 0)) {
			return VaultResult::failure(VaultCode::InvalidHash, "noncanonical base64url tail bits");
		}
	}

	uint32_t buffer = 0;
	int bits = -8;
	size_t out = 0;
	for (size_t i = 0; i < inputSize; i++) {
		const int value = decodeChar(input[i]);
		if (value < 0) {
			return VaultResult::failure(VaultCode::InvalidHash, "invalid base64url character");
		}

		buffer = (buffer << 6) | static_cast<uint32_t>(value);
		bits += 6;
		if (bits >= 0) {
			if (out >= outputSize) {
				return VaultResult::failure(
				    VaultCode::BufferTooSmall,
				    "base64url output buffer is too small"
				);
			}
			output[out++] = static_cast<uint8_t>((buffer >> bits) & 0xFF);
			bits -= 8;
		}
	}

	written = out;
	return VaultResult::success();
}

} // namespace vault::internal
