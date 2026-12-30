#include "http_parse.hpp"
#include "render.hpp"
#include "store.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

namespace pastebin {

namespace {

constexpr uint64_t kDefaultMaxBytes = 50ULL * 1024ULL * 1024ULL;
constexpr uint64_t kDefaultPageLimit = 50;

std::optional<std::string> env_non_empty(const char* name) {
    const char* v = std::getenv(name);
    if (!v || v[0] == '\0') return std::nullopt;
    return std::string(v);
}

std::optional<uint64_t> parse_u64_strict(std::string_view raw) {
    std::string t = trim_ascii_ws(raw);
    if (t.empty()) return std::nullopt;
    uint64_t val = 0;
    for (unsigned char c : t) {
        if (c < '0' || c > '9') return std::nullopt;
        uint64_t d = static_cast<uint64_t>(c - '0');
        if (val > (UINT64_MAX - d) / 10) return std::nullopt;
        val = val * 10 + d;
    }
    return val;
}

std::string resolve_data_dir() {
    if (auto d = env_non_empty("PASTEBIN_DATA_DIR")) return *d;
    if (auto home = env_non_empty("HOME")) return path_join(*home, "appdata/pastebin");
    if (auto sf = env_non_empty("SCRIPT_FILENAME")) {
        std::filesystem::path p(*sf);
        auto parent = p.parent_path();
        if (!parent.empty()) return path_join(parent.string(), "pastebin_data");
        return path_join(".", "pastebin_data");
    }
    return "./pastebin_data";
}

uint64_t resolve_max_bytes() {
    if (auto raw = env_non_empty("PASTEBIN_MAX_BYTES")) {
        if (auto n = parse_u64_strict(*raw); n && *n > 0) return *n;
    }
    return kDefaultMaxBytes;
}

std::string resolve_script_name() {
    return env_non_empty("SCRIPT_NAME").value_or("/cgi-bin/pastebin.cgi");
}

std::string resolve_client_ip() {
    if (auto xff = env_non_empty("HTTP_X_FORWARDED_FOR")) {
        size_t comma = xff->find(',');
        std::string first = trim_ascii_ws(std::string_view(*xff).substr(0, comma));
        if (!first.empty()) return first;
    }
    return env_non_empty("REMOTE_ADDR").value_or("");
}

std::string resolve_host_label(const StoreConfig& cfg, std::string_view explicit_lbl, std::string_view ip) {
    std::string clean = trim_ascii_ws(explicit_lbl);
    if (!clean.empty()) return clean;
    for (const char* var : {"HTTP_TAILSCALE_NODE", "HTTP_TAILSCALE_USER_LOGIN", "HTTP_TAILSCALE_USER_NAME"}) {
        if (auto val = env_non_empty(var)) {
            std::string t = trim_ascii_ws(*val);
            if (!t.empty()) return t;
        }
    }
    if (auto lbl = lookup_host_label(cfg, ip)) return *lbl;
    return {};
}

std::optional<uint64_t> parse_content_length() {
    if (auto raw = env_non_empty("CONTENT_LENGTH")) {
        return parse_u64_strict(*raw);
    }
    return std::nullopt;
}

void write_all_stdout(const void* data, size_t len) {
    const auto* p = static_cast<const uint8_t*>(data);
    size_t off = 0;
    while (off < len) {
        ssize_t w = ::write(STDOUT_FILENO, p + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (w == 0) break;
        off += static_cast<size_t>(w);
    }
}

void write_str_stdout(std::string_view s) {
    write_all_stdout(s.data(), s.size());
}

std::optional<std::vector<uint8_t>> read_request_body(uint64_t max_bytes) {
    std::vector<uint8_t> buf;
    if (auto cl = parse_content_length()) {
        if (*cl > max_bytes) return std::nullopt;
        if (*cl == 0) return buf;
        buf.resize(static_cast<size_t>(*cl));
        size_t off = 0;
        while (off < buf.size()) {
            ssize_t got = ::read(STDIN_FILENO, buf.data() + off, buf.size() - off);
            if (got < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (got == 0) break;
            off += static_cast<size_t>(got);
        }
        buf.resize(off);
        return buf;
    }

    uint8_t chunk[16384];
    while (buf.size() <= max_bytes) {
        size_t want = std::min<size_t>(sizeof(chunk), static_cast<size_t>(max_bytes + 1 - buf.size()));
        ssize_t got = ::read(STDIN_FILENO, chunk, want);
        if (got < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (got == 0) break;
        buf.insert(buf.end(), chunk, chunk + got);
    }
    if (buf.size() > max_bytes) return std::nullopt;
    return buf;
}

void write_header(std::string& hdr, std::string_view name, std::string_view val) {
    hdr.append(name);
    hdr.append(": ");
    hdr.append(val);
    hdr.append("\r\n");
}

void send_html(std::string_view status, std::string_view body) {
    std::string hdr;
    hdr.reserve(256);
    write_header(hdr, "Status", status);
    write_header(hdr, "Content-Type", "text/html; charset=utf-8");
    write_header(hdr, "X-Content-Type-Options", "nosniff");
    write_header(hdr, "Cache-Control", "no-store");
    hdr.append("\r\n");
    write_str_stdout(hdr);
    write_str_stdout(body);
}

void send_text(std::string_view status, std::string_view body) {
    std::string hdr;
    hdr.reserve(256);
    write_header(hdr, "Status", status);
    write_header(hdr, "Content-Type", "text/plain; charset=utf-8");
    write_header(hdr, "X-Content-Type-Options", "nosniff");
    write_header(hdr, "Cache-Control", "no-store");
    hdr.append("\r\n");
    write_str_stdout(hdr);
    write_str_stdout(body);
}

void send_json(std::string_view status, std::string_view body) {
    std::string hdr;
    hdr.reserve(256);
    write_header(hdr, "Status", status);
    write_header(hdr, "Content-Type", "application/json; charset=utf-8");
    write_header(hdr, "X-Content-Type-Options", "nosniff");
    write_header(hdr, "Cache-Control", "no-store");
    hdr.append("\r\n");
    write_str_stdout(hdr);
    write_str_stdout(body);
}

void send_redirect(std::string_view location) {
    std::string hdr;
    hdr.reserve(256);
    write_header(hdr, "Status", "303 See Other");
    write_header(hdr, "Location", location);
    write_header(hdr, "Content-Type", "text/plain; charset=utf-8");
    write_header(hdr, "X-Content-Type-Options", "nosniff");
    hdr.append("\r\n");
    write_str_stdout(hdr);
}

void send_file(
    const std::vector<uint8_t>& bytes,
    std::string_view content_type,
    std::string_view filename,
    bool inline_ok
) {
    std::optional<std::string> inline_mime;
    if (inline_ok) inline_mime = safe_inline_mime(content_type, filename);
    std::string safe_ct = inline_mime.value_or("application/octet-stream");
    std::string disp = inline_mime ? "inline; filename=\"" : "attachment; filename=\"";
    disp.append(filename);
    disp.push_back('"');

    std::string hdr;
    hdr.reserve(512);
    write_header(hdr, "Status", "200 OK");
    write_header(hdr, "Content-Type", safe_ct);
    write_header(hdr, "Content-Disposition", disp);
    write_header(hdr, "Content-Length", std::to_string(bytes.size()));
    write_header(hdr, "X-Content-Type-Options", "nosniff");
    hdr.append("\r\n");
    write_str_stdout(hdr);
    write_all_stdout(bytes.data(), bytes.size());
}

bool render_front(
    const StoreConfig& cfg,
    std::string_view script_name,
    std::string_view query,
    std::string_view filter,
    uint64_t limit,
    uint64_t only_id,
    std::string_view notice,
    std::string* err
) {
    uint64_t capped_limit = (limit == 0) ? kDefaultPageLimit : limit;
    auto res = query_entries(cfg, query, filter, capped_limit, only_id, err);
    if (!res) return false;
    auto counts = get_counts(cfg, err);
    if (!counts) return false;
    std::string html = render_page(
        script_name, res->entries, *counts, query, filter,
        res->total, capped_limit, only_id, notice
    );
    send_html("200 OK", html);
    return true;
}

bool serve_file_by_id(
    const StoreConfig& cfg,
    std::string_view script_name,
    uint64_t file_id,
    bool inline_ok,
    bool preview_ok,
    std::string* err
) {
    auto fm = find_file(cfg, file_id, err);
    if (!fm) {
        if (err && !err->empty()) return false;
        send_text("404 Not Found", "file not found\n");
        return true;
    }
    auto data = read_file_bytes(file_disk_path(cfg, fm->stored_name));
    if (!data) {
        send_text("404 Not Found", "file missing on disk\n");
        return true;
    }
    if (preview_ok) {
        std::string pk = file_preview_kind(fm->content_type, fm->filename);
        if (!pk.empty()) {
            constexpr size_t kMaxPrev = 2 * 1024 * 1024;
            bool truncated = data->size() > kMaxPrev;
            size_t slice_len = std::min(data->size(), kMaxPrev);
            std::string_view text(reinterpret_cast<const char*>(data->data()), slice_len);
            std::string html = render_file_preview_page(script_name, *fm, pk, text, truncated);
            send_html("200 OK", html);
            return true;
        }
    }
    send_file(*data, fm->content_type, sanitize_filename(fm->filename), inline_ok);
    return true;
}

bool handle_raw_or_view(
    const StoreConfig& cfg,
    uint64_t id,
    bool inline_ok,
    std::string* err
) {
    auto e = find_entry(cfg, id, err);
    if (!e) {
        if (err && !err->empty()) return false;
        send_text("404 Not Found", "not found\n");
        return true;
    }
    if (e->kind == "file" && !e->files.empty()) {
        const auto& fm = e->files.front();
        auto data = read_file_bytes(file_disk_path(cfg, fm.stored_name));
        if (!data) {
            send_text("404 Not Found", "file missing\n");
            return true;
        }
        send_file(*data, fm.content_type, sanitize_filename(fm.filename), inline_ok);
    } else {
        send_text("200 OK", e->text);
    }
    return true;
}

bool handle_post(
    const StoreConfig& cfg,
    std::string_view script_name,
    const std::vector<FormField>& qfields,
    uint64_t max_bytes,
    std::string* err
) {
    std::string content_type = env_non_empty("CONTENT_TYPE").value_or("");
    std::string from_ip = resolve_client_ip();
    std::string action = field_get_or(qfields, "action", "post");
    std::string fmt = field_get_or(qfields, "format", "");
    std::string accept = ascii_lower(env_non_empty("HTTP_ACCEPT").value_or(""));
    bool plain_resp = (fmt == "text") || accept.contains("text/plain");
    bool json_resp = (fmt == "json");

    auto body_opt = read_request_body(max_bytes);
    if (!body_opt) {
        uint64_t mb = max_bytes / (1024 * 1024);
        if (plain_resp) {
            send_text("413 Payload Too Large", "upload exceeds limit (" + std::to_string(mb) + " MB)\n");
            return true;
        }
        return render_front(
            cfg, script_name, "", "all", kDefaultPageLimit, 0,
            "Upload exceeds maximum size (" + std::to_string(mb) + " MB).", err
        );
    }

    std::vector<FormField> form_fields;
    std::vector<UploadFile> uploads;
    if (auto boundary = extract_boundary(content_type)) {
        auto mp = parse_multipart(*body_opt, *boundary);
        form_fields = std::move(mp.fields);
        for (auto& f : mp.files) {
            if (!f.filename.empty()) uploads.push_back(std::move(f));
        }
    } else {
        std::string_view body_str(reinterpret_cast<const char*>(body_opt->data()), body_opt->size());
        form_fields = parse_urlencoded(body_str);
    }

    if (action == "delete") {
        std::string id_raw = field_get_or(form_fields, "id", field_get_or(qfields, "id", ""));
        if (auto id = parse_u64_strict(id_raw)) {
            if (!delete_entry(cfg, *id, err)) return false;
        }
        if (json_resp) send_json("200 OK", "{\"ok\":true}");
        else if (plain_resp) send_text("200 OK", "ok\n");
        else send_redirect(script_name);
        return true;
    }

    if (action == "star") {
        std::string id_raw = field_get_or(form_fields, "id", field_get_or(qfields, "id", ""));
        std::optional<bool> starred_opt;
        if (auto id = parse_u64_strict(id_raw)) {
            starred_opt = toggle_star(cfg, *id, err);
        }
        if (json_resp) {
            if (starred_opt) send_json("200 OK", *starred_opt ? "{\"starred\":true}" : "{\"starred\":false}");
            else send_json("404 Not Found", "{\"error\":\"not found\"}");
        } else if (plain_resp) {
            if (starred_opt) send_text("200 OK", *starred_opt ? "starred\n" : "unstarred\n");
            else send_text("404 Not Found", "not found\n");
        } else {
            send_redirect(script_name);
        }
        return true;
    }

    std::string text = field_get_or(form_fields, "text", "");
    std::string explicit_host = field_get_or(form_fields, "host", "");
    std::string host_label = resolve_host_label(cfg, explicit_host, from_ip);
    auto created = create_entry(cfg, text, uploads, host_label, from_ip, err);
    if (!created && err && !err->empty()) return false;

    if (plain_resp) {
        if (created) send_text("201 Created", std::to_string(*created) + "\n");
        else send_text("400 Bad Request", "empty entry\n");
    } else if (json_resp) {
        if (created) send_json("201 Created", "{\"id\":" + std::to_string(*created) + "}");
        else send_json("400 Bad Request", "{\"error\":\"empty\"}");
    } else {
        send_redirect(script_name);
    }
    return true;
}

bool is_help_path(std::string_view path_info) {
    while (!path_info.empty() && path_info.front() == '/') path_info.remove_prefix(1);
    while (!path_info.empty() && path_info.back() == '/') path_info.remove_suffix(1);
    return path_info == "help";
}

bool handle_cgi(std::string* err) {
    StoreConfig cfg{resolve_data_dir()};
    std::string script_name = resolve_script_name();
    std::string method = ascii_lower(env_non_empty("REQUEST_METHOD").value_or("GET"));
    std::string qs = env_non_empty("QUERY_STRING").value_or("");
    auto qfields = parse_urlencoded(qs);

    if (method == "post") {
        return handle_post(cfg, script_name, qfields, resolve_max_bytes(), err);
    }

    if (field_get(qfields, "help").has_value() ||
        is_help_path(env_non_empty("PATH_INFO").value_or(""))) {
        send_html("200 OK", render_help_page(script_name));
        return true;
    }

    if (auto fid_raw = field_get(qfields, "file")) {
        if (auto fid = parse_u64_strict(*fid_raw)) {
            bool inline_ok = field_get_or(qfields, "inline", "0") == "1";
            bool preview_ok = field_get_or(qfields, "preview", "0") == "1";
            return serve_file_by_id(cfg, script_name, *fid, inline_ok, preview_ok, err);
        }
    }

    if (auto raw_id = field_get(qfields, "raw")) {
        if (auto id = parse_u64_strict(*raw_id)) {
            return handle_raw_or_view(cfg, *id, false, err);
        }
    }

    if (auto view_id = field_get(qfields, "view")) {
        if (auto id = parse_u64_strict(*view_id)) {
            return handle_raw_or_view(cfg, *id, true, err);
        }
    }

    uint64_t only_id = 0;
    if (auto id_raw = field_get(qfields, "id")) {
        only_id = parse_u64_strict(*id_raw).value_or(0);
    }
    std::string query = field_get_or(qfields, "q", "");
    std::string filter = field_get_or(qfields, "f", "all");
    uint64_t limit = kDefaultPageLimit;
    if (auto l_raw = field_get(qfields, "limit")) {
        limit = parse_u64_strict(*l_raw).value_or(kDefaultPageLimit);
    }

    if (field_get_or(qfields, "format", "") == "json") {
        auto res = query_entries(cfg, query, filter, limit, only_id, err);
        if (!res) return false;
        send_json("200 OK", json_encode_query_result(*res));
        return true;
    }

    return render_front(cfg, script_name, query, filter, limit, only_id, "", err);
}

} // namespace

} // namespace pastebin

int main() {
    std::string err;
    if (!pastebin::handle_cgi(&err)) {
        std::cerr << "pastebin error: " << err << "\n";
        pastebin::send_text("500 Internal Server Error", "storage error\n");
        return 1;
    }
    return 0;
}
