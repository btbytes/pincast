#pragma once

#include "http_parse.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pastebin {

struct FileMeta {
    uint64_t id = 0;
    std::string filename;
    std::string stored_name;
    std::string content_type;
    uint64_t size = 0;
};

struct Entry {
    uint64_t id = 0;
    int64_t created_at = 0;
    std::string created_str;
    std::string kind;
    std::string text;
    std::string host_label;
    std::string from_ip;
    bool starred = false;
    int64_t expires_at = 0;
    std::vector<FileMeta> files;
};

struct QueryResult {
    uint64_t total = 0;
    std::vector<Entry> entries;
};

struct FilterCounts {
    uint64_t all = 0;
    uint64_t text = 0;
    uint64_t link = 0;
    uint64_t file = 0;
    uint64_t starred = 0;
};

struct StoreConfig {
    std::string data_dir;
};

std::string path_join(std::string_view a, std::string_view b);
std::string db_path(const StoreConfig& cfg);
std::string hosts_path(const StoreConfig& cfg);
std::string files_dir(const StoreConfig& cfg);
std::string file_disk_path(const StoreConfig& cfg, std::string_view stored_name);

bool ensure_dirs(const StoreConfig& cfg, std::string* err = nullptr);
bool write_file_atomic(const std::string& path, const std::vector<uint8_t>& data, std::string* err = nullptr);
std::optional<std::vector<uint8_t>> read_file_bytes(const std::string& path);
std::optional<std::string> read_file_text(const std::string& path);

std::string strip_nuls(std::string_view s);
std::string sanitize_filename(std::string_view raw);
std::string make_stored_name(uint64_t entry_id, uint64_t file_idx, std::string_view safe_name);

bool is_safe_url(std::string_view s);
bool is_single_link(std::string_view s);
bool is_safe_inline_image(std::string_view content_type, std::string_view filename);
bool is_markdown_file(std::string_view content_type, std::string_view filename);
bool is_csv_file(std::string_view content_type, std::string_view filename);
bool is_tsv_file(std::string_view content_type, std::string_view filename);
bool is_json_file(std::string_view content_type, std::string_view filename);
bool is_pdf_file(std::string_view content_type, std::string_view filename);
bool is_audio_file(std::string_view content_type, std::string_view filename);
bool is_video_file(std::string_view content_type, std::string_view filename);
bool is_text_preview_file(std::string_view content_type, std::string_view filename);
std::string file_preview_kind(std::string_view content_type, std::string_view filename);
std::optional<std::string> safe_inline_mime(std::string_view content_type, std::string_view filename);

std::string format_now_str(int64_t unix_sec);
std::optional<std::string> lookup_host_label(const StoreConfig& cfg, std::string_view ip);

std::string json_escape(std::string_view s);
std::string json_encode_string(std::string_view s);
std::string json_encode_query_result(const QueryResult& res);

std::optional<QueryResult> query_entries(
    const StoreConfig& cfg,
    std::string_view query,
    std::string_view filter,
    uint64_t limit,
    uint64_t only_id,
    std::string* err = nullptr
);

std::optional<FilterCounts> get_counts(const StoreConfig& cfg, std::string* err = nullptr);
std::optional<Entry> find_entry(const StoreConfig& cfg, uint64_t id, std::string* err = nullptr);
std::optional<FileMeta> find_file(const StoreConfig& cfg, uint64_t file_id, std::string* err = nullptr);

std::optional<uint64_t> create_entry(
    const StoreConfig& cfg,
    std::string_view raw_text,
    const std::vector<UploadFile>& uploads,
    std::string_view host_label,
    std::string_view from_ip,
    std::string* err = nullptr
);

std::optional<bool> toggle_star(const StoreConfig& cfg, uint64_t id, std::string* err = nullptr);
bool delete_entry(const StoreConfig& cfg, uint64_t id, std::string* err = nullptr);

} // namespace pastebin
