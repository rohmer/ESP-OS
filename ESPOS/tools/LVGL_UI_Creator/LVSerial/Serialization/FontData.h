#pragma once
#include "Json.h"
#include "../Device/lvserial_pb.h"
#include <vector>

namespace Serialization {
// Wire-only adapter. Projects keep the established portable LVFont JSON model;
// the device codec stores its tables as typed protobuf fields and raw bytes.
class FontData {
public:
    static bool Matches(const lvjson::Json& font);
    static lvjson::Bytes Encode(const lvjson::Json& font);
    static lvjson::Json Decode(pb_istream_t& input);
    static lvjson::Json ToXML(const lvjson::Json& font);
    static lvjson::Json FromXML(lvjson::Json font);
};
}
