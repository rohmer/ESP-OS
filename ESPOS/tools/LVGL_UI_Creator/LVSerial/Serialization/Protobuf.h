#pragma once
#include "Json.h"
#include "../Device/lvserial_pb.h"
#include <vector>
#include <string>
#include <map>

namespace Serialization
{
    using Binary = lvjson::Bytes;
    enum class EntityKind { Widget, Screen, Variable, Project, Style, Font, Asset };
    struct BorrowedBytes { const uint8_t* data = nullptr; size_t size = 0; };
    using BorrowedAssets = lvjson::StringMap<BorrowedBytes>;
    struct BinaryRecord { EntityKind kind; std::string type; lvjson::Json data; BorrowedAssets borrowedAssets; };
    class Protobuf
    {
    public:
        using BorrowedAssets = Serialization::BorrowedAssets;
        static Binary Encode(EntityKind kind, const std::string& type, const lvjson::Json& data, bool omitDefaults = true);
        static BinaryRecord Decode(const Binary& data);
        // Input is borrowed only for this call; no complete input-buffer copy.
        static BinaryRecord Decode(const void* data, size_t size);
        // Only trie catalog BINARY payloads are borrowed. Their input bytes must
        // remain readable until every object using the resulting catalog dies.
        static BinaryRecord DecodeBorrowedAssets(const void* data, size_t size);
    };
}
