#pragma once
#include "ProjectGenerator.h"
#include <cstdint>

namespace espos::creator::detail {
bool flash_storage(const Options& options);
std::string fat_yaml(const Options& options);
std::string fat_metadata(const Options& options);
// Parses and validates the selected base layout before appending the FAT data
// partition. Existing offsets are retained and no flash size is enlarged.
std::string fat_partition_table(const Options& options);
std::uint64_t content_fingerprint(const std::string& contents);
}
