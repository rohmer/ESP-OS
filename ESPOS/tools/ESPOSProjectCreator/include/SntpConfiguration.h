#pragma once
#include "ProjectGenerator.h"
namespace espos::creator::detail {
bool valid_sntp_server(const std::string& server);
bool managed_sntp(const Options& options);
std::string sntp_yaml(const Options& options);
std::string sntp_metadata(const Options& options);
}
