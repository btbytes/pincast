#pragma once

#include "store.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace pastebin {

void html_escape_into(std::string& out, std::string_view s);
std::string html_escape(std::string_view s);
std::string format_bytes(uint64_t size);
uint64_t count_lines(std::string_view s);
void render_linkified_into(std::string& out, std::string_view s);

std::string render_page(
    std::string_view script_name,
    const std::vector<Entry>& entries,
    const FilterCounts& counts,
    std::string_view query,
    std::string_view active_filter,
    uint64_t total_matched,
    uint64_t shown_limit,
    uint64_t single_id,
    std::string_view notice
);

std::string render_file_preview_page(
    std::string_view script_name,
    const FileMeta& fm,
    std::string_view kind,
    std::string_view content,
    bool truncated
);

std::string render_help_page(std::string_view script_name);

} // namespace pastebin
