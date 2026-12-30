#include "http_parse.hpp"
#include "render.hpp"
#include "store.hpp"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace pastebin;

static std::vector<uint8_t> to_bytes(std::string_view s) {
    return std::vector<uint8_t>(reinterpret_cast<const uint8_t*>(s.data()),
                                reinterpret_cast<const uint8_t*>(s.data()) + s.size());
}

static std::string from_bytes(const std::vector<uint8_t>& v) {
    return std::string(reinterpret_cast<const char*>(v.data()), v.size());
}

static void test_percent_decode_and_urlencoded() {
    assert(percent_decode("hello+world%21") == "hello world!");
    assert(percent_decode("https%3A%2F%2Fexample.com%2Fa%3Fb%3D1") == "https://example.com/a?b=1");
    auto fs = parse_urlencoded("q=foo+bar&limit=25&empty=");
    assert(field_get_or(fs, "q", "") == "foo bar");
    assert(field_get_or(fs, "limit", "") == "25");
    assert(field_get_or(fs, "missing", "x") == "x");
}

static void test_multipart_multiple_files_and_text() {
    std::string ct = "multipart/form-data; boundary=----WebKitFormBoundaryABC";
    auto b = extract_boundary(ct).value_or("");
    assert(b == "----WebKitFormBoundaryABC");

    std::string body =
        "------WebKitFormBoundaryABC\r\n"
        "Content-Disposition: form-data; name=\"text\"\r\n\r\n"
        "two screenshots\r\n"
        "------WebKitFormBoundaryABC\r\n"
        "Content-Disposition: form-data; name=\"file\"; filename=\"a.txt\"\r\n"
        "Content-Type: text/plain\r\n\r\n"
        "alpha\r\n"
        "------WebKitFormBoundaryABC\r\n"
        "Content-Disposition: form-data; name=\"file\"; filename=\"dir/b.txt\"\r\n"
        "Content-Type: text/plain\r\n\r\n"
        "beta\r\n"
        "------WebKitFormBoundaryABC--\r\n";

    auto mp = parse_multipart(to_bytes(body), b);
    assert(field_get_or(mp.fields, "text", "") == "two screenshots");
    assert(mp.files.size() == 2);
    assert(mp.files[0].filename == "a.txt");
    assert(mp.files[1].filename == "dir/b.txt");
    assert(from_bytes(mp.files[0].data) == "alpha");
    assert(from_bytes(mp.files[1].data) == "beta");
}

static void test_sanitize_filename_and_classify_urls() {
    assert(sanitize_filename("../../etc/passwd") == "passwd");
    assert(sanitize_filename("C:\\Users\\a\\report (1).pdf") == "report _1_.pdf");
    assert(sanitize_filename("...hidden") == "hidden");
    assert(sanitize_filename("") == "file.bin");

    assert(is_single_link("https://example.com/path?a=1"));
    assert(is_single_link("  http://100.64.0.5:8080  "));
    assert(!is_single_link("check https://example.com"));
    assert(!is_single_link("javascript:alert(1)"));
    assert(is_safe_inline_image("image/png", "x.bin"));
    assert(!is_safe_inline_image("image/svg+xml", "x.svg"));
    assert(file_preview_kind("text/markdown", "readme.md") == "md");
    assert(file_preview_kind("application/octet-stream", "spec.markdown") == "md");
    assert(file_preview_kind("text/csv", "data.csv") == "csv");
    assert(file_preview_kind("text/plain", "rows.tsv") == "tsv");
    assert(file_preview_kind("application/json", "cfg.json") == "json");
    assert(file_preview_kind("text/plain", "main.cpp") == "code");
    assert(file_preview_kind("text/plain", "main.blood") == "code");
    assert(file_preview_kind("application/octet-stream", "archive.tar.gz").empty());
    assert(safe_inline_mime("application/pdf", "doc.pdf").value_or("") == "application/pdf");
    assert(safe_inline_mime("audio/mpeg", "clip.mp3").value_or("") == "audio/mpeg");
    assert(safe_inline_mime("video/mp4", "vid.mp4").value_or("") == "video/mp4");
    assert(!safe_inline_mime("text/html", "evil.html").has_value());
    assert(!safe_inline_mime("image/svg+xml", "evil.svg").has_value());
}

static void test_html_escape_linkify_and_count_lines() {
    assert(html_escape("<a href=\"x\">'&</a>") == "&lt;a href=&quot;x&quot;&gt;&#39;&amp;&lt;/a&gt;");
    std::string out;
    render_linkified_into(out, "see https://example.com/a?b=1&c=2.");
    assert(out.find("<a class=\"lnk\" href=\"https://example.com/a?b=1&amp;c=2\"") != std::string::npos);
    assert(out.size() >= 5 && out.substr(out.size() - 5) == "</a>.");
    assert(count_lines("") == 0);
    assert(count_lines("one") == 1);
    assert(count_lines("a\nb\nc") == 3);
}

static void test_format_bytes() {
    assert(format_bytes(512) == "512 B");
    assert(format_bytes(1024) == "1 KB");
    assert(format_bytes(1536) == "1.5 KB");
    assert(format_bytes(1024ULL * 1024ULL * 2) == "2 MB");
}

static std::string make_temp_dir(const char* prefix) {
    std::string tmpl = std::string("/tmp/") + prefix + "XXXXXX";
    char* res = ::mkdtemp(tmpl.data());
    assert(res != nullptr);
    return std::string(res);
}

static void test_sqlite_fts5_crud_star_multifile() {
    std::string td = make_temp_dir("pb_cpp_test_");
    StoreConfig cfg{td};

    auto id1 = create_entry(cfg, "first deploy message for tailnet", {}, "macbook", "100.64.0.1");
    auto id2 = create_entry(cfg, "https://tailscale.com/kb", {}, "phone", "100.64.0.2");

    std::vector<UploadFile> files{
        {"file", "../notes.txt", "text/plain", to_bytes("hello alpha")},
        {"file", "shot.png", "image/png", to_bytes("fake-png")},
    };
    auto id3 = create_entry(cfg, "attached docs", files, "devbox", "100.64.0.3");

    assert(id1 && *id1 > 0);
    assert(id2 && *id2 > *id1);
    assert(id3 && *id3 > *id2);

    auto all = query_entries(cfg, "", "all", 50, 0);
    assert(all && all->total == 3);
    assert(all->entries[0].id == *id3);
    assert(all->entries[0].files.size() == 2);
    assert(all->entries[0].files[0].filename == "notes.txt");
    assert(all->entries[1].id == *id2);
    assert(all->entries[1].kind == "link");
    assert(all->entries[2].id == *id1);
    assert(all->entries[2].host_label == "macbook");

    // FTS5 prefix search
    auto fts = query_entries(cfg, "depl tail", "all", 50, 0);
    assert(fts && fts->total == 1);
    assert(fts->entries[0].id == *id1);

    // Search by filename in FTS5
    auto by_file = query_entries(cfg, "notes", "all", 50, 0);
    assert(by_file && by_file->total == 1);
    assert(by_file->entries[0].id == *id3);

    // Exact #id search
    auto by_id = query_entries(cfg, "#" + std::to_string(*id2), "all", 50, 0);
    assert(by_id && by_id->total == 1);
    assert(by_id->entries[0].id == *id2);

    // Filter chips + counts
    auto counts = get_counts(cfg);
    assert(counts && counts->all == 3);
    assert(counts->text == 1);
    assert(counts->link == 1);
    assert(counts->file == 1);
    assert(counts->starred == 0);

    // Star toggle
    auto st = toggle_star(cfg, *id1);
    assert(st && *st);
    auto starred = query_entries(cfg, "", "starred", 50, 0);
    assert(starred && starred->total == 1);
    assert(starred->entries[0].id == *id1);

    // Delete removes entry and cleans up files
    std::string stored_first = all->entries[0].files[0].stored_name;
    assert(std::filesystem::exists(file_disk_path(cfg, stored_first)));
    assert(delete_entry(cfg, *id3));
    assert(!std::filesystem::exists(file_disk_path(cfg, stored_first)));
    auto after = query_entries(cfg, "", "all", 50, 0);
    assert(after && after->total == 2);

    // JSON encoding smoke check
    std::string json = json_encode_query_result(*after);
    assert(json.contains("\"total\":2"));
    assert(json.contains("\"starred\":true"));

    std::filesystem::remove_all(td);
}

static void test_hosts_file_lookup() {
    std::string td = make_temp_dir("pb_cpp_hosts_");
    StoreConfig cfg{td};
    assert(ensure_dirs(cfg));
    assert(write_file_atomic(
        hosts_path(cfg),
        to_bytes("# tailnet devices\n100.64.0.10 macbook\n100.64.0.20   ipad\n")
    ));
    assert(lookup_host_label(cfg, "100.64.0.10").value_or("") == "macbook");
    assert(lookup_host_label(cfg, "100.64.0.20").value_or("") == "ipad");
    assert(!lookup_host_label(cfg, "100.64.0.99").has_value());
    std::filesystem::remove_all(td);
}

static void test_help_page() {
    std::string html = render_help_page("/pastebin/");
    assert(html.find("<!DOCTYPE html>") == 0);
    assert(html.contains("pincast"));
    assert(html.contains("bloop"));
    assert(html.contains("/pastebin/id/"));
    assert(html.contains("?format=json"));
    assert(html.contains("href=\"/pastebin/\""));

    std::string html_cgi = render_help_page("/cgi-bin/pastebin.cgi");
    assert(html_cgi.contains("/cgi-bin/pastebin.cgi?id="));
}

int main() {
    test_percent_decode_and_urlencoded();
    test_multipart_multiple_files_and_text();
    test_sanitize_filename_and_classify_urls();
    test_html_escape_linkify_and_count_lines();
    test_format_bytes();
    test_sqlite_fts5_crud_star_multifile();
    test_hosts_file_lookup();
    test_help_page();
    std::cout << "All 8 pastebin tests passed!\n";
    return 0;
}
