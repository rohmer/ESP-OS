#include "ServiceConfiguration.h"
#include "FatConfiguration.h"
#include "LvglConfiguration.h"
#include "MqttConfiguration.h"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace espos::creator {
namespace {
std::string quote(const std::string& value) {
    std::ostringstream out; out << '"';
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') out << '\\' << c;
        else if (c < 32) out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << unsigned(c);
        else out << c;
    }
    out << '"'; return out.str();
}
bool clean_text(const std::string& value, std::size_t max) {
    return !value.empty() && value.size() <= max && std::none_of(value.begin(), value.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
bool label(const std::string& value, std::size_t max) {
    return value.size() <= max && std::regex_match(value, std::regex("[A-Za-z0-9_-]+"));
}
const detail::ServiceLibrary* library(const char* key) {
    for (const auto& f : detail::service_libraries) if (std::string(key) == f.key) return &f;
    return nullptr;
}
std::string trim(std::string v) {
    const auto a = v.find_first_not_of(" \r\n\t");
    return a == std::string::npos ? "" : v.substr(a, v.find_last_not_of(" \r\n\t") - a + 1);
}
std::uint64_t number(std::string value) {
    value = trim(value); std::uint64_t factor = 1, result = 0;
    if (!value.empty() && (value.back() == 'K' || value.back() == 'k')) { factor = 1024; value.pop_back(); }
    else if (!value.empty() && (value.back() == 'M' || value.back() == 'm')) { factor = 1048576; value.pop_back(); }
    const bool hex = value.rfind("0x", 0) == 0 || value.rfind("0X", 0) == 0;
    const auto* begin = value.data() + (hex ? 2 : 0); const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(begin, end, result, hex ? 16 : 10);
    if (begin == end || parsed.ec != std::errc{} || parsed.ptr != end || result > 0x8000000 / factor)
        throw std::invalid_argument("Invalid or oversized OTA base partition number.");
    return result * factor;
}
}
namespace detail {
bool service_enabled(const Options& o, const char* key) { const auto* f = library(key); return f && o.*f->member && o.*f->automatic; }
bool any_service_library(const Options& o) { for (const auto& f : service_libraries) if (o.*f.member) return true; return false; }
bool managed_services(const Options& o) { for (const auto& f : service_libraries) if (o.*f.member && o.*f.automatic) return true; return false; }
bool services_need_wifi(const Options& o) { return service_enabled(o, "ota_manager") || service_enabled(o, "mdns_service") || service_enabled(o, "http_service"); }
bool services_need_time(const Options& o) { return service_enabled(o,"ota_manager"); }
bool read_service_setting(Options& o, const std::string& key, const std::string& value) {
    for (const auto& f : service_libraries) if (key == f.key) { if (value == "0" || value == "1") o.*f.member = value == "1"; return true; }
    for (const auto& f : service_booleans) if (key == f.key) { if (value == "0" || value == "1") o.*f.member = value == "1"; return true; }
    for (const auto& f : service_texts) if (key == f.key) { o.*f.member = value; return true; }
    for (const auto& f : service_numbers) if (key == f.key) {
        unsigned result = 0; const auto p = std::from_chars(value.data(), value.data()+value.size(), result);
        if (p.ec == std::errc{} && p.ptr == value.data()+value.size() && result >= f.minimum && result <= f.maximum) o.*f.member = result;
        return true;
    }
    if (key == "ota_ca_certificate") { o.ota_ca_certificate = fs::u8path(value); return true; }
    if (key == "http_server_certificate") { o.http_server_certificate = fs::u8path(value); return true; }
    return false;
}
bool same_service_configuration(const Options& a, const Options& b) {
    for (const auto& f : service_libraries) if (a.*f.member != b.*f.member) return false;
    for (const auto& f : service_booleans) if (a.*f.member != b.*f.member) return false;
    for (const auto& f : service_texts) if (a.*f.member != b.*f.member) return false;
    for (const auto& f : service_numbers) if (a.*f.member != b.*f.member) return false;
    const auto same_asset = [](const fs::path& left, const fs::path& right) {
        if (left.empty() || right.empty()) return left.empty() && right.empty();
        return read_service_asset(left) == read_service_asset(right);
    };
    return (!a.ota_manager || same_asset(a.ota_ca_certificate,b.ota_ca_certificate)) && (!a.http_service || same_asset(a.http_server_certificate,b.http_server_certificate));
}
std::string read_service_asset(const fs::path& path, bool private_key, bool token) {
    std::error_code ec;
    if (path.empty() || !fs::is_regular_file(path, ec) || ec) throw std::invalid_argument(token ? "Choose an existing private HTTP token file." : private_key ? "Choose an existing private HTTP key file." : "Choose an existing PEM certificate file.");
    const auto length = fs::file_size(path, ec);
    if (ec || !length || length > (token ? 98u : 65536u)) throw std::invalid_argument("Service credential file is empty or exceeds its size limit.");
    const auto maximum=token?98u:65536u;
    std::ifstream file(path, std::ios::binary); if(!file) throw std::invalid_argument("Cannot read service credential file.");
    std::string data(maximum+1,'\0'); file.read(data.data(),static_cast<std::streamsize>(data.size())); data.resize(static_cast<std::size_t>(file.gcount()));
    if (file.bad() || data.size()>maximum) throw std::invalid_argument("Cannot read bounded service credential file.");
    if (token) {
        unsigned ending=0;
        while (!data.empty() && (data.back() == '\r' || data.back() == '\n')) { data.pop_back(); ++ending; }
        if(ending>2) throw std::invalid_argument("HTTP token file may end with at most two CR/LF bytes.");
        if (data.size() < 32 || data.size() > 96 || std::any_of(data.begin(), data.end(), [](unsigned char c) { return c < 33 || c > 126; }))
            throw std::invalid_argument("HTTP token must be 32 to 96 printable ASCII bytes without spaces; an ending newline is allowed.");
    } else if (private_key) {
        if ((data.find("-----BEGIN PRIVATE KEY-----") == std::string::npos && data.find("-----BEGIN RSA PRIVATE KEY-----") == std::string::npos && data.find("-----BEGIN EC PRIVATE KEY-----") == std::string::npos) || data.find("-----END ") == std::string::npos || data.find("ENCRYPTED") != std::string::npos)
            throw std::invalid_argument("HTTP TLS requires an unencrypted PEM private key.");
    } else if (data.find("-----BEGIN CERTIFICATE-----") == std::string::npos || data.find("-----END CERTIFICATE-----") == std::string::npos || data.find("PRIVATE KEY") != std::string::npos)
        throw std::invalid_argument("Service certificate must contain a PEM certificate block.");
    if (data.find('\0') != std::string::npos) throw std::invalid_argument("Service credential file cannot contain NUL bytes.");
    if (!token && std::any_of(data.begin(),data.end(),[](unsigned char c) { return c>127; })) throw std::invalid_argument("PEM service credentials must contain ASCII bytes.");
    return data;
}
bool has_http_private_file(const Options& o, bool key) {
    const bool provided = key ? o.http_private_key_provided : o.http_token_provided;
    const auto& input = key ? o.http_private_key_file : o.http_token_file;
    if (provided) return !input.empty();
    std::error_code ec; return fs::is_regular_file(o.output_parent / o.project_name / (key ? http_key_path : http_token_path), ec) && !ec;
}
std::string service_yaml(const Options& o) {
    std::string out = "\nservices:\n";
    for (const auto& l : service_libraries) {
        out += std::string("  ") + l.key + ":\n";
        for (const auto& f : service_booleans) if (std::string(f.section) == l.key) {
            const bool value = std::string(f.yaml) == "enabled" ? service_enabled(o, l.key) : o.*f.member;
            out += std::string("    ") + f.yaml + ": " + (value ? "true" : "false") + "\n";
        }
        for (const auto& f : service_texts) if (std::string(f.section) == l.key) out += std::string("    ") + f.yaml + ": " + quote(o.*f.member) + "\n";
        for (const auto& f : service_numbers) if (std::string(f.section) == l.key) {
            const auto value = f.member == &Options::ota_flash_capacity_mib && !o.ota_flash_capacity_mib ? (o.board == Board::CrowPanelP4 || advance7_display(o) ? 16u : 4u) : o.*f.member;
            out += std::string("    ") + f.yaml + ": " + std::to_string(value) + "\n";
        }
        if (l.member == &Options::ota_manager) out += std::string("    ca_certificate: ") + quote(o.ota_ca_certificate.empty() ? "" : ota_ca_path) + "\n";
        if (l.member == &Options::http_service) {
            out += std::string("    server_certificate: ") + quote(o.http_server_certificate.empty() ? "" : http_certificate_path) + "\n";
            out += std::string("    private_key_file: ") + quote(has_http_private_file(o, true) ? http_key_path : "") + "\n";
            out += std::string("    token_file: ") + quote(has_http_private_file(o, false) ? http_token_path : "") + "\n";
        }
    }
    return out;
}
std::string service_metadata(const Options& o) {
    std::string out = ",\n  \"service_settings_version\": 1";
    for (const auto& f : service_booleans) out += ",\n  " + quote(f.key) + ": " + (o.*f.member ? "true" : "false");
    for (const auto& f : service_texts) out += ",\n  " + quote(f.key) + ": " + quote(o.*f.member);
    for (const auto& f : service_numbers) out += ",\n  " + quote(f.key) + ": " + std::to_string(o.*f.member);
    out += ",\n  \"ota_ca_certificate\": " + quote(o.ota_ca_certificate.empty() ? "" : ota_ca_path);
    out += ",\n  \"http_server_certificate\": " + quote(o.http_server_certificate.empty() ? "" : http_certificate_path);
    return out;
}
std::string service_settings(const Options& o) {
    std::string out;
    for (const auto& f : service_libraries) out += std::string(f.key) + " " + quote(o.*f.member ? "1" : "0") + "\n";
    for (const auto& f : service_booleans) out += std::string(f.key) + " " + quote(o.*f.member ? "1" : "0") + "\n";
    for (const auto& f : service_texts) out += std::string(f.key) + " " + quote(o.*f.member) + "\n";
    for (const auto& f : service_numbers) out += std::string(f.key) + " " + quote(std::to_string(o.*f.member)) + "\n";
    out += "ota_ca_certificate " + quote(o.ota_ca_certificate.u8string()) + "\nhttp_server_certificate " + quote(o.http_server_certificate.u8string()) + "\n";
    return out;
}
std::string service_ignore_rules(std::string contents) {
    if (!contents.empty() && contents.back() != '\n') contents += '\n';
    if (contents.find(".espos/secrets/") == std::string::npos) contents += "\n# Private service credentials\n/.espos/secrets/\n";
    if (contents.find(".creator/regeneration-backups/") == std::string::npos) contents += "/.creator/regeneration-backups/\n";
    return contents;
}
std::string service_sdkconfig(const Options& o) {
    std::string out;
    if (o.ota_manager) {
        const auto capacity = o.ota_flash_capacity_mib ? o.ota_flash_capacity_mib : (o.board == Board::CrowPanelP4 || advance7_display(o) ? 16u : 4u);
        out += "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.ota.csv\"\nCONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y\nCONFIG_ESPTOOLPY_FLASHSIZE_" + std::to_string(capacity) + "MB=y\n";
    }
    if (o.http_service && o.http_tls) out += "CONFIG_ESP_HTTPS_SERVER_ENABLE=y\nCONFIG_MBEDTLS_TLS_SERVER_AND_CLIENT=y\n";
    if (o.diagnostics && o.diagnostics_core_dump) {
        out += "CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y\nCONFIG_ESP_COREDUMP_DATA_FORMAT_ELF=y\n";
        if (!o.ota_manager) {
            const auto capacity=o.ota_flash_capacity_mib?o.ota_flash_capacity_mib:(o.board==Board::CrowPanelP4 || advance7_display(o)?16u:4u);
            out += "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.services.csv\"\nCONFIG_ESPTOOLPY_FLASHSIZE_"+std::to_string(capacity)+"MB=y\n";
        }
    }
    return out;
}
std::string ota_partition_table(const Options& o) {
    if (!o.ota_manager && !(o.diagnostics && o.diagnostics_core_dump)) return {};
    std::string base;
    if (flash_storage(o)) base = fat_partition_table(o);
    else if (o.profile == Profile::Full) {
        const auto path = o.source_root / (advance7_display(o) ? "partitions.crowpanel-advance7.csv" : o.board == Board::CrowPanelP4 ? "partitions.crowpanel.csv" : "partitions.ngram.csv");
        std::ifstream file(path, std::ios::binary); if (!file) throw std::invalid_argument("Cannot read the OTA base partition layout.");
        base.assign(std::istreambuf_iterator<char>(file), {});
    } else base = "nvs,data,nvs,0x9000,0x6000\nphy_init,data,phy,0xf000,0x1000\nfactory,app,factory,0x10000,0x100000\n";
    struct Part { std::vector<std::string> fields; std::uint64_t offset, size; bool app; };
    std::vector<Part> parts; std::set<std::string> names; std::uint64_t cursor = 0x9000, app_size = 0;
    const auto flash_mib = o.ota_flash_capacity_mib ? o.ota_flash_capacity_mib : (o.board == Board::CrowPanelP4 || advance7_display(o) ? 16u : 4u);
    const std::uint64_t capacity = flash_mib * std::uint64_t{1048576};
    std::istringstream input(base);
    for (std::string line; std::getline(input, line);) {
        line = trim(line.substr(0, line.find('#'))); if (line.empty()) continue;
        Part p{}; std::istringstream row(line); for (std::string field; std::getline(row, field, ',');) p.fields.push_back(trim(field));
        if (p.fields.size() < 5 || p.fields.size() > 6 || !names.insert(p.fields[0]).second) throw std::invalid_argument("Malformed OTA base partition layout.");
        p.app = p.fields[1] == "app" || p.fields[1] == "0"; const auto align = p.app ? 0x10000 : 0x1000;
        p.offset = p.fields[3].empty() ? (cursor + align - 1) / align * align : number(p.fields[3]); p.size = number(p.fields[4]); cursor = p.offset + p.size;
        if (!p.size || p.offset < 0x9000 || p.offset % align || p.size % 0x1000 || cursor > capacity) throw std::invalid_argument("OTA base partition layout has invalid alignment or flash capacity.");
        for (const auto& old : parts) if (p.offset < old.offset + old.size && old.offset < cursor) throw std::invalid_argument("OTA base partition layout overlaps.");
        if (p.app) { if (app_size) throw std::invalid_argument("OTA conversion requires one base application partition."); app_size = p.size; }
        parts.push_back(std::move(p));
    }
    if (!app_size) throw std::invalid_argument("Service partition layout requires an application partition.");
    if (!o.ota_manager) {
        if (names.count("coredump")) throw std::invalid_argument("The base partition layout already contains a coredump partition.");
        std::uint64_t end = 0x9000;
        for (const auto& p : parts) end = std::max(end,p.offset+p.size);
        end = (end+0xfff) & ~std::uint64_t{0xfff};
        if (end+0x10000 > capacity) throw std::invalid_argument("The 64 KiB coredump partition does not fit while preserving existing partitions.");
        std::ostringstream out; out << base << "\n# ESPOS managed diagnostics partition.\ncoredump,data,coredump,0x" << std::hex << end << ",0x10000\n"; return out.str();
    }
    for (const auto* reserved : {"ota_0", "ota_1", "otadata", "coredump"}) if (names.count(reserved)) throw std::invalid_argument("OTA base layout contains a reserved partition label.");
    // Keep every data partition at its existing offset and find two equal slots
    // among the free ranges, reserving otadata and optional crash data first.
    std::vector<std::pair<std::uint64_t,std::uint64_t>> occupied;
    for (const auto& p : parts) if (!p.app) occupied.push_back({p.offset,p.offset+p.size});
    std::sort(occupied.begin(), occupied.end());
    const auto find_gap = [&](std::uint64_t size, std::uint64_t alignment) {
        std::uint64_t start = 0x9000;
        for (const auto& range : occupied) {
            start = (start + alignment - 1) / alignment * alignment;
            if (start + size <= range.first) return start;
            start = std::max(start, range.second);
        }
        start = (start + alignment - 1) / alignment * alignment;
        return start + size <= capacity ? start : std::uint64_t{0};
    };
    const auto reserve = [&](std::uint64_t size, std::uint64_t alignment) {
        const auto offset = find_gap(size, alignment);
        if (!offset) throw std::invalid_argument("Two OTA application slots do not fit the configured " + std::to_string(capacity / 1048576) + " MiB flash while preserving existing data/FAT/ngram partitions. Use a smaller application layout or a larger board flash configuration.");
        occupied.push_back({offset,offset+size}); std::sort(occupied.begin(), occupied.end()); return offset;
    };
    const auto metadata = reserve(0x2000,0x1000);
    const auto core = o.diagnostics && o.diagnostics_core_dump ? reserve(0x10000,0x1000) : 0;
    if (o.ota_slot_size_kib) app_size = std::uint64_t(o.ota_slot_size_kib) * 1024;
    else {
        std::vector<std::uint64_t> gaps; std::uint64_t start = 0x9000;
        for (const auto& region : occupied) {
            const auto aligned = (start + 0xffff) & ~std::uint64_t{0xffff};
            if (aligned < region.first) gaps.push_back((region.first-aligned) & ~std::uint64_t{0xffff});
            start = std::max(start,region.second);
        }
        start = (start+0xffff) & ~std::uint64_t{0xffff}; if (start < capacity) gaps.push_back((capacity-start) & ~std::uint64_t{0xffff});
        std::sort(gaps.begin(),gaps.end(),std::greater<std::uint64_t>{});
        app_size = gaps.empty() ? 0 : (gaps[0]/2) & ~std::uint64_t{0xffff};
        if (gaps.size()>1) app_size = std::max(app_size,gaps[1]);
    }
    if (app_size < 0x80000 || app_size % 0x10000) throw std::invalid_argument("Each OTA slot must be at least 512 KiB and a multiple of 64 KiB; available flash is insufficient.");
    const auto first = reserve(app_size,0x10000), second = reserve(app_size,0x10000);
    std::vector<std::pair<std::uint64_t,std::string>> rows;
    for (const auto& p : parts) if (!p.app) {
        std::ostringstream row;
        row << p.fields[0] << ',' << p.fields[1] << ',' << p.fields[2] << ",0x" << std::hex << p.offset << ",0x" << p.size;
        if (p.fields.size() == 6) row << ',' << p.fields[5];
        rows.emplace_back(p.offset,row.str()+"\n");
    }
    const auto add=[&](std::uint64_t offset,const char* name,const char* type,const char* subtype,std::uint64_t size) {
        std::ostringstream row; row << name << ',' << type << ',' << subtype << ",0x" << std::hex << offset << ",0x" << size << '\n';
        rows.emplace_back(offset,row.str());
    };
    add(metadata,"otadata","data","ota",0x2000);
    add(first,"ota_0","app","ota_0",app_size); add(second,"ota_1","app","ota_1",app_size);
    if(core) add(core,"coredump","data","coredump",0x10000);
    std::sort(rows.begin(),rows.end());
    std::ostringstream out; out << "# ESPOS managed OTA layout; existing data offsets retained.\n# Name,Type,SubType,Offset,Size,Flags\n";
    for(const auto& row:rows) out << row.second;
    return out.str();
}
}
std::string validate_service_configuration(const Options& o) {
    for (const auto& f : detail::service_numbers) if (o.*f.member < f.minimum || o.*f.member > f.maximum) return std::string(f.label) + " is outside its supported range.";
    if (o.ota_flash_capacity_mib && o.ota_flash_capacity_mib != 2 && o.ota_flash_capacity_mib != 4 && o.ota_flash_capacity_mib != 8 && o.ota_flash_capacity_mib != 16 && o.ota_flash_capacity_mib != 32 && o.ota_flash_capacity_mib != 64 && o.ota_flash_capacity_mib != 128) return "OTA flash size must match actual hardware: a power of two from 2 to 128 MiB (0 selects the board default).";
    if (o.ota_slot_size_kib && (o.ota_slot_size_kib < 512 || o.ota_slot_size_kib % 64)) return "OTA slot size must be 0 (automatic), or at least 512 KiB in multiples of 64 KiB.";
    if (!label(o.settings_namespace,15) || !label(o.settings_partition,15)) return "Settings namespace and partition label must be 1 to 15 ASCII label characters.";
    if (o.settings_namespace=="espos_secrets") return "Runtime settings must use a namespace separate from espos_secrets.";
    if (!std::regex_match(o.mdns_hostname,std::regex("[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?"))) return "mDNS hostname must be one DNS label of 1 to 63 characters without .local.";
    if (!clean_text(o.mdns_instance,63)) return "mDNS instance must contain 1 to 63 bytes without control characters.";
    if (!o.ota_url.empty() && (!std::regex_match(o.ota_url,std::regex("https://[^/@?#[:space:]]+(?:[/?][^[:space:]]*)?")) || o.ota_url.size() > 1023 || o.ota_url.find_first_of("@#\\") != std::string::npos || std::any_of(o.ota_url.begin(),o.ota_url.end(),[](unsigned char c) { return c>126 || c<33; }))) return "OTA URL must be an ASCII HTTPS URL without embedded credentials, fragments or backslashes, at most 1023 bytes.";
    if (!o.ota_url.empty()) {
        const auto end=o.ota_url.find_first_of("/?",8); const auto authority=o.ota_url.substr(8,end==std::string::npos?end:end-8);
        std::string port;
        if (authority.front()=='[') {
            const auto close=authority.find(']');
            if(close==std::string::npos || close<2 || (close+1<authority.size() && authority[close+1]!=':')) return "OTA URL has an invalid bracketed address.";
            if(close+1<authority.size()) port=authority.substr(close+2);
        } else {
            const auto colon=authority.find(':');
            if(colon!=std::string::npos) { if(!colon || authority.find(':',colon+1)!=std::string::npos) return "OTA URL has an invalid hostname or port."; port=authority.substr(colon+1); }
        }
        if (!port.empty()) { unsigned value=0; const auto p=std::from_chars(port.data(),port.data()+port.size(),value); if(p.ec!=std::errc{} || p.ptr!=port.data()+port.size() || value>65535) return "OTA URL port must be from 0 to 65535."; }
    }
    if (o.outbox_directory.size() < 2 || o.outbox_directory.size() > 160 || o.outbox_directory.front() != '/' || o.outbox_directory.back() == '/' || o.outbox_directory.find("..") != std::string::npos || o.outbox_directory.find("//") != std::string::npos || o.outbox_directory.find('\\') != std::string::npos || !clean_text(o.outbox_directory,160)) return "Outbox directory must be a bounded absolute path without .., repeated separators, backslashes or trailing slash.";
    { std::istringstream parts(o.outbox_directory); for(std::string part;std::getline(parts,part,'/');) if(part=="." || part=="..") return "Outbox directory cannot contain . or .. segments."; }
    if (detail::services_need_wifi(o) && (!o.wifi || !target_info(o.board).wifi)) return "Automatic OTA/mDNS/HTTP requires Include Wi-Fi on a Wi-Fi-capable target. Disable automatic startup for manual Ethernet integration.";
    if (detail::service_enabled(o,"http_service") && detail::managed_upnp(o) && o.http_port == o.upnp_http_port) return "HTTP and UPnP servers require distinct ports.";
    if (detail::service_enabled(o,"mqtt_outbox")) {
        if (!o.mqtt_agent || !detail::managed_mqtt(o) || !o.fat_filesystem || o.fat_backend == FatStorage::LibraryOnly) return "Automatic outbox needs an automatically configured MQTTAgent and mounted FAT filesystem. Leave automatic draining off for a manual filesystem/Agent.";
        if (o.outbox_directory.rfind(o.fat_mount_path + "/",0) != 0) return "Automatic outbox directory must be inside the configured FAT mount.";
        if (o.fat_backend == FatStorage::InternalFlash && o.outbox_max_bytes > std::uint64_t(o.fat_partition_size_kib) * 1024 / 2) return "Outbox byte cap must leave half the FAT partition available for journal compaction and filesystem metadata.";
    }
    try {
        if (o.ota_manager && !o.ota_ca_certificate.empty()) detail::read_service_asset(o.ota_ca_certificate);
        if (o.http_service && !o.http_server_certificate.empty()) detail::read_service_asset(o.http_server_certificate);
        if (o.http_private_key_provided && !o.http_private_key_file.empty()) detail::read_service_asset(o.http_private_key_file,true);
        if (o.http_token_provided && !o.http_token_file.empty()) detail::read_service_asset(o.http_token_file,false,true);
        if (detail::service_enabled(o,"http_service")) {
            if (!detail::has_http_private_file(o,false)) return "HTTP server stays disabled until an administrator token file is configured.";
            if (o.http_tls && (o.http_server_certificate.empty() || !detail::has_http_private_file(o,true))) return "HTTPS server needs a PEM server certificate and private key file.";
        }
        if (o.ota_manager || (o.diagnostics && o.diagnostics_core_dump)) detail::ota_partition_table(o);
    } catch (const std::exception& e) { return e.what(); }
    return {};
}
}
