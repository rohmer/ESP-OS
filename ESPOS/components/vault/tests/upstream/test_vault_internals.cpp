#include <Vault.h>
#include <internal/VaultBase64Url.h>
#include <internal/VaultCrypto.h>
#include <internal/VaultFormat.h>

#include <cstddef>
#include <cstdio>
#include <cstring>

namespace {
int failureCount = 0;

void expect(bool condition, const char *message) {
	if (condition) {
		return;
	}
	std::printf("FAIL: %s\n", message);
	failureCount++;
}

void testBase64Url() {
	char encoded[64] = {};
	size_t written = 0;
	VaultResult result = vault::internal::base64UrlEncode(
	    reinterpret_cast<const uint8_t *>("hello?"),
	    6,
	    encoded,
	    sizeof(encoded),
	    written
	);
	expect(result && std::strcmp(encoded, "aGVsbG8_") == 0 && written == 8, "base64url encode");

	uint8_t decoded[64] = {};
	result =
	    vault::internal::base64UrlDecode(encoded, written, decoded, sizeof(decoded), written);
	expect(result && written == 6 && std::memcmp(decoded, "hello?", 6) == 0, "base64url decode");

	result = vault::internal::base64UrlDecode("abc*", 4, decoded, sizeof(decoded), written);
	expect(!result && result.code == VaultCode::InvalidHash, "base64url invalid char");

	result = vault::internal::base64UrlDecode("a", 1, decoded, sizeof(decoded), written);
	expect(!result && result.code == VaultCode::InvalidHash, "base64url invalid length");

	const char *badValues[] = {
	    "=",
	    "====",
	    "abc$",
	    "abc*",
	    "abc/",
	    "abc+",
	    "abc def",
	    "abc\n",
	};
	for (const char *badValue : badValues) {
		result = vault::internal::base64UrlDecode(
		    badValue,
		    std::strlen(badValue),
		    decoded,
		    sizeof(decoded),
		    written
		);
		expect(!result, "base64url malformed fuzz case");
	}
}

void testFormat() {
	const uint8_t salt[VAULT_RAW_SALT_LENGTH] = {
	    0x00,
	    0x01,
	    0x02,
	    0x03,
	    0x04,
	    0x05,
	    0x06,
	    0x07,
	    0x08,
	    0x09,
	    0x0a,
	    0x0b,
	    0x0c,
	    0x0d,
	    0x0e,
	    0x0f,
	};
	const uint8_t hash[VAULT_RAW_HASH_LENGTH] = {
	    0x25, 0xeb, 0x86, 0xac, 0xc7, 0x6e, 0x43, 0x01, 0x8f, 0x18, 0xb9,
	    0xa8, 0xf9, 0x0c, 0x2f, 0xed, 0x46, 0x2d, 0x1c, 0x79, 0x9e, 0x83,
	    0xd4, 0x8a, 0xe3, 0xd7, 0xc6, 0x90, 0x46, 0xa6, 0x0b, 0x67,
	};

	char encodedSalt[VAULT_MAX_SALT_LENGTH + 1] = {};
	size_t written = 0;
	VaultResult result =
	    vault::internal::encodeSalt(4, salt, encodedSalt, sizeof(encodedSalt), written);
	expect(
	    result && std::strcmp(encodedSalt, "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw") == 0,
	    "encode salt"
	);

	vault::internal::VaultParsedValue parsed;
	result = vault::internal::parseSalt(encodedSalt, parsed);
	expect(
	    result && parsed.cost == 4 && std::memcmp(parsed.salt, salt, sizeof(salt)) == 0 &&
	        !parsed.hasHash,
	    "parse salt"
	);

	char encodedHash[VAULT_MAX_HASH_LENGTH + 1] = {};
	result =
	    vault::internal::encodeHash(4, salt, hash, encodedHash, sizeof(encodedHash), written);
	expect(
	    result &&
	        std::strcmp(
	            encodedHash,
	            "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw$JeuGrMduQwGPGLmo-Qwv7UYtHHmeg9SK49fGkEamC2c"
	        ) == 0,
	    "encode hash"
	);

	result = vault::internal::parseHash(encodedHash, parsed);
	expect(
	    result && parsed.cost == 4 && parsed.hasHash &&
	        std::memcmp(parsed.salt, salt, sizeof(salt)) == 0 &&
	        std::memcmp(parsed.hash, hash, sizeof(hash)) == 0,
	    "parse hash"
	);

	result = vault::internal::parseHash("$2b$10$not-vault", parsed);
	expect(!result && result.code == VaultCode::UnsupportedAlgorithm, "unsupported algorithm");

	result = vault::internal::parseHash("$vault$v2$c4$AAECAwQFBgcICQoLDA0ODw$x", parsed);
	expect(!result && result.code == VaultCode::UnsupportedVersion, "unsupported version");

	const char *badHashes[] = {
	    "",
	    "$vault$",
	    "$vault$v1$",
	    "$vault$v1$c$AAECAwQFBgcICQoLDA0ODw$x",
	    "$vault$v1$cabc$AAECAwQFBgcICQoLDA0ODw$x",
	    "$vault$v1$c256$AAECAwQFBgcICQoLDA0ODw$x",
	    "$vault$v1$c4$",
	    "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw",
	    "$vault$v1$c4$short$x",
	    "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw$",
	    "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw$short",
	    "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw$JeuGrMduQwGPGLmo-Qwv7UYtHHmeg9SK49fGkEamC2c$extra",
	};
	for (const char *badHash : badHashes) {
		result = vault::internal::parseHash(badHash, parsed);
		expect(!result, "parse hash malformed fuzz case");
	}

	char oversizedSalt[160] = {};
	std::snprintf(
	    oversizedSalt,
	    sizeof(oversizedSalt),
	    "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODwAA$JeuGrMduQwGPGLmo-Qwv7UYtHHmeg9SK49fGkEamC2c"
	);
	result = vault::internal::parseHash(oversizedSalt, parsed);
	expect(!result && result.code == VaultCode::InvalidHash, "parse hash oversized salt");

	char oversizedHash[160] = {};
	std::snprintf(
	    oversizedHash,
	    sizeof(oversizedHash),
	    "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw$JeuGrMduQwGPGLmo-Qwv7UYtHHmeg9SK49fGkEamC2cAA"
	);
	result = vault::internal::parseHash(oversizedHash, parsed);
	expect(!result && result.code == VaultCode::InvalidHash, "parse hash oversized hash");
}

void testCryptoBoundary() {
	const uint8_t salt[VAULT_RAW_SALT_LENGTH] = {
	    0x00,
	    0x01,
	    0x02,
	    0x03,
	    0x04,
	    0x05,
	    0x06,
	    0x07,
	    0x08,
	    0x09,
	    0x0a,
	    0x0b,
	    0x0c,
	    0x0d,
	    0x0e,
	    0x0f,
	};
	const uint8_t expected[VAULT_RAW_HASH_LENGTH] = {
	    0x25, 0xeb, 0x86, 0xac, 0xc7, 0x6e, 0x43, 0x01, 0x8f, 0x18, 0xb9,
	    0xa8, 0xf9, 0x0c, 0x2f, 0xed, 0x46, 0x2d, 0x1c, 0x79, 0x9e, 0x83,
	    0xd4, 0x8a, 0xe3, 0xd7, 0xc6, 0x90, 0x46, 0xa6, 0x0b, 0x67,
	};

	uint8_t derived[VAULT_RAW_HASH_LENGTH] = {};
	VaultResult result = vault::internal::pbkdf2Sha256(
	    reinterpret_cast<const uint8_t *>("password"),
	    8,
	    salt,
	    sizeof(salt),
	    vault::internal::iterationsForCost(4),
	    derived,
	    sizeof(derived)
	);
	expect(result && std::memcmp(derived, expected, sizeof(expected)) == 0, "pbkdf2 vector");
	expect(
	    vault::internal::constantTimeEqual(derived, expected, sizeof(expected)),
	    "constant-time equal"
	);
	derived[0] ^= 0x01;
	expect(
	    !vault::internal::constantTimeEqual(derived, expected, sizeof(expected)),
	    "constant-time mismatch"
	);
	expect(
	    std::strlen(vault::internal::cryptoBackendName()) > 0,
	    "host crypto backend"
	);
}

void testPublicApi() {
	Vault vault;
	VaultConfig config;
	config.defaultCost = 4;
	config.minCost = 4;
	config.maxCost = 6;
	VaultResult result = vault.init(config);
	expect(result && vault.initialized(), "init succeeds");

	const char *encodedSalt = "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw";
	VaultHashResult hash = vault.hash("password", encodedSalt);
	expect(
	    hash && std::strcmp(
	                hash.value,
	                "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw$JeuGrMduQwGPGLmo-Qwv7UYtHHmeg9SK49fGkEamC2c"
	            ) == 0,
	    "hash with encoded salt"
	);

	VaultCompareResult compare = vault.compare("password", hash.value);
	expect(compare && compare.match, "compare match");

	compare = vault.compare("wrong", hash.value);
	expect(compare && !compare.match, "compare mismatch");

	VaultRoundsResult rounds = vault.getRounds(hash.value);
	expect(rounds && rounds.value == 4, "get rounds");

	VaultInfoResult info = vault.getInfo(hash.value);
	expect(
	    info && std::strcmp(info.algorithm, "vault") == 0 && std::strcmp(info.version, "v1") == 0 &&
	        info.cost == 4,
	    "get info"
	);

	expect(!vault.needsRehash(hash.value, 4), "does not need rehash at same cost");
	expect(vault.needsRehash(hash.value, 5), "needs rehash at higher cost");
	expect(vault.needsRehash("$2b$10$not-vault", 4), "invalid hash needs rehash");

	char small[8] = {};
	result = vault.hashTo("password", encodedSalt, small, sizeof(small));
	expect(!result && result.code == VaultCode::BufferTooSmall, "hash buffer too small");

	result = vault.deinit();
	expect(result && !vault.initialized(), "deinit succeeds");
}

void testPublicApiEdgeCases() {
	const char encodedSalt[] = "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw";
	const char encodedHash[] =
	    "$vault$v1$c4$AAECAwQFBgcICQoLDA0ODw$JeuGrMduQwGPGLmo-Qwv7UYtHHmeg9SK49fGkEamC2c";

	Vault uninitialized;
	VaultHashResult hash = uninitialized.hash("password", encodedSalt);
	expect(!hash && hash.code == VaultCode::NotInitialized, "uninitialized hash");
	VaultCompareResult compare = uninitialized.compare("password", encodedHash);
	expect(!compare && compare.code == VaultCode::NotInitialized, "uninitialized compare");
	VaultSaltResult salt = uninitialized.genSalt(4);
	expect(!salt && salt.code == VaultCode::NotInitialized, "uninitialized genSalt");
	expect(uninitialized.needsRehash(encodedHash), "uninitialized needs rehash");

	Vault vault;
	VaultConfig config;
	config.defaultCost = 4;
	config.minCost = 4;
	config.maxCost = 6;
	VaultResult result = vault.init(config);
	expect(static_cast<bool>(result), "edge init succeeds");

	hash = vault.hash(static_cast<const char *>(nullptr), encodedSalt);
	expect(!hash && hash.code == VaultCode::InvalidArgument, "null c-string password");
	hash = vault.hash(static_cast<const char *>(nullptr), static_cast<uint8_t>(3));
	expect(!hash && hash.code == VaultCode::InvalidArgument, "null password before invalid cost");
	hash = vault.hash(static_cast<const char *>(nullptr), static_cast<const char *>(nullptr));
	expect(!hash && hash.code == VaultCode::InvalidArgument, "null password before null salt");
	hash = vault.hash(static_cast<const char *>(nullptr), "bad-salt");
	expect(!hash && hash.code == VaultCode::InvalidArgument, "null password before bad salt");
	hash = vault.hash(static_cast<const uint8_t *>(nullptr), 0, encodedSalt);
	expect(!hash && hash.code == VaultCode::InvalidArgument, "null empty byte password");
	char nullHashOutput[VAULT_MAX_HASH_LENGTH + 1] = {};
	nullHashOutput[0] = 'x';
	result = vault.hashTo(
	    static_cast<const char *>(nullptr),
	    encodedSalt,
	    nullHashOutput,
	    sizeof(nullHashOutput)
	);
	expect(
	    !result && result.code == VaultCode::InvalidArgument && nullHashOutput[0] == '\0',
	    "null hashTo password clears output"
	);
	compare = vault.compare(static_cast<const char *>(nullptr), encodedHash);
	expect(!compare && compare.code == VaultCode::InvalidArgument, "null compare password");
	compare = vault.compare(static_cast<const char *>(nullptr), static_cast<const char *>(nullptr));
	expect(!compare && compare.code == VaultCode::InvalidArgument, "null password before null hash");
	compare = vault.compare(static_cast<const char *>(nullptr), "bad-hash");
	expect(!compare && compare.code == VaultCode::InvalidArgument, "null password before bad hash");
	compare = vault.compare("password", nullptr);
	expect(!compare && compare.code == VaultCode::InvalidHash, "null compare hash");

	uint8_t emptyPassword = 0;
	hash = vault.hash(&emptyPassword, 0, encodedSalt);
	expect(static_cast<bool>(hash), "empty byte password hashes");
	compare = vault.compare(&emptyPassword, 0, hash.value);
	expect(compare && compare.match, "empty byte password compares");
	hash = vault.hash("", encodedSalt);
	expect(static_cast<bool>(hash), "empty c-string password hashes");
	compare = vault.compare("", hash.value);
	expect(compare && compare.match, "empty c-string password compares");

	uint8_t binaryPassword[] = {'p', 'a', 0x00, 's', 's'};
	hash = vault.hash(binaryPassword, sizeof(binaryPassword), encodedSalt);
	expect(static_cast<bool>(hash), "binary password hashes");
	compare = vault.compare(binaryPassword, sizeof(binaryPassword), hash.value);
	expect(compare && compare.match, "binary password compares");
	compare = vault.compare("pa", hash.value);
	expect(compare && !compare.match, "binary password differs from truncated c-string");

	uint8_t maxPassword[VAULT_MAX_PASSWORD_LENGTH] = {};
	for (size_t i = 0; i < sizeof(maxPassword); i++) {
		maxPassword[i] = static_cast<uint8_t>('a' + (i % 26));
	}
	hash = vault.hash(maxPassword, sizeof(maxPassword), encodedSalt);
	expect(static_cast<bool>(hash), "max length password hashes");
	uint8_t tooLongPassword[VAULT_MAX_PASSWORD_LENGTH + 1] = {};
	hash = vault.hash(tooLongPassword, sizeof(tooLongPassword), encodedSalt);
	expect(!hash && hash.code == VaultCode::PasswordTooLong, "over max length password rejected");

	Vault shortLimit;
	VaultConfig shortLimitConfig;
	shortLimitConfig.defaultCost = 4;
	shortLimitConfig.minCost = 4;
	shortLimitConfig.maxCost = 6;
	shortLimitConfig.maxPasswordLength = 4;
	result = shortLimit.init(shortLimitConfig);
	expect(static_cast<bool>(result), "short limit init succeeds");
	char tooLongCString[5] = {'a', 'b', 'c', 'd', 'e'};
	hash = shortLimit.hash(tooLongCString, encodedSalt);
	expect(
	    !hash && hash.code == VaultCode::PasswordTooLong,
	    "bounded c-string hash rejects over limit"
	);
	hash = shortLimit.hash(tooLongCString, static_cast<uint8_t>(3));
	expect(
	    !hash && hash.code == VaultCode::PasswordTooLong,
	    "bounded c-string password before invalid cost"
	);
	compare = shortLimit.compare(tooLongCString, encodedHash);
	expect(
	    !compare && compare.code == VaultCode::PasswordTooLong,
	    "bounded c-string compare rejects over limit"
	);

	char exactSalt[sizeof(encodedSalt)] = {};
	result = vault.genSaltTo(4, exactSalt, sizeof(exactSalt));
	expect(result && std::strlen(exactSalt) == std::strlen(encodedSalt), "exact salt buffer");
	char exactHash[sizeof(encodedHash)] = {};
	result = vault.hashTo("password", encodedSalt, exactHash, sizeof(exactHash));
	expect(result && std::strcmp(exactHash, encodedHash) == 0, "exact hash buffer");

	Vault noConstantTime;
	VaultConfig noConstantTimeConfig;
	noConstantTimeConfig.defaultCost = 4;
	noConstantTimeConfig.minCost = 4;
	noConstantTimeConfig.maxCost = 6;
	noConstantTimeConfig.useConstantTimeCompare = false;
	result = noConstantTime.init(noConstantTimeConfig);
	expect(!result && result.code == VaultCode::InvalidArgument, "non constant-time verification is rejected");

	char salts[8][VAULT_MAX_SALT_LENGTH + 1] = {};
	bool duplicateSalt = false;
	for (size_t i = 0; i < 8; i++) {
		result = vault.genSaltTo(4, salts[i], sizeof(salts[i]));
		expect(static_cast<bool>(result), "repeated genSalt succeeds");
		for (size_t j = 0; j < i; j++) {
			if (std::strcmp(salts[i], salts[j]) == 0) {
				duplicateSalt = true;
			}
		}
	}
	expect(!duplicateSalt, "repeated genSalt uniqueness");

	expect(vault.needsRehash(encodedHash, 3), "needsRehash invalid low target cost");
	expect(vault.needsRehash(encodedHash, 7), "needsRehash invalid high target cost");
}

void testDefaultCostMigration() {
	expect(VAULT_DEFAULT_COST == 14, "default cost is 14");
	expect(vault::internal::iterationsForCost(14) == 1024000UL, "cost 14 iterations");

	Vault vault;
	VaultResult result = vault.init();
	expect(static_cast<bool>(result), "default init succeeds");

	VaultSaltResult defaultSalt = vault.genSalt();
	expect(static_cast<bool>(defaultSalt), "default genSalt succeeds");
	vault::internal::VaultParsedValue parsed;
	result = vault::internal::parseSalt(defaultSalt.value, parsed);
	expect(result && parsed.cost == 14, "default genSalt uses cost 14");

	const char *oldSalt = "$vault$v1$c10$AAECAwQFBgcICQoLDA0ODw";
	VaultHashResult oldHash = vault.hash("password", oldSalt);
	expect(static_cast<bool>(oldHash), "old cost 10 hash can be generated");
	VaultCompareResult compare = vault.compare("password", oldHash.value);
	expect(compare && compare.match, "old cost 10 hash still verifies");
	expect(vault.needsRehash(oldHash.value), "old cost 10 hash needs default rehash");
	expect(!vault.needsRehash(oldHash.value, 10), "old cost 10 hash does not need cost 10 rehash");
}
} // namespace

int main() {
	testBase64Url();
	testFormat();
	testCryptoBoundary();
	testPublicApi();
	testPublicApiEdgeCases();
	testDefaultCostMigration();

	if (failureCount != 0) {
		std::printf("%d host tests failed\n", failureCount);
		return 1;
	}

	std::printf("host tests passed\n");
	return 0;
}
