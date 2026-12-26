#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pastebin {

struct FormField {
    std::string name;
    std::string value;
};

struct UploadFile {
    std::string field;
    std::string filename;
    std::string content_type;
    std::vector<uint8_t> data;
};

struct MultipartData {
    std::vector<FormField> fields;
    std::vector<UploadFile> files;
};

uint8_t ascii_lower_byte(uint8_t b);
std::string ascii_lower(std::string_view s);
std::optional<uint8_t> hex_val(uint8_t b);
std::string percent_decode(std::string_view s);
std::string percent_encode_component(std::string_view s);
std::string trim_ascii_ws(std::string_view s);
std::string strip_quotes(std::string_view s);

std::vector<FormField> parse_urlencoded(std::string_view raw);
std::optional<std::string> field_get(const std::vector<FormField>& fields, std::string_view name);
std::string field_get_or(const std::vector<FormField>& fields, std::string_view name, std::string_view fallback);

std::optional<size_t> find_bytes(
    const uint8_t* haystack, size_t hlen,
    size_t start,
    const uint8_t* needle, size_t nlen
);

std::optional<std::string> extract_header_param(std::string_view header_val, std::string_view param_name);
std::optional<std::string> extract_boundary(std::string_view content_type);
MultipartData parse_multipart(const std::vector<uint8_t>& body, std::string_view boundary);

} // namespace pastebin
