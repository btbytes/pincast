#include "store.hpp"

#include <sqlite3.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace pastebin {

namespace {

bool ends_with_sv(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

bool starts_with_sv(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

int exec_sql(sqlite3* db, const char* sql) {
    char* errmsg = nullptr;
    int rc = sqlite3_exec(db, sql, nullptr, nullptr, &errmsg);
    if (errmsg) sqlite3_free(errmsg);
    return rc;
}

bool init_schema(sqlite3* db) {
    static constexpr const char* kPragmas =
        "PRAGMA journal_mode = WAL;"
        "PRAGMA synchronous = NORMAL;"
        "PRAGMA busy_timeout = 5000;"
        "PRAGMA foreign_keys = ON;"
        "PRAGMA temp_store = MEMORY;"
        "PRAGMA mmap_size = 67108864;"
        "PRAGMA cache_size = -8192;"
        "PRAGMA journal_size_limit = 16777216;"
        "PRAGMA auto_vacuum = INCREMENTAL;";
    if (exec_sql(db, kPragmas) != SQLITE_OK) return false;

    static constexpr const char* kDdl =
        "CREATE TABLE IF NOT EXISTS entries ("
        "  id          INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  created_at  INTEGER NOT NULL,"
        "  created_str TEXT    NOT NULL,"
        "  kind        TEXT    NOT NULL CHECK(kind IN ('text','link','file')),"
        "  text        TEXT    NOT NULL DEFAULT '',"
        "  filenames   TEXT    NOT NULL DEFAULT '',"
        "  host_label  TEXT    NOT NULL DEFAULT '',"
        "  from_ip     TEXT    NOT NULL DEFAULT '',"
        "  starred     INTEGER NOT NULL DEFAULT 0 CHECK(starred IN (0,1)),"
        "  expires_at  INTEGER"
        ");"
        "CREATE TABLE IF NOT EXISTS entry_files ("
        "  id           INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  entry_id     INTEGER NOT NULL REFERENCES entries(id) ON DELETE CASCADE,"
        "  filename     TEXT    NOT NULL,"
        "  stored_name  TEXT    NOT NULL,"
        "  content_type TEXT    NOT NULL DEFAULT 'application/octet-stream',"
        "  size         INTEGER NOT NULL DEFAULT 0"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_entries_created_desc ON entries(created_at DESC, id DESC);"
        "CREATE INDEX IF NOT EXISTS idx_entries_kind_desc    ON entries(kind, created_at DESC, id DESC);"
        "CREATE INDEX IF NOT EXISTS idx_entries_starred_desc ON entries(created_at DESC, id DESC) WHERE starred = 1;"
        "CREATE INDEX IF NOT EXISTS idx_entries_expires      ON entries(expires_at) WHERE starred = 0 AND expires_at IS NOT NULL;"
        "CREATE INDEX IF NOT EXISTS idx_entry_files_entry    ON entry_files(entry_id);"
        "CREATE VIRTUAL TABLE IF NOT EXISTS entries_fts USING fts5("
        "  text, filenames, host_label, from_ip,"
        "  content='entries', content_rowid='id',"
        "  tokenize='unicode61 remove_diacritics 2',"
        "  prefix='2 3 4'"
        ");"
        "CREATE TRIGGER IF NOT EXISTS entries_ai AFTER INSERT ON entries BEGIN"
        "  INSERT INTO entries_fts(rowid, text, filenames, host_label, from_ip)"
        "  VALUES (new.id, new.text, new.filenames, new.host_label, new.from_ip);"
        "END;"
        "CREATE TRIGGER IF NOT EXISTS entries_ad AFTER DELETE ON entries BEGIN"
        "  INSERT INTO entries_fts(entries_fts, rowid, text, filenames, host_label, from_ip)"
        "  VALUES ('delete', old.id, old.text, old.filenames, old.host_label, old.from_ip);"
        "END;"
        "CREATE TRIGGER IF NOT EXISTS entries_au AFTER UPDATE OF text, filenames, host_label, from_ip ON entries BEGIN"
        "  INSERT INTO entries_fts(entries_fts, rowid, text, filenames, host_label, from_ip)"
        "  VALUES ('delete', old.id, old.text, old.filenames, old.host_label, old.from_ip);"
        "  INSERT INTO entries_fts(rowid, text, filenames, host_label, from_ip)"
        "  VALUES (new.id, new.text, new.filenames, new.host_label, new.from_ip);"
        "END;";
    return exec_sql(db, kDdl) == SQLITE_OK;
}

struct DbGuard {
    sqlite3* db = nullptr;
    ~DbGuard() {
        if (db) {
            exec_sql(db, "PRAGMA optimize;");
            sqlite3_close(db);
        }
    }
};

sqlite3* open_db(const StoreConfig& cfg, std::string* err) {
    if (!ensure_dirs(cfg, err)) return nullptr;
    std::string p = db_path(cfg);
    sqlite3* db = nullptr;
    int rc = sqlite3_open_v2(
        p.c_str(), &db,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
        nullptr
    );
    if (rc != SQLITE_OK || !db) {
        if (err) *err = db ? sqlite3_errmsg(db) : "sqlite3_open_v2 failed";
        if (db) sqlite3_close(db);
        return nullptr;
    }
    sqlite3_busy_timeout(db, 5000);
    if (!init_schema(db)) {
        if (err) *err = sqlite3_errmsg(db);
        sqlite3_close(db);
        return nullptr;
    }
    return db;
}

std::string col_text(sqlite3_stmt* st, int col) {
    const unsigned char* p = sqlite3_column_text(st, col);
    int n = sqlite3_column_bytes(st, col);
    if (!p || n <= 0) return {};
    return std::string(reinterpret_cast<const char*>(p), static_cast<size_t>(n));
}

bool build_fts_query(std::string_view raw, std::string& out) {
    out.clear();
    size_t i = 0;
    const size_t n = raw.size();
    int tokens = 0;
    auto is_tok = [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c >= 0x80;
    };
    while (i < n) {
        while (i < n && !is_tok(static_cast<unsigned char>(raw[i]))) ++i;
        if (i >= n) break;
        size_t start = i;
        while (i < n && is_tok(static_cast<unsigned char>(raw[i]))) ++i;
        if (i == start) continue;
        if (tokens > 0) out.push_back(' ');
        out.push_back('"');
        out.append(raw.substr(start, i - start));
        out.append("\"*");
        ++tokens;
    }
    return tokens > 0;
}

bool parse_optional_id_query(std::string_view q, int64_t& out_id) {
    size_t i = 0;
    while (i < q.size() && (q[i] == ' ' || q[i] == '\t')) ++i;
    if (i < q.size() && q[i] == '#') ++i;
    if (i >= q.size() || q[i] < '0' || q[i] > '9') return false;
    int64_t v = 0;
    while (i < q.size() && q[i] >= '0' && q[i] <= '9') {
        v = v * 10 + (q[i] - '0');
        ++i;
    }
    while (i < q.size() && (q[i] == ' ' || q[i] == '\t')) ++i;
    if (i != q.size() || v <= 0) return false;
    out_id = v;
    return true;
}

std::vector<FileMeta> load_entry_files(sqlite3* db, int64_t entry_id) {
    std::vector<FileMeta> out;
    static constexpr const char* kSql =
        "SELECT id, filename, stored_name, content_type, size "
        "FROM entry_files WHERE entry_id = ?1 ORDER BY id ASC;";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, kSql, -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(st, 1, entry_id);
    while (sqlite3_step(st) == SQLITE_ROW) {
        FileMeta fm;
        fm.id = static_cast<uint64_t>(sqlite3_column_int64(st, 0));
        fm.filename = col_text(st, 1);
        fm.stored_name = col_text(st, 2);
        fm.content_type = col_text(st, 3);
        fm.size = static_cast<uint64_t>(sqlite3_column_int64(st, 4));
        out.push_back(std::move(fm));
    }
    sqlite3_finalize(st);
    return out;
}

} // namespace

std::string path_join(std::string_view a, std::string_view b) {
    if (a.empty()) return std::string(b);
    if (b.empty()) return std::string(a);
    std::string out(a);
    if (out.back() != '/' && b.front() != '/') out.push_back('/');
    else if (out.back() == '/' && b.front() == '/') out.pop_back();
    out.append(b);
    return out;
}

std::string db_path(const StoreConfig& cfg) {
    return path_join(cfg.data_dir, "pastebin.db");
}

std::string hosts_path(const StoreConfig& cfg) {
    return path_join(cfg.data_dir, "hosts.txt");
}

std::string files_dir(const StoreConfig& cfg) {
    return path_join(cfg.data_dir, "files");
}

std::string file_disk_path(const StoreConfig& cfg, std::string_view stored_name) {
    return path_join(files_dir(cfg), stored_name);
}

bool ensure_dirs(const StoreConfig& cfg, std::string* err) {
    std::error_code ec;
    std::filesystem::create_directories(cfg.data_dir, ec);
    if (ec) {
        if (err) *err = ec.message();
        return false;
    }
    std::filesystem::create_directories(files_dir(cfg), ec);
    if (ec) {
        if (err) *err = ec.message();
        return false;
    }
    return true;
}

bool write_file_atomic(const std::string& path, const std::vector<uint8_t>& data, std::string* err) {
    std::string tmp = path + ".tmp." + std::to_string(static_cast<unsigned long>(::getpid()));
    FILE* fp = std::fopen(tmp.c_str(), "wb");
    if (!fp) {
        if (err) *err = std::strerror(errno);
        return false;
    }
    bool ok = true;
    if (!data.empty()) {
        ok = std::fwrite(data.data(), 1, data.size(), fp) == data.size();
    }
    if (std::fflush(fp) != 0) ok = false;
    if (std::fclose(fp) != 0) ok = false;
    if (!ok) {
        std::remove(tmp.c_str());
        if (err) *err = "failed writing file";
        return false;
    }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        std::remove(tmp.c_str());
        if (err) *err = std::strerror(errno);
        return false;
    }
    return true;
}

std::optional<std::vector<uint8_t>> read_file_bytes(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return std::nullopt;
    std::streamsize sz = ifs.tellg();
    if (sz < 0) return std::nullopt;
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (sz > 0 && !ifs.read(reinterpret_cast<char*>(buf.data()), sz)) {
        return std::nullopt;
    }
    return buf;
}

std::optional<std::string> read_file_text(const std::string& path) {
    auto bytes = read_file_bytes(path);
    if (!bytes) return std::nullopt;
    return std::string(reinterpret_cast<const char*>(bytes->data()), bytes->size());
}

std::string strip_nuls(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c != '\0') out.push_back(c);
    }
    return out;
}

std::string sanitize_filename(std::string_view raw) {
    size_t last_sep = 0;
    bool found_sep = false;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '/' || raw[i] == '\\') {
            last_sep = i + 1;
            found_sep = true;
        }
    }
    std::string_view base = found_sep ? raw.substr(last_sep) : raw;
    std::string out;
    out.reserve(base.size());
    size_t kept = 0;
    for (unsigned char b : base) {
        if (kept >= 120) break;
        bool safe = (b >= '0' && b <= '9') ||
                    (b >= 'A' && b <= 'Z') ||
                    (b >= 'a' && b <= 'z') ||
                    b == '-' || b == '_' || b == '.' || b == ' ';
        if (safe) {
            out.push_back(static_cast<char>(b));
            ++kept;
        } else if (b >= 32 && b < 127) {
            out.push_back('_');
            ++kept;
        }
    }
    std::string cleaned = trim_ascii_ws(out);
    size_t start = 0;
    while (start < cleaned.size() && cleaned[start] == '.') ++start;
    std::string final_name = trim_ascii_ws(std::string_view(cleaned).substr(start));
    return final_name.empty() ? "file.bin" : final_name;
}

std::string make_stored_name(uint64_t entry_id, uint64_t file_idx, std::string_view safe_name) {
    std::string out = std::to_string(entry_id) + "-" + std::to_string(file_idx) + "-";
    out.reserve(out.size() + safe_name.size());
    for (char c : safe_name) {
        out.push_back(c == ' ' ? '_' : c);
    }
    return out;
}

bool is_safe_url(std::string_view s) {
    std::string lower = ascii_lower(s);
    if (starts_with_sv(lower, "http://")) return s.size() > 7;
    if (starts_with_sv(lower, "https://")) return s.size() > 8;
    return false;
}

bool is_single_link(std::string_view s) {
    std::string t = trim_ascii_ws(s);
    if (!is_safe_url(t)) return false;
    for (unsigned char b : t) {
        if (b == ' ' || b == '\t' || b == '\r' || b == '\n') return false;
    }
    return true;
}

bool is_safe_inline_image(std::string_view content_type, std::string_view filename) {
    std::string ct = ascii_lower(content_type);
    if (starts_with_sv(ct, "image/png") ||
        starts_with_sv(ct, "image/jpeg") ||
        starts_with_sv(ct, "image/gif") ||
        starts_with_sv(ct, "image/webp")) {
        return true;
    }
    std::string fnl = ascii_lower(filename);
    return ends_with_sv(fnl, ".png") || ends_with_sv(fnl, ".jpg") ||
           ends_with_sv(fnl, ".jpeg") || ends_with_sv(fnl, ".gif") ||
           ends_with_sv(fnl, ".webp");
}

bool is_markdown_file(std::string_view content_type, std::string_view filename) {
    std::string ct = ascii_lower(content_type);
    if (starts_with_sv(ct, "text/markdown") || starts_with_sv(ct, "text/x-markdown")) return true;
    std::string fnl = ascii_lower(filename);
    return ends_with_sv(fnl, ".md") || ends_with_sv(fnl, ".markdown") || ends_with_sv(fnl, ".mdx");
}

bool is_csv_file(std::string_view content_type, std::string_view filename) {
    std::string ct = ascii_lower(content_type);
    std::string fnl = ascii_lower(filename);
    return starts_with_sv(ct, "text/csv") || ends_with_sv(fnl, ".csv");
}

bool is_tsv_file(std::string_view content_type, std::string_view filename) {
    std::string ct = ascii_lower(content_type);
    std::string fnl = ascii_lower(filename);
    return starts_with_sv(ct, "text/tab-separated-values") || ends_with_sv(fnl, ".tsv");
}

bool is_json_file(std::string_view content_type, std::string_view filename) {
    std::string ct = ascii_lower(content_type);
    std::string fnl = ascii_lower(filename);
    return starts_with_sv(ct, "application/json") || starts_with_sv(ct, "text/json") || ends_with_sv(fnl, ".json");
}

bool is_pdf_file(std::string_view content_type, std::string_view filename) {
    std::string ct = ascii_lower(content_type);
    std::string fnl = ascii_lower(filename);
    return starts_with_sv(ct, "application/pdf") || ends_with_sv(fnl, ".pdf");
}

bool is_audio_file(std::string_view content_type, std::string_view filename) {
    std::string ct = ascii_lower(content_type);
    if (starts_with_sv(ct, "audio/mpeg") || starts_with_sv(ct, "audio/wav") ||
        starts_with_sv(ct, "audio/x-wav") || starts_with_sv(ct, "audio/ogg") ||
        starts_with_sv(ct, "audio/mp4") || starts_with_sv(ct, "audio/webm") ||
        starts_with_sv(ct, "audio/flac")) {
        return true;
    }
    std::string fnl = ascii_lower(filename);
    return ends_with_sv(fnl, ".mp3") || ends_with_sv(fnl, ".wav") ||
           ends_with_sv(fnl, ".ogg") || ends_with_sv(fnl, ".m4a") ||
           ends_with_sv(fnl, ".flac");
}

bool is_video_file(std::string_view content_type, std::string_view filename) {
    std::string ct = ascii_lower(content_type);
    if (starts_with_sv(ct, "video/mp4") || starts_with_sv(ct, "video/webm") ||
        starts_with_sv(ct, "video/ogg") || starts_with_sv(ct, "video/quicktime")) {
        return true;
    }
    std::string fnl = ascii_lower(filename);
    return ends_with_sv(fnl, ".mp4") || ends_with_sv(fnl, ".webm") ||
           ends_with_sv(fnl, ".ogv") || ends_with_sv(fnl, ".mov");
}

bool is_text_preview_file(std::string_view content_type, std::string_view filename) {
    if (is_markdown_file(content_type, filename) ||
        is_csv_file(content_type, filename) ||
        is_tsv_file(content_type, filename) ||
        is_json_file(content_type, filename)) {
        return true;
    }
    std::string ct = ascii_lower(content_type);
    if (starts_with_sv(ct, "text/") ||
        starts_with_sv(ct, "application/xml") ||
        starts_with_sv(ct, "application/yaml") ||
        starts_with_sv(ct, "application/x-yaml") ||
        starts_with_sv(ct, "application/toml") ||
        starts_with_sv(ct, "application/javascript")) {
        return true;
    }
    std::string fnl = ascii_lower(filename);
    static constexpr std::string_view kExts[] = {
        ".txt", ".log", ".sh", ".zsh", ".bash", ".py", ".js", ".mjs",
        ".ts", ".tsx", ".jsx", ".rs", ".blood", ".go", ".c", ".h",
        ".cc", ".cpp", ".hpp", ".java", ".rb", ".sql", ".yaml", ".yml",
        ".toml", ".ini", ".conf", ".cfg", ".css", ".html", ".htm", ".xml",
        ".svg", ".diff", ".patch", ".makefile"
    };
    for (auto ext : kExts) {
        if (ends_with_sv(fnl, ext)) return true;
    }
    return fnl == "makefile" || fnl == "dockerfile";
}

std::string file_preview_kind(std::string_view content_type, std::string_view filename) {
    if (is_markdown_file(content_type, filename)) return "md";
    if (is_csv_file(content_type, filename)) return "csv";
    if (is_tsv_file(content_type, filename)) return "tsv";
    if (is_json_file(content_type, filename)) return "json";
    if (is_text_preview_file(content_type, filename)) return "code";
    return {};
}

std::optional<std::string> safe_inline_mime(std::string_view content_type, std::string_view filename) {
    std::string fnl = ascii_lower(filename);
    if (is_safe_inline_image(content_type, filename)) {
        if (ends_with_sv(fnl, ".png")) return "image/png";
        if (ends_with_sv(fnl, ".jpg") || ends_with_sv(fnl, ".jpeg")) return "image/jpeg";
        if (ends_with_sv(fnl, ".gif")) return "image/gif";
        if (ends_with_sv(fnl, ".webp")) return "image/webp";
        return std::string(content_type);
    }
    if (is_pdf_file(content_type, filename)) return "application/pdf";
    if (is_audio_file(content_type, filename)) {
        if (ends_with_sv(fnl, ".mp3")) return "audio/mpeg";
        if (ends_with_sv(fnl, ".wav")) return "audio/wav";
        if (ends_with_sv(fnl, ".ogg")) return "audio/ogg";
        if (ends_with_sv(fnl, ".m4a")) return "audio/mp4";
        if (ends_with_sv(fnl, ".flac")) return "audio/flac";
        return std::string(content_type);
    }
    if (is_video_file(content_type, filename)) {
        if (ends_with_sv(fnl, ".mp4")) return "video/mp4";
        if (ends_with_sv(fnl, ".webm")) return "video/webm";
        if (ends_with_sv(fnl, ".ogv")) return "video/ogg";
        if (ends_with_sv(fnl, ".mov")) return "video/quicktime";
        return std::string(content_type);
    }
    return std::nullopt;
}

std::string format_now_str(int64_t unix_sec) {
    std::time_t t = static_cast<std::time_t>(unix_sec);
    std::tm tm_buf{};
    if (!localtime_r(&t, &tm_buf)) {
        gmtime_r(&t, &tm_buf);
    }
    char out[32];
    if (std::strftime(out, sizeof(out), "%Y-%m-%d %H:%M", &tm_buf) == 0) {
        return {};
    }
    return std::string(out);
}

std::optional<std::string> lookup_host_label(const StoreConfig& cfg, std::string_view ip) {
    if (ip.empty()) return std::nullopt;
    auto raw = read_file_text(hosts_path(cfg));
    if (!raw) return std::nullopt;
    std::string_view sv(*raw);
    size_t start = 0;
    while (start <= sv.size()) {
        size_t nl = sv.find('\n', start);
        size_t end = (nl == std::string_view::npos) ? sv.size() : nl;
        std::string line = trim_ascii_ws(sv.substr(start, end - start));
        if (!line.empty() && line.front() != '#') {
            size_t sp = 0;
            while (sp < line.size() && line[sp] != ' ' && line[sp] != '\t') ++sp;
            if (sp < line.size()) {
                std::string row_ip = trim_ascii_ws(std::string_view(line).substr(0, sp));
                if (row_ip == ip) {
                    std::string lbl = trim_ascii_ws(std::string_view(line).substr(sp));
                    if (!lbl.empty()) return lbl;
                }
            }
        }
        if (nl == std::string_view::npos) break;
        start = nl + 1;
    }
    return std::nullopt;
}

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (c < 0x20) {
                    char esc[8];
                    std::snprintf(esc, sizeof(esc), "\\u%04x", static_cast<unsigned>(c));
                    out.append(esc, 6);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

std::string json_encode_string(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    out.append(json_escape(s));
    out.push_back('"');
    return out;
}

std::string json_encode_query_result(const QueryResult& res) {
    std::string out;
    out.reserve(256 + res.entries.size() * 256);
    out.append("{\"total\":");
    out.append(std::to_string(res.total));
    out.append(",\"entries\":[");
    for (size_t i = 0; i < res.entries.size(); ++i) {
        const auto& e = res.entries[i];
        if (i > 0) out.push_back(',');
        out.append("{\"id\":");
        out.append(std::to_string(e.id));
        out.append(",\"created_at\":");
        out.append(std::to_string(e.created_at));
        out.append(",\"created_str\":");
        out.append(json_encode_string(e.created_str));
        out.append(",\"kind\":");
        out.append(json_encode_string(e.kind));
        out.append(",\"text\":");
        out.append(json_encode_string(e.text));
        out.append(",\"host_label\":");
        out.append(json_encode_string(e.host_label));
        out.append(",\"from_ip\":");
        out.append(json_encode_string(e.from_ip));
        out.append(",\"starred\":");
        out.append(e.starred ? "true" : "false");
        out.append(",\"expires_at\":");
        out.append(std::to_string(e.expires_at));
        out.append(",\"files\":[");
        for (size_t j = 0; j < e.files.size(); ++j) {
            const auto& f = e.files[j];
            if (j > 0) out.push_back(',');
            out.append("{\"id\":");
            out.append(std::to_string(f.id));
            out.append(",\"filename\":");
            out.append(json_encode_string(f.filename));
            out.append(",\"stored_name\":");
            out.append(json_encode_string(f.stored_name));
            out.append(",\"content_type\":");
            out.append(json_encode_string(f.content_type));
            out.append(",\"size\":");
            out.append(std::to_string(f.size));
            out.push_back('}');
        }
        out.append("]}");
    }
    out.append("]}");
    return out;
}

std::optional<QueryResult> query_entries(
    const StoreConfig& cfg,
    std::string_view query,
    std::string_view filter,
    uint64_t limit,
    uint64_t only_id,
    std::string* err
) {
    DbGuard g{open_db(cfg, err)};
    if (!g.db) return std::nullopt;
    if (limit == 0) limit = 50;

    std::string q = strip_nuls(trim_ascii_ws(query));
    std::string f = ascii_lower(trim_ascii_ws(filter));

    std::string fts_q;
    bool has_q = !q.empty();
    int64_t exact_id = 0;
    bool is_id_q = has_q && parse_optional_id_query(q, exact_id);
    bool has_fts = has_q && !is_id_q && build_fts_query(q, fts_q);

    bool f_starred = (f == "starred");
    bool f_kind = (f == "text" || f == "link" || f == "file");

    std::string where = " WHERE 1=1";
    if (only_id > 0) where.append(" AND e.id = :only_id");
    if (f_starred) where.append(" AND e.starred = 1");
    else if (f_kind) where.append(" AND e.kind = :kind");

    bool use_like = false;
    if (has_q) {
        if (is_id_q) {
            where.append(" AND (e.id = :exact_id OR e.text LIKE :like_q ESCAPE '\\' OR e.from_ip LIKE :like_q ESCAPE '\\')");
            use_like = true;
        } else if (has_fts) {
            where.append(" AND (e.id IN (SELECT rowid FROM entries_fts WHERE entries_fts MATCH :fts_q) OR e.text LIKE :like_q ESCAPE '\\' OR e.filenames LIKE :like_q ESCAPE '\\' OR e.from_ip LIKE :like_q ESCAPE '\\')");
            use_like = true;
        } else {
            where.append(" AND (e.text LIKE :like_q ESCAPE '\\' OR e.filenames LIKE :like_q ESCAPE '\\' OR e.host_label LIKE :like_q ESCAPE '\\' OR e.from_ip LIKE :like_q ESCAPE '\\')");
            use_like = true;
        }
    }

    std::string like_pat;
    if (use_like) {
        like_pat.push_back('%');
        for (char c : q) {
            if (c == '%' || c == '_' || c == '\\') like_pat.push_back('\\');
            like_pat.push_back(c);
        }
        like_pat.push_back('%');
    }

    auto bind_params = [&](sqlite3_stmt* st) {
        int idx;
        if (only_id > 0 && (idx = sqlite3_bind_parameter_index(st, ":only_id")) > 0)
            sqlite3_bind_int64(st, idx, static_cast<sqlite3_int64>(only_id));
        if (f_kind && (idx = sqlite3_bind_parameter_index(st, ":kind")) > 0)
            sqlite3_bind_text(st, idx, f.c_str(), static_cast<int>(f.size()), SQLITE_TRANSIENT);
        if (is_id_q && (idx = sqlite3_bind_parameter_index(st, ":exact_id")) > 0)
            sqlite3_bind_int64(st, idx, exact_id);
        if (has_fts && (idx = sqlite3_bind_parameter_index(st, ":fts_q")) > 0)
            sqlite3_bind_text(st, idx, fts_q.c_str(), static_cast<int>(fts_q.size()), SQLITE_TRANSIENT);
        if (use_like && (idx = sqlite3_bind_parameter_index(st, ":like_q")) > 0)
            sqlite3_bind_text(st, idx, like_pat.c_str(), static_cast<int>(like_pat.size()), SQLITE_TRANSIENT);
    };

    QueryResult res;
    std::string cnt_sql = "SELECT COUNT(*) FROM entries e" + where;
    sqlite3_stmt* cst = nullptr;
    if (sqlite3_prepare_v2(g.db, cnt_sql.c_str(), -1, &cst, nullptr) == SQLITE_OK) {
        bind_params(cst);
        if (sqlite3_step(cst) == SQLITE_ROW) {
            res.total = static_cast<uint64_t>(sqlite3_column_int64(cst, 0));
        }
        sqlite3_finalize(cst);
    }

    std::string sel_sql =
        "SELECT e.id, e.created_at, e.created_str, e.kind, e.text, e.host_label, e.from_ip, e.starred, e.expires_at "
        "FROM entries e" + where + " ORDER BY e.created_at DESC, e.id DESC LIMIT :lim;";

    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(g.db, sel_sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        bind_params(st);
        int lim_idx = sqlite3_bind_parameter_index(st, ":lim");
        if (lim_idx > 0) sqlite3_bind_int64(st, lim_idx, static_cast<sqlite3_int64>(limit));
        while (sqlite3_step(st) == SQLITE_ROW) {
            Entry e;
            e.id = static_cast<uint64_t>(sqlite3_column_int64(st, 0));
            e.created_at = sqlite3_column_int64(st, 1);
            e.created_str = col_text(st, 2);
            e.kind = col_text(st, 3);
            e.text = col_text(st, 4);
            e.host_label = col_text(st, 5);
            e.from_ip = col_text(st, 6);
            e.starred = sqlite3_column_int(st, 7) != 0;
            e.expires_at = (sqlite3_column_type(st, 8) == SQLITE_NULL) ? 0 : sqlite3_column_int64(st, 8);
            e.files = load_entry_files(g.db, static_cast<int64_t>(e.id));
            res.entries.push_back(std::move(e));
        }
        sqlite3_finalize(st);
    }

    return res;
}

std::optional<FilterCounts> get_counts(const StoreConfig& cfg, std::string* err) {
    DbGuard g{open_db(cfg, err)};
    if (!g.db) return std::nullopt;
    static constexpr const char* kSql =
        "SELECT "
        "  COUNT(*),"
        "  COALESCE(SUM(CASE WHEN kind='text' THEN 1 ELSE 0 END), 0),"
        "  COALESCE(SUM(CASE WHEN kind='link' THEN 1 ELSE 0 END), 0),"
        "  COALESCE(SUM(CASE WHEN kind='file' THEN 1 ELSE 0 END), 0),"
        "  COALESCE(SUM(CASE WHEN starred=1 THEN 1 ELSE 0 END), 0) "
        "FROM entries;";
    FilterCounts counts;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(g.db, kSql, -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            counts.all = static_cast<uint64_t>(sqlite3_column_int64(st, 0));
            counts.text = static_cast<uint64_t>(sqlite3_column_int64(st, 1));
            counts.link = static_cast<uint64_t>(sqlite3_column_int64(st, 2));
            counts.file = static_cast<uint64_t>(sqlite3_column_int64(st, 3));
            counts.starred = static_cast<uint64_t>(sqlite3_column_int64(st, 4));
        }
        sqlite3_finalize(st);
    }
    return counts;
}

std::optional<Entry> find_entry(const StoreConfig& cfg, uint64_t id, std::string* err) {
    auto res = query_entries(cfg, "", "all", 1, id, err);
    if (!res || res->entries.empty()) return std::nullopt;
    return res->entries.front();
}

std::optional<FileMeta> find_file(const StoreConfig& cfg, uint64_t file_id, std::string* err) {
    DbGuard g{open_db(cfg, err)};
    if (!g.db) return std::nullopt;
    static constexpr const char* kSql =
        "SELECT id, filename, stored_name, content_type, size FROM entry_files WHERE id = ?1;";
    sqlite3_stmt* st = nullptr;
    std::optional<FileMeta> out;
    if (sqlite3_prepare_v2(g.db, kSql, -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, static_cast<sqlite3_int64>(file_id));
        if (sqlite3_step(st) == SQLITE_ROW) {
            FileMeta fm;
            fm.id = static_cast<uint64_t>(sqlite3_column_int64(st, 0));
            fm.filename = col_text(st, 1);
            fm.stored_name = col_text(st, 2);
            fm.content_type = col_text(st, 3);
            fm.size = static_cast<uint64_t>(sqlite3_column_int64(st, 4));
            out = std::move(fm);
        }
        sqlite3_finalize(st);
    }
    return out;
}

std::optional<uint64_t> create_entry(
    const StoreConfig& cfg,
    std::string_view raw_text,
    const std::vector<UploadFile>& uploads,
    std::string_view host_label,
    std::string_view from_ip,
    std::string* err
) {
    std::string text = strip_nuls(trim_ascii_ws(raw_text));
    bool has_files = !uploads.empty();
    if (text.empty() && !has_files) return std::nullopt;

    DbGuard g{open_db(cfg, err)};
    if (!g.db) return std::nullopt;

    int64_t created_at = static_cast<int64_t>(std::time(nullptr));
    std::string created_str = format_now_str(created_at);
    const char* kind = has_files ? "file" : (is_single_link(text) ? "link" : "text");
    std::string clean_host = strip_nuls(trim_ascii_ws(host_label));
    std::string clean_ip = strip_nuls(from_ip);

    static constexpr const char* kInsertEntry =
        "INSERT INTO entries(created_at, created_str, kind, text, filenames, host_label, from_ip, starred, expires_at) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, 0, NULL);";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(g.db, kInsertEntry, -1, &st, nullptr) != SQLITE_OK) {
        if (err) *err = sqlite3_errmsg(g.db);
        return std::nullopt;
    }
    sqlite3_bind_int64(st, 1, created_at);
    sqlite3_bind_text(st, 2, created_str.c_str(), static_cast<int>(created_str.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, kind, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 4, text.c_str(), static_cast<int>(text.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, "", 0, SQLITE_STATIC);
    sqlite3_bind_text(st, 6, clean_host.c_str(), static_cast<int>(clean_host.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 7, clean_ip.c_str(), static_cast<int>(clean_ip.size()), SQLITE_TRANSIENT);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) {
        if (err) *err = sqlite3_errmsg(g.db);
        return std::nullopt;
    }
    uint64_t entry_id = static_cast<uint64_t>(sqlite3_last_insert_rowid(g.db));

    if (has_files) {
        std::string names_joined;
        uint64_t idx = 1;
        static constexpr const char* kInsertFile =
            "INSERT INTO entry_files(entry_id, filename, stored_name, content_type, size) "
            "VALUES (?1, ?2, ?3, ?4, ?5);";
        for (const auto& up : uploads) {
            std::string safe_name = sanitize_filename(up.filename);
            std::string stored = make_stored_name(entry_id, idx, safe_name);
            std::string disk_path = file_disk_path(cfg, stored);
            if (!write_file_atomic(disk_path, up.data, err)) {
                return std::nullopt;
            }
            std::string ct = strip_nuls(up.content_type.empty() ? std::string_view("application/octet-stream") : std::string_view(up.content_type));
            if (sqlite3_prepare_v2(g.db, kInsertFile, -1, &st, nullptr) == SQLITE_OK) {
                sqlite3_bind_int64(st, 1, static_cast<sqlite3_int64>(entry_id));
                sqlite3_bind_text(st, 2, safe_name.c_str(), static_cast<int>(safe_name.size()), SQLITE_TRANSIENT);
                sqlite3_bind_text(st, 3, stored.c_str(), static_cast<int>(stored.size()), SQLITE_TRANSIENT);
                sqlite3_bind_text(st, 4, ct.c_str(), static_cast<int>(ct.size()), SQLITE_TRANSIENT);
                sqlite3_bind_int64(st, 5, static_cast<sqlite3_int64>(up.data.size()));
                sqlite3_step(st);
                sqlite3_finalize(st);
            }
            if (!names_joined.empty()) names_joined.push_back(' ');
            names_joined.append(safe_name);
            ++idx;
        }
        static constexpr const char* kUpdNames = "UPDATE entries SET filenames = ?1 WHERE id = ?2;";
        if (sqlite3_prepare_v2(g.db, kUpdNames, -1, &st, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, names_joined.c_str(), static_cast<int>(names_joined.size()), SQLITE_TRANSIENT);
            sqlite3_bind_int64(st, 2, static_cast<sqlite3_int64>(entry_id));
            sqlite3_step(st);
            sqlite3_finalize(st);
        }
    }

    return entry_id;
}

std::optional<bool> toggle_star(const StoreConfig& cfg, uint64_t id, std::string* err) {
    DbGuard g{open_db(cfg, err)};
    if (!g.db) return std::nullopt;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(g.db, "SELECT starred FROM entries WHERE id = ?1;", -1, &st, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_int64(st, 1, static_cast<sqlite3_int64>(id));
    if (sqlite3_step(st) != SQLITE_ROW) {
        sqlite3_finalize(st);
        return std::nullopt;
    }
    int cur = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);

    int next = cur ? 0 : 1;
    if (sqlite3_prepare_v2(g.db, "UPDATE entries SET starred = ?1, expires_at = NULL WHERE id = ?2;", -1, &st, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_int(st, 1, next);
    sqlite3_bind_int64(st, 2, static_cast<sqlite3_int64>(id));
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return std::nullopt;
    return next == 1;
}

bool delete_entry(const StoreConfig& cfg, uint64_t id, std::string* err) {
    DbGuard g{open_db(cfg, err)};
    if (!g.db) return false;
    if (exec_sql(g.db, "BEGIN IMMEDIATE;") != SQLITE_OK) {
        if (err) *err = sqlite3_errmsg(g.db);
        return false;
    }
    std::vector<std::string> stored_names;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(g.db, "SELECT stored_name FROM entry_files WHERE entry_id = ?1;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, static_cast<sqlite3_int64>(id));
        while (sqlite3_step(st) == SQLITE_ROW) {
            stored_names.push_back(col_text(st, 0));
        }
        sqlite3_finalize(st);
    }
    if (sqlite3_prepare_v2(g.db, "DELETE FROM entries WHERE id = ?1;", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, static_cast<sqlite3_int64>(id));
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
    exec_sql(g.db, "COMMIT;");
    exec_sql(g.db, "PRAGMA incremental_vacuum(32);");

    for (const auto& name : stored_names) {
        if (!name.empty()) {
            std::error_code ec;
            std::filesystem::remove(file_disk_path(cfg, name), ec);
        }
    }
    return true;
}

} // namespace pastebin
