#include <Serialization/Protobuf.h>
#include <Serialization/Xml.h>
#include <Serialization/Base64.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace fs = std::filesystem;
using Json = lvjson::Json;
static_assert(std::is_same_v<Json, nlohmann::json>, "This is the ordinary desktop JSON wire reference");

template<class Bytes> void Write(const fs::path& path, const Bytes& bytes)
{
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file) throw std::runtime_error("Cannot write wire reference");
}

int main(int argc, char** argv)
{
    try {
        if (argc != 2) throw std::runtime_error("Expected an output directory");
        const fs::path output = argv[1];
        fs::create_directories(output);
        const Json encoded = "Zg==";
        if (base64_decode(encoded) != "f" || base64_decode("Zg==") != "f" ||
            base64_decode(encoded.get_ref<const Json::string_t&>()) != "f" ||
            base64_decode_view(std::string_view("Zg==")) != "f")
            throw std::runtime_error("Base64 native/JSON/view compatibility changed");
        auto record = Json::parse(R"({
            "caption":"Grasp JSON: Straße, Ελληνικά, français, español",
            "long-key-retained-in-json-storage-for-placement-checks":
                "A deliberately long text payload whose allocation does not fit in short string storage.",
            "keyboard":{"language":"de-DE","variants":["À","Á","Â","Ã","Ä","Å"],"holdMs":1000},
            "defaults":{"name":"","click":true,"hidden":false,"x":0,"y":0,"nativeStyles":[]},
            "nested":{"empty":[],"null":null,"flag":false,"fraction":0.125},
            "array":[1,"two",true,{"a/b~c":"escaped property path"}]
        })");
        record["minimum"] = std::numeric_limits<int64_t>::min();
        record["maximum"] = std::numeric_limits<uint64_t>::max();
        record["binary"] = lvjson::MakeBinary({0,255,16,128,65,0});
        size_t legacySize = 0;
        for (const bool compact : {false, true}) {
            const auto bytes = Serialization::Protobuf::Encode(Serialization::EntityKind::Asset, "json-test", record, compact);
            const auto decoded = Serialization::Protobuf::Decode(bytes);
            if (decoded.kind != Serialization::EntityKind::Asset || decoded.type != "json-test" || decoded.data != record)
                throw std::runtime_error("Native Protobuf reference did not round trip");
            Write(output / (compact ? "reference.compact.pb" : "reference.legacy.pb"), bytes);
            if (!compact) legacySize = bytes.size();
            else if (bytes.size() >= legacySize) throw std::runtime_error("Fixture did not exercise compact defaults");
        }
        const auto xml = Serialization::Xml::Encode(Serialization::EntityKind::Asset, "json-test", record);
        if (Serialization::Xml::Decode(xml).data != record) throw std::runtime_error("Native XML reference did not round trip");
        Write(output / "reference.xml", xml);
        Write(output / "reference.json", record.dump());
        std::cout << "Native JSON/Protobuf/XML reference round trips passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
