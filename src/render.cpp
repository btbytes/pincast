#include "render.hpp"

namespace pastebin {

namespace {

bool ends_with_sv(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

bool is_url_stop(unsigned char b) {
    return b == ' ' || b == '\t' || b == '\r' || b == '\n' ||
           b == '<' || b == '>' || b == '"' || b == '\'';
}

bool is_url_trailing_punct(unsigned char b) {
    return b == '.' || b == ',' || b == ';' || b == ':' ||
           b == '!' || b == '?' || b == ')' || b == ']';
}

bool starts_http_at(std::string_view s, size_t i) {
    const size_t n = s.size();
    if (i + 7 <= n) {
        uint8_t h0 = ascii_lower_byte(static_cast<uint8_t>(s[i]));
        uint8_t h1 = ascii_lower_byte(static_cast<uint8_t>(s[i + 1]));
        uint8_t h2 = ascii_lower_byte(static_cast<uint8_t>(s[i + 2]));
        uint8_t h3 = ascii_lower_byte(static_cast<uint8_t>(s[i + 3]));
        if (h0 == 'h' && h1 == 't' && h2 == 't' && h3 == 'p') {
            if (s[i + 4] == ':' && s[i + 5] == '/' && s[i + 6] == '/') return true;
            if (i + 8 <= n &&
                ascii_lower_byte(static_cast<uint8_t>(s[i + 4])) == 's' &&
                s[i + 5] == ':' && s[i + 6] == '/' && s[i + 7] == '/') {
                return true;
            }
        }
    }
    return false;
}

struct FilterChip {
    const char* name;
    const char* label;
    uint64_t count;
};

void push_filter_chip(
    std::string& out,
    std::string_view esc_script,
    std::string_view active_filter,
    std::string_view query,
    const FilterChip& chip
) {
    bool is_active = (active_filter == chip.name) ||
                     (active_filter.empty() && std::string_view(chip.name) == "all");
    out.append("<a class=\"chip");
    if (is_active) out.append(" on");
    out.append("\" href=\"");
    out.append(esc_script);
    out.append("?f=");
    out.append(chip.name);
    if (!query.empty()) {
        out.append("&amp;q=");
        out.append(percent_encode_component(query));
    }
    out.append("\">");
    out.append(chip.label);
    out.append(" <span class=\"cn\">");
    out.append(std::to_string(chip.count));
    out.append("</span></a>");
}

void push_entry_html(
    std::string& out,
    std::string_view script_name,
    const Entry& e,
    bool single_view
) {
    std::string esc_script = html_escape(script_name);
    uint64_t line_count = count_lines(e.text);
    bool is_long = !single_view && e.kind != "link" && (line_count > 15 || e.text.size() > 1200);
    std::string_view display_host = !e.host_label.empty() ? std::string_view(e.host_label) : std::string_view(e.from_ip);

    out.append("<article class=\"e");
    if (e.starred) out.append(" st");
    out.append("\" data-id=\"");
    out.append(std::to_string(e.id));
    out.append("\" data-kind=\"");
    html_escape_into(out, e.kind);
    out.append("\">");

    // Compact metadata bar
    out.append("<div class=\"m\">");
    out.append("<a class=\"id\" href=\"");
    out.append(esc_script);
    out.append(ends_with_sv(esc_script, "/") ? "id/" : "?id=");
    out.append(std::to_string(e.id));
    out.append("\" title=\"Permalink\">#");
    out.append(std::to_string(e.id));
    out.append("</a>");
    out.append("<a class=\"ts\" href=\"");
    out.append(esc_script);
    out.append(ends_with_sv(esc_script, "/") ? "id/" : "?id=");
    out.append(std::to_string(e.id));
    out.append("\" title=\"Permalink\">");
    html_escape_into(out, e.created_str);
    out.append("</a>");
    if (!display_host.empty()) {
        out.append("<span class=\"ip\"");
        if (!e.from_ip.empty() && e.from_ip != display_host) {
            out.append(" title=\"");
            html_escape_into(out, e.from_ip);
            out.push_back('"');
        }
        out.push_back('>');
        html_escape_into(out, display_host);
        out.append("</span>");
    }
    out.append("<span class=\"k k-");
    html_escape_into(out, e.kind);
    out.append("\">");
    html_escape_into(out, e.kind);
    out.append("</span>");
    if (e.files.size() > 1) {
        out.append("<span class=\"fc\">");
        out.append(std::to_string(e.files.size()));
        out.append("f</span>");
    }

    out.append("<span class=\"acts\">");
    // Star toggle (never auto-expires, does not pin)
    out.append("<form class=\"df sf2\" method=\"post\" action=\"");
    out.append(esc_script);
    out.append("?action=star\"><input type=\"hidden\" name=\"id\" value=\"");
    out.append(std::to_string(e.id));
    out.append("\"><button type=\"submit\" class=\"b star");
    if (e.starred) out.append(" on");
    out.append("\" data-id=\"");
    out.append(std::to_string(e.id));
    out.append("\" title=\"Star\">");
    out.append(e.starred ? "&#9733;" : "&#9734;");
    out.append("</button></form>");

    // Small QR button
    out.append("<button type=\"button\" class=\"b qr\" data-id=\"");
    out.append(std::to_string(e.id));
    if (e.kind == "link") {
        out.append("\" data-url=\"");
        html_escape_into(out, e.text);
    }
    out.append("\" title=\"QR code\">QR</button>");

    if (e.kind != "file" || !e.text.empty()) {
        out.append("<button type=\"button\" class=\"b cp\" data-id=\"");
        out.append(std::to_string(e.id));
        out.append("\">Copy</button>");
    }
    if (e.kind != "file") {
        out.append("<a class=\"b\" href=\"");
        out.append(esc_script);
        out.append("?raw=");
        out.append(std::to_string(e.id));
        out.append("\">Raw</a>");
    }
    out.append("<form class=\"df\" method=\"post\" action=\"");
    out.append(esc_script);
    out.append("?action=delete\" onsubmit=\"return confirm('Delete #");
    out.append(std::to_string(e.id));
    out.append("?')\"><input type=\"hidden\" name=\"id\" value=\"");
    out.append(std::to_string(e.id));
    out.append("\"><button type=\"submit\" class=\"b del\" title=\"Delete\">Del</button></form>");
    out.append("</span></div>");

    // Entry body
    if (e.kind == "link") {
        out.append("<div class=\"body link-body\" id=\"t-");
        out.append(std::to_string(e.id));
        out.append("\"><a class=\"lnk\" href=\"");
        html_escape_into(out, e.text);
        out.append("\" target=\"_blank\" rel=\"noopener noreferrer\">");
        html_escape_into(out, e.text);
        out.append("</a></div>");
    } else if (e.kind == "file") {
        out.append("<div class=\"body file-body\">");
        out.append("<div class=\"flist\">");
        for (const auto& f : e.files) {
            std::string pk = file_preview_kind(f.content_type, f.filename);
            out.append("<div class=\"fitem\"><a class=\"fn\" href=\"");
            out.append(esc_script);
            out.append("?file=");
            out.append(std::to_string(f.id));
            out.append("\">");
            html_escape_into(out, f.filename);
            out.append("</a> <span class=\"sz\">(");
            html_escape_into(out, format_bytes(f.size));
            out.append(")</span>");
            if (!pk.empty()) {
                out.append(" <a class=\"fv\" href=\"");
                out.append(esc_script);
                out.append("?file=");
                out.append(std::to_string(f.id));
                out.append("&amp;preview=1\">");
                if (pk == "md") out.append("MD");
                else if (pk == "csv" || pk == "tsv") out.append("Table");
                else if (pk == "json") out.append("JSON");
                else out.append("View");
                out.append("</a>");
            } else if (is_pdf_file(f.content_type, f.filename)) {
                out.append(" <a class=\"fv\" href=\"");
                out.append(esc_script);
                out.append("?file=");
                out.append(std::to_string(f.id));
                out.append("&amp;inline=1\" target=\"_blank\" rel=\"noopener noreferrer\">Open</a>");
            }
            out.append("</div>");
        }
        out.append("</div>");

        bool has_img = false;
        for (const auto& f : e.files) {
            if (is_safe_inline_image(f.content_type, f.filename)) {
                has_img = true;
                break;
            }
        }
        if (has_img) {
            out.append("<div class=\"img-grid\">");
            for (const auto& f : e.files) {
                if (is_safe_inline_image(f.content_type, f.filename)) {
                    out.append("<a class=\"img-a\" href=\"");
                    out.append(esc_script);
                    out.append("?file=");
                    out.append(std::to_string(f.id));
                    out.append("&amp;inline=1\" target=\"_blank\" rel=\"noopener noreferrer\"><img loading=\"lazy\" src=\"");
                    out.append(esc_script);
                    out.append("?file=");
                    out.append(std::to_string(f.id));
                    out.append("&amp;inline=1\" alt=\"");
                    html_escape_into(out, f.filename);
                    out.append("\"></a>");
                }
            }
            out.append("</div>");
        }
        for (const auto& f : e.files) {
            if (is_audio_file(f.content_type, f.filename)) {
                out.append("<div class=\"media-w\"><audio controls preload=\"none\" src=\"");
                out.append(esc_script);
                out.append("?file=");
                out.append(std::to_string(f.id));
                out.append("&amp;inline=1\"></audio></div>");
            } else if (is_video_file(f.content_type, f.filename)) {
                out.append("<div class=\"media-w\"><video controls preload=\"metadata\" src=\"");
                out.append(esc_script);
                out.append("?file=");
                out.append(std::to_string(f.id));
                out.append("&amp;inline=1\"></video></div>");
            }
        }
        if (!e.text.empty()) {
            out.append("<div class=\"tw");
            if (is_long) out.append(" collapsed");
            out.append("\"><pre class=\"txt hl note\" id=\"t-");
            out.append(std::to_string(e.id));
            out.append("\">");
            render_linkified_into(out, e.text);
            out.append("</pre>");
            if (is_long) {
                out.append("<button type=\"button\" class=\"exp\" data-lines=\"");
                out.append(std::to_string(line_count));
                out.append("\">Expand (");
                out.append(std::to_string(line_count));
                out.append(" lines)</button>");
            }
            out.append("</div>");
        }
        out.append("</div>");
    } else {
        out.append("<div class=\"body tw");
        if (is_long) out.append(" collapsed");
        out.append("\"><pre class=\"txt hl\" id=\"t-");
        out.append(std::to_string(e.id));
        out.append("\">");
        render_linkified_into(out, e.text);
        out.append("</pre>");
        if (is_long) {
            out.append("<button type=\"button\" class=\"exp\" data-lines=\"");
            out.append(std::to_string(line_count));
            out.append("\">Expand (");
            out.append(std::to_string(line_count));
            out.append(" lines)</button>");
        }
        out.append("</div>");
    }

    out.append("</article>");
}

} // namespace

void html_escape_into(std::string& out, std::string_view s) {
    for (unsigned char b : s) {
        switch (b) {
            case '&':  out.append("&amp;"); break;
            case '<':  out.append("&lt;"); break;
            case '>':  out.append("&gt;"); break;
            case '"':  out.append("&quot;"); break;
            case '\'': out.append("&#39;"); break;
            default:   out.push_back(static_cast<char>(b)); break;
        }
    }
}

std::string html_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    html_escape_into(out, s);
    return out;
}

std::string format_bytes(uint64_t size) {
    if (size < 1024) {
        return std::to_string(size) + " B";
    }
    auto fmt_unit = [&](uint64_t div, const char* unit) {
        uint64_t x10 = (size * 10) / div;
        uint64_t whole = x10 / 10;
        uint64_t frac = x10 % 10;
        if (frac == 0) return std::to_string(whole) + " " + unit;
        return std::to_string(whole) + "." + std::to_string(frac) + " " + unit;
    };
    if (size < 1024ULL * 1024ULL) return fmt_unit(1024ULL, "KB");
    if (size < 1024ULL * 1024ULL * 1024ULL) return fmt_unit(1024ULL * 1024ULL, "MB");
    return fmt_unit(1024ULL * 1024ULL * 1024ULL, "GB");
}

uint64_t count_lines(std::string_view s) {
    if (s.empty()) return 0;
    uint64_t lines = 1;
    for (char c : s) {
        if (c == '\n') ++lines;
    }
    return lines;
}

void render_linkified_into(std::string& out, std::string_view s) {
    const size_t n = s.size();
    size_t i = 0;
    while (i < n) {
        if (starts_http_at(s, i)) {
            size_t end = i;
            while (end < n && !is_url_stop(static_cast<unsigned char>(s[end]))) ++end;
            while (end > i + 8 && is_url_trailing_punct(static_cast<unsigned char>(s[end - 1]))) --end;
            std::string_view url = s.substr(i, end - i);
            out.append("<a class=\"lnk\" href=\"");
            html_escape_into(out, url);
            out.append("\" target=\"_blank\" rel=\"noopener noreferrer\">");
            html_escape_into(out, url);
            out.append("</a>");
            i = end;
        } else {
            unsigned char b = static_cast<unsigned char>(s[i]);
            switch (b) {
                case '&':  out.append("&amp;"); break;
                case '<':  out.append("&lt;"); break;
                case '>':  out.append("&gt;"); break;
                case '"':  out.append("&quot;"); break;
                case '\'': out.append("&#39;"); break;
                default:   out.push_back(static_cast<char>(b)); break;
            }
            ++i;
        }
    }
}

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
) {
    std::string esc_script = html_escape(script_name);
    std::string out;
    out.reserve(16384);

    out.append(R"pb(<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>)pb");
    if (single_id > 0) {
        out.append("pb #");
        out.append(std::to_string(single_id));
    } else {
        out.append("pb");
    }
    out.append(R"pb(</title><script>(function(){try{var d=document.documentElement,t=localStorage.getItem('pb_theme'),f=localStorage.getItem('pb_fs');if(t==='dark'||t==='light')d.setAttribute('data-theme',t);if(f)d.style.setProperty('--fs',Math.min(24,Math.max(12,parseInt(f,10)||15))+'px')}catch(_){}})();</script><style>)pb");
    out.append(R"pb(:root{--fs:15px;--bg:#fff;--fg:#111;--mut:#57606a;--bd:#d0d7de;--card:#f6f8fa;--acc:#0969da;--del:#cf222e;--star:#bf8700;--chip:#eaeef2;--kw:#cf222e;--str:#0a3069;--num:#0550ae;--cmt:#6e7781;--fn:#8250df;--add:#116329;--addbg:#dafbe1;--rem:#82071e;--rembg:#ffebe9})pb");
    out.append(R"pb(@media(prefers-color-scheme:dark){:root:not([data-theme=light]){--bg:#0d1117;--fg:#e6edf3;--mut:#8b949e;--bd:#30363d;--card:#161b22;--acc:#58a6ff;--del:#f85149;--star:#e3b341;--chip:#21262d;--kw:#ff7b72;--str:#a5d6ff;--num:#79c0ff;--cmt:#8b949e;--fn:#d2a8ff;--add:#3fb950;--addbg:#0f2a18;--rem:#f85149;--rembg:#331517}})pb");
    out.append(R"pb(:root[data-theme=dark]{--bg:#0d1117;--fg:#e6edf3;--mut:#8b949e;--bd:#30363d;--card:#161b22;--acc:#58a6ff;--del:#f85149;--star:#e3b341;--chip:#21262d;--kw:#ff7b72;--str:#a5d6ff;--num:#79c0ff;--cmt:#8b949e;--fn:#d2a8ff;--add:#3fb950;--addbg:#0f2a18;--rem:#f85149;--rembg:#331517})pb");
    out.append(R"pb(*{box-sizing:border-box}html,body{margin:0;padding:0;background:var(--bg);color:var(--fg);font:var(--fs)/1.4 system-ui,-apple-system,sans-serif})pb");
    out.append(R"pb(header{position:sticky;top:0;z-index:10;background:var(--bg);border-bottom:1px solid var(--bd);padding:5px 6px})pb");
    out.append(R"pb(.hrow{display:flex;gap:5px;align-items:center;max-width:1040px;margin:0 auto})pb");
    out.append(R"pb(.brand{font:700 15px/1 ui-monospace,monospace;text-decoration:none;color:var(--fg);padding:6px 8px;background:var(--chip);border-radius:4px;flex-shrink:0})pb");
    out.append(R"pb(.sf{display:flex;flex:1;gap:4px;margin:0;min-width:0})pb");
    out.append(R"pb(.sf input{flex:1;min-width:0;border:1px solid var(--bd);border-radius:4px;padding:5px 8px;background:var(--card);color:var(--fg);font-size:max(14px,calc(var(--fs) - 1px))})pb");
    out.append(R"pb(.tctl{display:inline-flex;gap:2px;align-items:center;flex-shrink:0})pb");
    out.append(R"pb(.tbtn{border:1px solid var(--bd);border-radius:4px;background:var(--chip);color:var(--fg);padding:4px 6px;font:600 12px/1.1 system-ui,sans-serif;cursor:pointer;min-width:26px;text-align:center})pb");
    out.append(R"pb(.tbtn:hover{border-color:var(--acc)})pb");
    out.append(R"pb(.chips{display:flex;gap:4px;flex-wrap:nowrap;overflow-x:auto;max-width:1040px;margin:4px auto 0;padding-bottom:1px;scrollbar-width:none})pb");
    out.append(R"pb(.chips::-webkit-scrollbar{display:none})pb");
    out.append(R"pb(.chip{font-size:12px;padding:2px 8px;border-radius:10px;border:1px solid var(--bd);background:var(--card);color:var(--fg);text-decoration:none;white-space:nowrap;flex-shrink:0})pb");
    out.append(R"pb(.chip.on{background:var(--acc);border-color:var(--acc);color:#fff;font-weight:600})pb");
    out.append(R"pb(.cn{opacity:.75;font-variant-numeric:tabular-nums})pb");
    out.append(R"pb(main{max-width:1040px;margin:0 auto;padding:6px})pb");
    out.append(R"pb(.compose{border:1px solid var(--bd);border-radius:5px;padding:6px;background:var(--card);margin-bottom:7px;transition:border-color .12s,background .12s})pb");
    out.append(R"pb(.compose.drag{border-color:var(--acc);border-style:dashed;background:var(--chip)})pb");
    out.append(R"pb(.compose textarea{width:100%;min-height:64px;max-height:260px;resize:vertical;border:1px solid var(--bd);border-radius:4px;padding:6px 7px;background:var(--bg);color:var(--fg);font:calc(var(--fs) - 1px)/1.4 ui-monospace,SFMono-Regular,Menlo,monospace})pb");
    out.append(R"pb(.qlist{display:flex;flex-wrap:wrap;gap:4px;margin-top:4px})pb");
    out.append(R"pb(.qitem{display:inline-flex;align-items:center;gap:4px;font-size:11px;background:var(--bg);border:1px solid var(--bd);border-radius:4px;padding:2px 5px;max-width:100%})pb");
    out.append(R"pb(.qitem img{height:22px;width:22px;object-fit:cover;border-radius:2px})pb");
    out.append(R"pb(.qitem .qname{max-width:150px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap})pb");
    out.append(R"pb(.qitem button{border:0;background:none;color:var(--del);cursor:pointer;font:700 13px/1 sans-serif;padding:0 2px})pb");
    out.append(R"pb(.cbar{display:flex;flex-wrap:wrap;gap:5px;align-items:center;margin-top:4px})pb");
    out.append(R"pb(.cbar input[type=file]{flex:1;min-width:120px;font-size:11.5px;color:var(--mut)})pb");
    out.append(R"pb(.hinput{width:104px;border:1px solid var(--bd);border-radius:4px;padding:3px 6px;background:var(--bg);color:var(--fg);font-size:11.5px})pb");
    out.append(R"pb(.prog{display:none;margin-top:4px;align-items:center;gap:6px;font-size:11px;color:var(--mut)})pb");
    out.append(R"pb(.prog.on{display:flex}.pbar{flex:1;height:4px;background:var(--bd);border-radius:2px;overflow:hidden}.pfill{height:100%;width:0;background:var(--acc);transition:width .08s})pb");
    out.append(R"pb(.btn{border:1px solid var(--bd);border-radius:4px;background:var(--chip);color:var(--fg);padding:4px 8px;font-size:12px;cursor:pointer;text-decoration:none;display:inline-flex;align-items:center;justify-content:center;flex-shrink:0})pb");
    out.append(R"pb(.btn.pri{background:var(--acc);border-color:var(--acc);color:#fff;font-weight:600;padding:4px 12px})pb");
    out.append(R"pb(.note-bar{padding:4px 7px;margin-bottom:6px;border:1px solid var(--del);color:var(--del);border-radius:4px;font-size:12px})pb");
    out.append(R"pb(.meta-bar{display:flex;justify-content:space-between;align-items:center;font-size:11px;color:var(--mut);margin:2px 2px 4px;gap:8px;flex-wrap:wrap})pb");
    out.append(R"pb(.meta-bar a{color:var(--acc);text-decoration:none})pb");
    out.append(R"pb(.list{display:flex;flex-direction:column;gap:4px})pb");
    out.append(R"pb(.e{border:1px solid var(--bd);border-radius:4px;background:var(--card);overflow:hidden})pb");
    out.append(R"pb(.e.st{border-color:var(--star)})pb");
    out.append(R"pb(.m{display:flex;flex-wrap:wrap;gap:6px;align-items:center;padding:3px 7px;border-bottom:1px solid var(--bd);background:var(--bg);font-size:max(12px,calc(var(--fs) - 2px));color:var(--mut)})pb");
    out.append(R"pb(.id{font:600 max(12px,calc(var(--fs) - 2px)) ui-monospace,monospace;color:var(--fg);text-decoration:none}.id:hover{color:var(--acc);text-decoration:underline}.ts{color:inherit;text-decoration:none}.ts:hover{color:var(--acc);text-decoration:underline})pb");
    out.append(R"pb(.ip{font-family:ui-monospace,monospace;max-width:180px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap})pb");
    out.append(R"pb(.k,.fc{padding:0 5px;border-radius:3px;background:var(--chip);text-transform:uppercase;font-size:10.5px;letter-spacing:.03em})pb");
    out.append(R"pb(.acts{margin-left:auto;display:flex;gap:3px;align-items:center})pb");
    out.append(R"pb(.df{margin:0;display:inline})pb");
    out.append(R"pb(.b{border:1px solid var(--bd);background:var(--chip);color:var(--fg);border-radius:3px;padding:2px 6px;font-size:12px;line-height:1.25;cursor:pointer;text-decoration:none})pb");
    out.append(R"pb(.b.del{color:var(--del)}.b.star.on{color:var(--star);border-color:var(--star)})pb");
    out.append(R"pb(.body{padding:5px 8px;margin:0;overflow-wrap:anywhere;word-break:break-word})pb");
    out.append(R"pb(.tw{position:relative}.txt{margin:0;font:calc(var(--fs) - 1px)/1.4 ui-monospace,SFMono-Regular,Menlo,monospace;white-space:pre-wrap;overflow:auto})pb");
    out.append(R"pb(.tw.collapsed .txt{max-height:190px;overflow:hidden;-webkit-mask-image:linear-gradient(180deg,#000 68%,transparent);mask-image:linear-gradient(180deg,#000 68%,transparent)})pb");
    out.append(R"pb(.exp{display:block;width:100%;margin-top:3px;border:1px dashed var(--bd);border-radius:3px;background:var(--bg);color:var(--acc);font-size:12px;padding:3px;cursor:pointer})pb");
    out.append(R"pb(.note{margin-top:4px;padding:4px 0 0;border-top:1px dashed var(--bd)})pb");
    out.append(R"pb(.lnk{color:var(--acc);text-decoration:none}.lnk:hover{text-decoration:underline})pb");
    out.append(R"pb(.flist{display:flex;flex-wrap:wrap;gap:5px 12px}.fitem{font-size:calc(var(--fs) - 1px);display:inline-flex;align-items:center;gap:4px;flex-wrap:wrap}.fn{font-weight:600;color:var(--acc);text-decoration:none}.sz{color:var(--mut);font-size:12px})pb");
    out.append(R"pb(.fv{font-size:11px;padding:1px 6px;border-radius:3px;border:1px solid var(--bd);background:var(--bg);color:var(--acc);text-decoration:none;font-weight:600}.fv:hover{background:var(--chip)})pb");
    out.append(R"pb(.media-w{margin-top:5px}.media-w audio{width:100%;max-width:420px;height:36px}.media-w video{max-width:100%;max-height:280px;border-radius:4px;border:1px solid var(--bd);display:block})pb");
    out.append(R"pb(.md{font:var(--fs)/1.5 system-ui,-apple-system,sans-serif;white-space:normal}.md h1,.md h2,.md h3,.md h4,.md h5,.md h6{margin:.55em 0 .25em;line-height:1.25}.md h1{font-size:1.35em;border-bottom:1px solid var(--bd);padding-bottom:.15em}.md h2{font-size:1.18em;border-bottom:1px solid var(--bd);padding-bottom:.12em}.md h3{font-size:1.05em}.md p{margin:.35em 0}.md ul,.md ol{margin:.3em 0;padding-left:1.5em}.md li{margin:.12em 0}.md blockquote{margin:.4em 0;padding:.2em .7em;border-left:3px solid var(--bd);color:var(--mut)}.md code{font:calc(var(--fs) - 1px) ui-monospace,SFMono-Regular,Menlo,monospace;background:var(--chip);padding:1px 4px;border-radius:3px}.md pre{margin:.4em 0;padding:6px 8px;background:var(--bg);border:1px solid var(--bd);border-radius:4px;overflow:auto}.md pre code{background:none;padding:0}.md hr{border:0;border-top:1px solid var(--bd);margin:.6em 0}.md a{color:var(--acc);text-decoration:none}.md a:hover{text-decoration:underline})pb");
    out.append(R"pb(.tbl-wrap{overflow:auto;max-height:72vh;border:1px solid var(--bd);border-radius:4px}.tbl{border-collapse:collapse;font:calc(var(--fs) - 2px)/1.35 ui-monospace,SFMono-Regular,Menlo,monospace;width:100%}.tbl th,.tbl td{border:1px solid var(--bd);padding:3px 7px;text-align:left;white-space:nowrap}.tbl thead th{position:sticky;top:0;background:var(--chip);font-weight:600}.tbl tbody tr:nth-child(even){background:var(--bg)})pb");
    out.append(R"pb(.img-grid{display:flex;flex-wrap:wrap;gap:4px;margin-top:4px}.img-a{display:inline-block}.img-a img{max-width:260px;max-height:160px;border-radius:3px;border:1px solid var(--bd);display:block})pb");
    out.append(R"pb(.tk-k{color:var(--kw);font-weight:600}.tk-s{color:var(--str)}.tk-n{color:var(--num)}.tk-c{color:var(--cmt);font-style:italic}.tk-t{color:var(--fn)}.tk-a{color:var(--add);background:var(--addbg);display:inline-block;width:100%}.tk-d{color:var(--rem);background:var(--rembg);display:inline-block;width:100%})pb");
    out.append(R"pb(.empty{padding:16px 8px;text-align:center;color:var(--mut)})pb");
    out.append(R"pb(#qrm{position:fixed;inset:0;background:rgba(0,0,0,.45);display:none;align-items:center;justify-content:center;z-index:50;padding:12px}#qrm.on{display:flex})pb");
    out.append(R"pb(.qrc{background:var(--bg);color:var(--fg);border:1px solid var(--bd);border-radius:8px;padding:12px;max-width:280px;width:100%;text-align:center;box-shadow:0 8px 28px rgba(0,0,0,.25)})pb");
    out.append(R"pb(.qrc svg{width:196px;height:196px;background:#fff;padding:8px;border-radius:4px;display:block;margin:6px auto})pb");
    out.append(R"pb(.qru{font:11px ui-monospace,monospace;color:var(--mut);word-break:break-all;margin:4px 0 8px})pb");
    out.append(R"pb(.qra{display:flex;gap:4px;justify-content:center;flex-wrap:wrap})pb");
    out.append(R"pb(@media(max-width:600px){.sf input,.compose textarea,.hinput{font-size:16px}.btn{min-height:34px;padding:4px 10px}.b{min-height:28px;padding:2px 6px}.img-a img{max-width:100%;max-height:220px}.hinput{flex:1;width:auto}})pb");
    out.append("</style></head><body>");

    // Sticky header with search + filter chips
    out.append("<header><div class=\"hrow\"><a class=\"brand\" href=\"");
    out.append(esc_script);
    out.append("\">pb</a><form class=\"sf\" method=\"get\" action=\"");
    out.append(esc_script);
    out.append("\">");
    if (!active_filter.empty() && active_filter != "all") {
        out.append("<input type=\"hidden\" name=\"f\" value=\"");
        html_escape_into(out, active_filter);
        out.append("\">");
    }
    out.append("<input type=\"search\" id=\"q\" name=\"q\" value=\"");
    html_escape_into(out, query);
    out.append("\" placeholder=\"Search (FTS5): text, file, host, #id [/]\" aria-label=\"Search\">");
    out.append("<button class=\"btn\" type=\"submit\">Go</button>");
    if (!query.empty() || single_id > 0) {
        out.append("<a class=\"btn\" href=\"");
        out.append(esc_script);
        out.append("\">X</a>");
    }
    out.append("</form><div class=\"tctl\">");
    out.append("<a class=\"tbtn\" href=\"");
    out.append(esc_script);
    out.append(ends_with_sv(esc_script, "/") ? "help" : "?help=1");
    out.append("\" title=\"Help &amp; examples\" style=\"text-decoration:none\">?</a>");
    out.append("<button type=\"button\" class=\"tbtn\" id=\"fsm\" title=\"Smaller font\">A-</button>");
    out.append("<button type=\"button\" class=\"tbtn\" id=\"fsp\" title=\"Larger font\">A+</button>");
    out.append("<button type=\"button\" class=\"tbtn\" id=\"thm\" title=\"Toggle dark/light mode\">&#9680;</button>");
    out.append("</div></div>");

    if (single_id == 0) {
        out.append("<nav class=\"chips\" aria-label=\"Filter\">");
        push_filter_chip(out, esc_script, active_filter, query, {"all", "All", counts.all});
        push_filter_chip(out, esc_script, active_filter, query, {"text", "Text", counts.text});
        push_filter_chip(out, esc_script, active_filter, query, {"link", "Links", counts.link});
        push_filter_chip(out, esc_script, active_filter, query, {"file", "Files", counts.file});
        push_filter_chip(out, esc_script, active_filter, query, {"starred", "&#9733;", counts.starred});
        out.append("</nav>");
    }
    out.append("</header><main>");

    if (!notice.empty()) {
        out.append("<div class=\"note-bar\">");
        html_escape_into(out, notice);
        out.append("</div>");
    }

    if (single_id == 0) {
        out.append("<form class=\"compose\" id=\"cf\" method=\"post\" action=\"");
        out.append(esc_script);
        out.append("\" enctype=\"multipart/form-data\">");
        out.append("<textarea name=\"text\" id=\"txt\" placeholder=\"Message, code, or link — paste screenshots or drop files [n to focus, Ctrl/Cmd+Enter to post]\" autofocus></textarea>");
        out.append("<div class=\"qlist\" id=\"ql\"></div>");
        out.append("<div class=\"cbar\">");
        out.append("<input type=\"file\" name=\"file\" id=\"file\" multiple>");
        out.append("<input type=\"text\" name=\"host\" id=\"host\" class=\"hinput\" placeholder=\"host label\" maxlength=\"48\" aria-label=\"Host label\">");
        out.append("<button class=\"btn pri\" id=\"pbtn\" type=\"submit\">Post</button>");
        out.append("</div>");
        out.append("<div class=\"prog\" id=\"prog\"><div class=\"pbar\"><div class=\"pfill\" id=\"pfill\"></div></div><span id=\"ptxt\">0%</span></div>");
        out.append("</form>");
    } else {
        out.append("<div class=\"meta-bar\"><a href=\"");
        out.append(esc_script);
        out.append("\">&larr; Back to all entries</a><span>Permalink #");
        out.append(std::to_string(single_id));
        out.append("</span></div>");
    }

    if (single_id == 0) {
        out.append("<div class=\"meta-bar\"><span>");
        out.append(std::to_string(entries.size()));
        if (entries.size() < total_matched) {
            out.append(" of ");
            out.append(std::to_string(total_matched));
        }
        out.append(total_matched == 1 ? " entry" : " entries");
        if (!query.empty()) {
            out.append(" matching \"");
            html_escape_into(out, query);
            out.push_back('"');
        }
        out.append("</span><span><a href=\"");
        out.append(esc_script);
        out.append("?format=json");
        if (!active_filter.empty() && active_filter != "all") {
            out.append("&amp;f=");
            out.append(active_filter);
        }
        if (!query.empty()) {
            out.append("&amp;q=");
            out.append(percent_encode_component(query));
        }
        out.append("\">json</a>");
        if (entries.size() < total_matched) {
            out.append(" · <a href=\"");
            out.append(esc_script);
            out.append("?limit=500");
            if (!active_filter.empty() && active_filter != "all") {
                out.append("&amp;f=");
                out.append(active_filter);
            }
            if (!query.empty()) {
                out.append("&amp;q=");
                out.append(percent_encode_component(query));
            }
            out.append("\">more (");
            out.append(std::to_string(shown_limit));
            out.append(")</a>");
        }
        out.append("</span></div>");
    }

    out.append("<section class=\"list\" id=\"list\">");
    if (entries.empty()) {
        out.append("<div class=\"empty\">No entries found.</div>");
    } else {
        for (const auto& e : entries) {
            push_entry_html(out, script_name, e, single_id > 0);
        }
    }
    out.append("</section></main>");

    out.append(R"pb(<div id="qrm"><div class="qrc"><div id="qrbox"></div><div class="qru" id="qrurl"></div><div class="qra"><button type="button" class="btn" id="qrtog" style="display:none">Switch URL</button><button type="button" class="btn" id="qrcp">Copy</button><button type="button" class="btn pri" id="qrcl">Close</button></div></div></div>)pb");

    out.append("<script>(function(){const base=");
    out.append(json_encode_string(script_name));
    out.append(";");
    out.append(R"pb(
function cp(t,cb){if(navigator.clipboard&&window.isSecureContext){navigator.clipboard.writeText(t).then(cb,()=>fb(t,cb))}else fb(t,cb)}
function fb(t,cb){const a=document.createElement('textarea');a.value=t;a.style.cssText='position:fixed;opacity:0';document.body.appendChild(a);a.select();try{document.execCommand('copy');cb&&cb()}catch(_){}a.remove()}
const hi=document.getElementById('host');if(hi){try{hi.value=localStorage.getItem('pb_host')||'';hi.addEventListener('change',()=>localStorage.setItem('pb_host',hi.value.trim()))}catch(_){}}
const cf=document.getElementById('cf'),ta=document.getElementById('txt'),fi=document.getElementById('file'),ql=document.getElementById('ql'),prog=document.getElementById('prog'),pf=document.getElementById('pfill'),pt=document.getElementById('ptxt'),pb=document.getElementById('pbtn');
let queued=[];
function fmtB(n){return n<1024?n+' B':n<1048576?(n/1024).toFixed(1)+' KB':(n/1048576).toFixed(1)+' MB'}
function renderQ(){if(!ql)return;ql.innerHTML='';queued.forEach((f,i)=>{const d=document.createElement('div');d.className='qitem';if(f.type&&f.type.startsWith('image/')){const im=document.createElement('img');im.src=URL.createObjectURL(f);d.appendChild(im)}const s=document.createElement('span');s.className='qname';s.textContent=f.name+' ('+fmtB(f.size)+')';d.appendChild(s);const x=document.createElement('button');x.type='button';x.textContent='x';x.onclick=()=>{queued.splice(i,1);renderQ()};d.appendChild(x);ql.appendChild(d)})}
function addFiles(fs){for(const f of fs){if(!f)continue;let name=f.name;if(!name||name==='image.png'){const ts=new Date().toISOString().replace(/[:.T]/g,'-').slice(0,19);const ext=(f.type||'').split('/')[1]||'bin';const nf=new File([f],'paste-'+ts+'.'+ext,{type:f.type||'application/octet-stream'});queued.push(nf)}else queued.push(f)}renderQ()}
if(fi)fi.addEventListener('change',()=>{addFiles(fi.files);fi.value=''});
if(cf){['dragenter','dragover'].forEach(ev=>cf.addEventListener(ev,e=>{e.preventDefault();cf.classList.add('drag')}));
['dragleave','drop'].forEach(ev=>cf.addEventListener(ev,e=>{e.preventDefault();cf.classList.remove('drag')}));
cf.addEventListener('drop',e=>{if(e.dataTransfer&&e.dataTransfer.files)addFiles(e.dataTransfer.files)});
document.addEventListener('paste',e=>{if(!e.clipboardData)return;const fs=[];for(const it of e.clipboardData.items){if(it.kind==='file'){const f=it.getAsFile();if(f)fs.push(f)}}if(fs.length){e.preventDefault();addFiles(fs)}});
function doSubmit(){const txt=ta?ta.value.trim():'';if(!txt&&!queued.length)return;if(hi)try{localStorage.setItem('pb_host',hi.value.trim())}catch(_){}const fd=new FormData();fd.append('text',ta?ta.value:'');if(hi)fd.append('host',hi.value.trim());queued.forEach(f=>fd.append('file',f,f.name));
const x=new XMLHttpRequest();x.open('POST',base+'?format=text');if(pb)pb.disabled=true;if(prog)prog.classList.add('on');
x.upload.onprogress=e=>{if(e.lengthComputable){const p=Math.round(e.loaded*100/e.total);if(pf)pf.style.width=p+'%';if(pt)pt.textContent=p+'% ('+fmtB(e.loaded)+'/'+fmtB(e.total)+')'}};
x.onload=()=>{if(x.status>=200&&x.status<400){location.href=base}else{if(pb)pb.disabled=false;if(pt)pt.textContent='Error '+x.status+': '+(x.responseText||'').trim()}};
x.onerror=()=>{if(pb)pb.disabled=false;if(pt)pt.textContent='Upload failed'};x.send(fd)}
cf.addEventListener('submit',e=>{if(window.XMLHttpRequest&&window.FormData){e.preventDefault();doSubmit()}});
if(ta)ta.addEventListener('keydown',e=>{if((e.ctrlKey||e.metaKey)&&e.key==='Enter'){e.preventDefault();doSubmit()}});}
const rawMap={};document.querySelectorAll('.hl').forEach(el=>{rawMap[el.id]=el.innerText});
document.querySelectorAll('.cp').forEach(b=>b.addEventListener('click',()=>{const id='t-'+b.dataset.id;const el=document.getElementById(id);if(!el)return;const t=rawMap[id]!==undefined?rawMap[id]:el.innerText;cp(t,()=>{const o=b.textContent;b.textContent='OK';setTimeout(()=>b.textContent=o,900)})}));
document.querySelectorAll('.sf2').forEach(f=>f.addEventListener('submit',e=>{e.preventDefault();const b=f.querySelector('.star');fetch(base+'?action=star&format=json',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'id='+encodeURIComponent(b.dataset.id)}).then(r=>r.json()).then(d=>{b.classList.toggle('on',!!d.starred);b.innerHTML=d.starred?'&#9733;':'&#9734;';const art=b.closest('.e');if(art)art.classList.toggle('st',!!d.starred)}).catch(()=>f.submit())}));
document.querySelectorAll('.exp').forEach(b=>b.addEventListener('click',()=>{const w=b.parentElement;const c=w.classList.toggle('collapsed');b.textContent=c?'Expand ('+b.dataset.lines+' lines)':'Collapse'}));
const qi=document.getElementById('q'),cards=[...document.querySelectorAll('.e')];
if(qi&&cards.length){qi.addEventListener('input',()=>{const s=qi.value.trim().toLowerCase();cards.forEach(c=>{c.style.display=!s||c.innerText.toLowerCase().includes(s)?'':'none'})})}
const TOKR=/(&quot;[^&]*?&quot;|&#39;[^&]*?&#39;|"[^"\n]*"|'[^'\n]*')|\b(fn|pub|priv|let|const|var|return|if|else|for|while|loop|match|struct|enum|impl|trait|type|def|class|import|from|export|async|await|try|catch|finally|throw|fail|needs|fails|provide|SELECT|FROM|WHERE|INSERT|UPDATE|DELETE|JOIN|CREATE|TABLE|INDEX|ORDER|BY|LIMIT|AND|OR|NOT|NULL|true|false|True|False|None|Some|Ok|Err|function)\b|\b(\d+(?:\.\d+)?)\b/g;
function escH(s){return s.replace(/[&<>]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;'}[c]))}
function escA(s){return escH(s).replace(/"/g,'&quot;')}
function looksCode(t){return /[{};]|=>|\b(def |fn |SELECT |CREATE |import |const |let |function |#include )/.test(t)||(/^(\+\+\+|---|@@|\+|-)/m.test(t)&&t.includes('\n'))||(/^\s*[{\[]/.test(t)&&t.includes(':'))}
function looksMd(t){let s=0;if(/^#{1,6}\s+\S/m.test(t))s+=2;if(/```/.test(t))s+=2;if(/^\s*[-*+]\s+\S/m.test(t))s+=1;if(/^\s*\d+\.\s+\S/m.test(t))s+=1;if(/\[[^\]]+\]\(https?:\/\/[^)\s]+\)/.test(t))s+=2;if(/\*\*[^*]+\*\*/.test(t))s+=1;if(/^\|.*\|\s*$/m.test(t)&&/^\|[:\s|-]+\|\s*$/m.test(t))s+=2;return s>=2}
function hlLine(line){if(line.startsWith('+')&&!line.startsWith('+++'))return '<span class="tk-a">'+escH(line)+'</span>';if(line.startsWith('-')&&!line.startsWith('---'))return '<span class="tk-d">'+escH(line)+'</span>';if(/^\s*(\/\/|#(?!!\[)|--\s)/.test(line))return '<span class="tk-c">'+escH(line)+'</span>';return escH(line).replace(TOKR,(m,s,k,n)=>s?'<span class="tk-s">'+s+'</span>':k?'<span class="tk-k">'+k+'</span>':'<span class="tk-n">'+n+'</span>')}
function mdInl(s){const codes=[];let x=escH(s).replace(/`([^`]+)`/g,(_,c)=>{codes.push('<code>'+c+'</code>');return '\x00C'+(codes.length-1)+'\x00'});x=x.replace(/\[([^\]]+)\]\((https?:\/\/[^)\s]+)\)/g,(_,t,u)=>'<a href="'+escA(u.replace(/&amp;/g,'&'))+'" target="_blank" rel="noopener noreferrer">'+t+'</a>');x=x.replace(/\*\*([^*]+)\*\*/g,'<strong>$1</strong>').replace(/__([^_]+)__/g,'<strong>$1</strong>').replace(/~~([^~]+)~~/g,'<del>$1</del>').replace(/(^|[^\w*])\*([^*\n]+)\*(?!\*)/g,'$1<em>$2</em>');return x.replace(/\x00C(\d+)\x00/g,(_,i)=>codes[+i])}
function renderMd(src){const lines=src.replace(/\r\n/g,'\n').split('\n');let i=0,out=[];const splitRow=l=>l.trim().replace(/^\||\|$/g,'').split('|').map(c=>c.trim());while(i<lines.length){const l=lines[i];if(/^```/.test(l)){i++;const buf=[];while(i<lines.length&&!/^```/.test(lines[i])){buf.push(hlLine(lines[i]));i++}i++;out.push('<pre><code>'+buf.join('\n')+'</code></pre>');continue}const hm=l.match(/^(#{1,6})\s+(.*)$/);if(hm){const lv=hm[1].length;out.push('<h'+lv+'>'+mdInl(hm[2])+'</h'+lv+'>');i++;continue}if(/^\s*(-{3,}|\*{3,}|_{3,})\s*$/.test(l)){out.push('<hr>');i++;continue}if(/^\s*>\s?/.test(l)){const buf=[];while(i<lines.length&&/^\s*>\s?/.test(lines[i])){buf.push(mdInl(lines[i].replace(/^\s*>\s?/,'')));i++}out.push('<blockquote>'+buf.join('<br>')+'</blockquote>');continue}if(l.includes('|')&&i+1<lines.length&&/^\s*\|?[:\s-]+\|[:\s|-]*\|?\s*$/.test(lines[i+1])){const hd=splitRow(l);i+=2;let tbl='<div class="tbl-wrap"><table class="tbl"><thead><tr>'+hd.map(c=>'<th>'+mdInl(c)+'</th>').join('')+'</tr></thead><tbody>';while(i<lines.length&&lines[i].trim()&&lines[i].includes('|')){tbl+='<tr>'+splitRow(lines[i]).map(c=>'<td>'+mdInl(c)+'</td>').join('')+'</tr>';i++}out.push(tbl+'</tbody></table></div>');continue}if(/^\s*[-*+]\s+/.test(l)){let ul='<ul>';while(i<lines.length&&/^\s*[-*+]\s+/.test(lines[i])){let it=lines[i].replace(/^\s*[-*+]\s+/,'');const tm=it.match(/^\[( |x|X)\]\s+(.*)$/);if(tm)it='<input type="checkbox" disabled'+(tm[1]!==' '?' checked':'')+'> '+mdInl(tm[2]);else it=mdInl(it);ul+='<li>'+it+'</li>';i++}out.push(ul+'</ul>');continue}if(/^\s*\d+\.\s+/.test(l)){let ol='<ol>';while(i<lines.length&&/^\s*\d+\.\s+/.test(lines[i])){ol+='<li>'+mdInl(lines[i].replace(/^\s*\d+\.\s+/,''))+'</li>';i++}out.push(ol+'</ol>');continue}if(!l.trim()){i++;continue}const p=[];while(i<lines.length&&lines[i].trim()&&!/^(#{1,6}\s|```|>|[-*+]\s|\d+\.\s)/.test(lines[i])){p.push(mdInl(lines[i]));i++}out.push('<p>'+p.join('<br>')+'</p>')}return out.join('')}
document.querySelectorAll('.hl').forEach(el=>{const t=rawMap[el.id]||'';if(!t||t.length>=16000)return;
if(looksMd(t)){const mdDiv=document.createElement('div');mdDiv.className='md';mdDiv.innerHTML=renderMd(t);el.parentNode.insertBefore(mdDiv,el);el.style.display='none';const art=el.closest('.e');const acts=art&&art.querySelector('.acts');if(acts){const tb=document.createElement('button');tb.type='button';tb.className='b';tb.textContent='Src';tb.title='Toggle Markdown/Source';tb.onclick=()=>{const showMd=el.style.display==='none';el.style.display=showMd?'':'none';mdDiv.style.display=showMd?'none':'';tb.textContent=showMd?'MD':'Src'};acts.insertBefore(tb,acts.firstChild)}return}
if(!t.includes('http://')&&!t.includes('https://')&&looksCode(t)){el.innerHTML=t.split('\n').map(hlLine).join('\n')}});
const QR=(()=>{const EXP=new Uint8Array(512),LOG=new Uint8Array(256);let v=1;for(let i=0;i<255;i++){EXP[i]=v;LOG[v]=i;v<<=1;if(v&256)v^=285}for(let i=255;i<512;i++)EXP[i]=EXP[i-255];
const gmul=(a,b)=>a&&b?EXP[LOG[a]+LOG[b]]:0;
const polyM=(a,b)=>{const r=new Uint8Array(a.length+b.length-1);for(let i=0;i<a.length;i++)for(let j=0;j<b.length;j++)r[i+j]^=gmul(a[i],b[j]);return r};
const rsGen=n=>{let g=new Uint8Array([1]);for(let i=0;i<n;i++)g=polyM(g,new Uint8Array([1,EXP[i]]));return g};
const rsEnc=(d,n)=>{const g=rsGen(n),r=new Uint8Array(d.length+n);r.set(d);for(let i=0;i<d.length;i++){const f=r[i];if(f)for(let j=0;j<g.length;j++)r[i+j]^=gmul(g[j],f)}return r.slice(d.length)};
const VER=[null,[19,7,1,19,0,0,[]],[34,10,1,34,0,0,[6,18]],[55,15,1,55,0,0,[6,22]],[80,20,1,80,0,0,[6,26]],[108,26,1,108,0,0,[6,30]],[136,18,2,68,0,0,[6,34]],[156,20,2,78,0,0,[6,22,38]],[194,24,2,97,0,0,[6,24,42]],[232,30,2,116,0,0,[6,26,46]],[274,18,2,68,2,69,[6,28,50]]];
function bch(d,p,s){let r=d<<s;for(let i=31;i>=s;i--)if((r>>>i)&1)r^=p<<(i-s);return((d<<s)|r)}
return function(text){const bytes=new TextEncoder().encode(text);let ver=1;while(ver<=10){const cap=VER[ver][0];const hdr=ver<10?12:20;if(hdr+bytes.length*8<=cap*8)break;ver++}if(ver>10)return null;
const [tot,ec,g1,d1,g2,d2,al]=VER[ver];const bits=[];const push=(x,n)=>{for(let i=n-1;i>=0;i--)bits.push((x>>>i)&1)};
push(4,4);push(bytes.length,ver<10?8:16);for(const b of bytes)push(b,8);const maxBits=tot*8;if(bits.length+4<=maxBits)push(0,4);while(bits.length%8)bits.push(0);
const cw=[];for(let i=0;i<bits.length;i+=8){let x=0;for(let j=0;j<8;j++)x=(x<<1)|bits[i+j];cw.push(x)}let pad=0xEC;while(cw.length<tot){cw.push(pad);pad=pad===0xEC?0x11:0xEC}
const blks=[],ecs=[];let off=0;for(let i=0;i<g1;i++){const b=new Uint8Array(cw.slice(off,off+d1));off+=d1;blks.push(b);ecs.push(rsEnc(b,ec))}for(let i=0;i<g2;i++){const b=new Uint8Array(cw.slice(off,off+d2));off+=d2;blks.push(b);ecs.push(rsEnc(b,ec))}
const stream=[];const md=Math.max(d1,d2);for(let i=0;i<md;i++)for(const b of blks)if(i<b.length)stream.push(b[i]);for(let i=0;i<ec;i++)for(const e of ecs)stream.push(e[i]);
const sz=ver*4+17,m=[...Array(sz)].map(()=>new Int8Array(sz)),res=[...Array(sz)].map(()=>new Uint8Array(sz));
const set=(r,c,v,k)=>{if(r<0||c<0||r>=sz||c>=sz)return;m[r][c]=v?1:0;if(k)res[r][c]=1};
const finder=(r0,c0)=>{for(let r=-1;r<=7;r++)for(let c=-1;c<=7;c++){const b=r>=0&&r<=6&&c>=0&&c<=6&&(r===0||r===6||c===0||c===6||(r>=2&&r<=4&&c>=2&&c<=4));set(r0+r,c0+c,b?1:0,1)}};
finder(0,0);finder(0,sz-7);finder(sz-7,0);
for(let i=8;i<sz-8;i++){set(6,i,i%2===0,1);set(i,6,i%2===0,1)}
for(const r of al)for(const c of al){if(res[r][c])continue;for(let dr=-2;dr<=2;dr++)for(let dc=-2;dc<=2;dc++){const on=Math.abs(dr)===2||Math.abs(dc)===2||(dr===0&&dc===0);set(r+dr,c+dc,on?1:0,1)}}
for(let i=0;i<9;i++){if(i!==6){res[8][i]=1;res[i][8]=1}if(i<8){res[8][sz-1-i]=1;res[sz-1-i][8]=1}}set(sz-8,8,1,1);
if(ver>=7){const vb=bch(ver,0x1F25,12);for(let i=0;i<18;i++){const b=(vb>>>i)&1;const r=Math.floor(i/3),c=sz-11+(i%3);set(r,c,b,1);set(c,r,b,1)}}
let bi=0,dir=-1;for(let c=sz-1;c>=1;c-=2){if(c===6)c--;for(let k=0;k<sz;k++){const r=dir===-1?sz-1-k:k;for(let dx=0;dx<2;dx++){const cc=c-dx;if(res[r][cc])continue;const b=bi<stream.length*8?((stream[bi>>>3]>>>(7-(bi&7)))&1):0;bi++;m[r][cc]=b^((r+cc)%2===0?1:0)}}dir=-dir}
const fmt=bch((1<<3)|0,0x537,10)^0x5412;const fm=(i)=>(fmt>>>i)&1;for(let i=0;i<=5;i++)set(8,i,fm(14-i),1);set(8,7,fm(8),1);set(8,8,fm(7),1);set(7,8,fm(6),1);for(let i=0;i<=5;i++)set(5-i,8,fm(5-i),1);for(let i=0;i<7;i++)set(sz-1-i,8,fm(14-i),1);for(let i=0;i<8;i++)set(8,sz-8+i,fm(7-i),1);
let d='';for(let r=0;r<sz;r++)for(let c=0;c<sz;c++)if(m[r][c])d+='M'+c+','+r+'h1v1h-1z';return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 '+sz+' '+sz+'" shape-rendering="crispEdges"><path fill="#000" d="'+d+'"/></svg>'}})();
const qrm=document.getElementById('qrm'),qb=document.getElementById('qrbox'),qu=document.getElementById('qrurl'),qt=document.getElementById('qrtog'),qc=document.getElementById('qrcp'),qcl=document.getElementById('qrcl');
let qrUrls=[],qrIdx=0;function showQr(){const u=qrUrls[qrIdx]||'';const svg=QR(u);qb.innerHTML=svg||'<div class="empty">URL too long for compact QR</div>';qu.textContent=u;qt.style.display=qrUrls.length>1?'inline-flex':'none'}
document.querySelectorAll('.qr').forEach(b=>b.addEventListener('click',()=>{const perm=location.origin+base+(base.endsWith('/')?'id/':'?id=')+b.dataset.id;qrUrls=b.dataset.url?[b.dataset.url,perm]:[perm];qrIdx=0;showQr();qrm.classList.add('on')}));
if(qt)qt.addEventListener('click',()=>{qrIdx=(qrIdx+1)%qrUrls.length;showQr()});
if(qc)qc.addEventListener('click',()=>{cp(qrUrls[qrIdx]||'',()=>{qc.textContent='OK';setTimeout(()=>qc.textContent='Copy',900)})});
if(qcl)qcl.addEventListener('click',()=>qrm.classList.remove('on'));if(qrm)qrm.addEventListener('click',e=>{if(e.target===qrm)qrm.classList.remove('on')});
document.addEventListener('keydown',e=>{
if(e.key==='Escape'){if(qrm&&qrm.classList.contains('on')){qrm.classList.remove('on');return}if(document.activeElement&&(document.activeElement===qi||document.activeElement===ta||document.activeElement===hi)){document.activeElement.blur()}return}
if(e.ctrlKey||e.metaKey||e.altKey)return;
const tg=(e.target&&e.target.tagName)||'';if(tg==='INPUT'||tg==='TEXTAREA'||tg==='SELECT'||(e.target&&e.target.isContentEditable))return;
if(e.key==='/'&&qi){e.preventDefault();qi.focus();qi.select()}
else if((e.key==='n'||e.key==='N')&&ta){e.preventDefault();ta.focus();ta.scrollIntoView({block:'nearest'})}
});
const root=document.documentElement,thm=document.getElementById('thm'),fsm=document.getElementById('fsm'),fsp=document.getElementById('fsp');
function curTheme(){const t=root.getAttribute('data-theme');if(t==='dark'||t==='light')return t;return window.matchMedia&&window.matchMedia('(prefers-color-scheme:dark)').matches?'dark':'light'}
function syncThm(){if(thm)thm.textContent=curTheme()==='dark'?'\u2600':'\u263E'}
syncThm();if(thm)thm.onclick=()=>{const nx=curTheme()==='dark'?'light':'dark';root.setAttribute('data-theme',nx);try{localStorage.setItem('pb_theme',nx)}catch(_){}syncThm()};
function adjFs(d){let v=15;try{v=parseInt(localStorage.getItem('pb_fs'),10)||15}catch(_){}v=Math.min(24,Math.max(12,v+d));root.style.setProperty('--fs',v+'px');try{localStorage.setItem('pb_fs',String(v))}catch(_){}}
if(fsm)fsm.onclick=()=>adjFs(-1);if(fsp)fsp.onclick=()=>adjFs(1);
})();</script></body></html>)pb");

    return out;
}

std::string render_file_preview_page(
    std::string_view script_name,
    const FileMeta& fm,
    std::string_view kind,
    std::string_view content,
    bool truncated
) {
    std::string esc_script = html_escape(script_name);
    std::string out;
    out.reserve(8192 + content.size());

    out.append(R"pb(<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>)pb");
    html_escape_into(out, fm.filename);
    out.append(R"pb( — pb</title><script>(function(){try{var d=document.documentElement,t=localStorage.getItem('pb_theme'),f=localStorage.getItem('pb_fs');if(t==='dark'||t==='light')d.setAttribute('data-theme',t);if(f)d.style.setProperty('--fs',Math.min(24,Math.max(12,parseInt(f,10)||15))+'px')}catch(_){}})();</script><style>)pb");
    out.append(R"pb(:root{--fs:15px;--bg:#fff;--fg:#111;--mut:#57606a;--bd:#d0d7de;--card:#f6f8fa;--acc:#0969da;--chip:#eaeef2;--kw:#cf222e;--str:#0a3069;--num:#0550ae;--cmt:#6e7781;--add:#116329;--addbg:#dafbe1;--rem:#82071e;--rembg:#ffebe9})pb");
    out.append(R"pb(@media(prefers-color-scheme:dark){:root:not([data-theme=light]){--bg:#0d1117;--fg:#e6edf3;--mut:#8b949e;--bd:#30363d;--card:#161b22;--acc:#58a6ff;--chip:#21262d;--kw:#ff7b72;--str:#a5d6ff;--num:#79c0ff;--cmt:#8b949e;--add:#3fb950;--addbg:#0f2a18;--rem:#f85149;--rembg:#331517}})pb");
    out.append(R"pb(:root[data-theme=dark]{--bg:#0d1117;--fg:#e6edf3;--mut:#8b949e;--bd:#30363d;--card:#161b22;--acc:#58a6ff;--chip:#21262d;--kw:#ff7b72;--str:#a5d6ff;--num:#79c0ff;--cmt:#8b949e;--add:#3fb950;--addbg:#0f2a18;--rem:#f85149;--rembg:#331517})pb");
    out.append(R"pb(*{box-sizing:border-box}html,body{margin:0;padding:0;background:var(--bg);color:var(--fg);font:var(--fs)/1.5 system-ui,-apple-system,sans-serif})pb");
    out.append(R"pb(header{position:sticky;top:0;z-index:10;background:var(--bg);border-bottom:1px solid var(--bd);padding:5px 8px;display:flex;gap:6px;align-items:center;flex-wrap:wrap})pb");
    out.append(R"pb(.fn{font:600 14px ui-monospace,monospace;word-break:break-all}.sz{font-size:12px;color:var(--mut)}.acts{margin-left:auto;display:flex;gap:4px;align-items:center})pb");
    out.append(R"pb(.btn{border:1px solid var(--bd);border-radius:4px;background:var(--chip);color:var(--fg);padding:4px 8px;font-size:12px;cursor:pointer;text-decoration:none;display:inline-flex;align-items:center}.btn.pri{background:var(--acc);border-color:var(--acc);color:#fff;font-weight:600})pb");
    out.append(R"pb(main{max-width:1040px;margin:0 auto;padding:8px}.card{border:1px solid var(--bd);border-radius:5px;background:var(--card);padding:12px 14px;overflow:auto})pb");
    out.append(R"pb(.warn{margin-bottom:6px;padding:4px 8px;border:1px solid var(--bd);border-radius:4px;font-size:12px;color:var(--mut)}pre.src{margin:0;font:calc(var(--fs) - 1px)/1.45 ui-monospace,SFMono-Regular,Menlo,monospace;white-space:pre-wrap;word-break:break-word})pb");
    out.append(R"pb(.md{font:var(--fs)/1.55 system-ui,-apple-system,sans-serif}.md h1,.md h2,.md h3,.md h4,.md h5,.md h6{margin:.7em 0 .3em;line-height:1.25}.md h1:first-child,.md h2:first-child,.md h3:first-child{margin-top:0}.md h1{font-size:1.5em;border-bottom:1px solid var(--bd);padding-bottom:.2em}.md h2{font-size:1.25em;border-bottom:1px solid var(--bd);padding-bottom:.15em}.md h3{font-size:1.1em}.md p{margin:.45em 0}.md ul,.md ol{margin:.35em 0;padding-left:1.6em}.md li{margin:.15em 0}.md blockquote{margin:.5em 0;padding:.25em .8em;border-left:3px solid var(--bd);color:var(--mut)}.md code{font:calc(var(--fs) - 1px) ui-monospace,SFMono-Regular,Menlo,monospace;background:var(--chip);padding:1px 4px;border-radius:3px}.md pre{margin:.5em 0;padding:8px 10px;background:var(--bg);border:1px solid var(--bd);border-radius:4px;overflow:auto}.md pre code{background:none;padding:0}.md hr{border:0;border-top:1px solid var(--bd);margin:.8em 0}.md a{color:var(--acc);text-decoration:none}.md a:hover{text-decoration:underline})pb");
    out.append(R"pb(.tbl-wrap{overflow:auto;max-height:78vh;border:1px solid var(--bd);border-radius:4px}.tbl{border-collapse:collapse;font:calc(var(--fs) - 2px)/1.35 ui-monospace,SFMono-Regular,Menlo,monospace;width:100%}.tbl th,.tbl td{border:1px solid var(--bd);padding:3px 7px;text-align:left;white-space:nowrap}.tbl thead th{position:sticky;top:0;background:var(--chip);font-weight:600}.tbl tbody tr:nth-child(even){background:var(--bg)})pb");
    out.append(R"pb(.tk-k{color:var(--kw);font-weight:600}.tk-s{color:var(--str)}.tk-n{color:var(--num)}.tk-c{color:var(--cmt);font-style:italic}.tk-a{color:var(--add);background:var(--addbg);display:inline-block;width:100%}.tk-d{color:var(--rem);background:var(--rembg);display:inline-block;width:100%})pb");
    out.append(R"pb(@media(max-width:600px){main{padding:6px}.card{padding:8px}}</style></head><body>)pb");

    out.append("<header><a class=\"btn\" href=\"");
    out.append(esc_script);
    out.append("\">&larr; pb</a><span class=\"fn\">");
    html_escape_into(out, fm.filename);
    out.append("</span><span class=\"sz\">(");
    html_escape_into(out, format_bytes(fm.size));
    out.append(")</span><span class=\"acts\">");
    if (kind == "md" || kind == "csv" || kind == "tsv" || kind == "json") {
        out.append("<button type=\"button\" class=\"btn\" id=\"tog\">Source</button>");
    }
    out.append("<button type=\"button\" class=\"btn\" id=\"fsm\" title=\"Smaller font\">A-</button>");
    out.append("<button type=\"button\" class=\"btn\" id=\"fsp\" title=\"Larger font\">A+</button>");
    out.append("<button type=\"button\" class=\"btn\" id=\"thm\" title=\"Toggle dark/light mode\">&#9680;</button>");
    out.append("<button type=\"button\" class=\"btn\" id=\"cpb\">Copy</button>");
    out.append("<a class=\"btn pri\" href=\"");
    out.append(esc_script);
    out.append("?file=");
    out.append(std::to_string(fm.id));
    out.append("\">Download</a></span></header><main>");

    if (truncated) {
        out.append("<div class=\"warn\">Preview truncated to first 2 MB — click Download for the full file.</div>");
    }
    out.append("<div class=\"card\"><div id=\"ren\"></div><pre class=\"src\" id=\"raw\">");
    html_escape_into(out, content);
    out.append("</pre></div></main>");

    out.append("<script>(function(){const kind=");
    out.append(json_encode_string(kind));
    out.append(R"pb(;const rawEl=document.getElementById('raw'),ren=document.getElementById('ren'),tog=document.getElementById('tog'),cpb=document.getElementById('cpb');
const raw=rawEl.textContent||'';
const TOKR=/(&quot;[^&]*?&quot;|&#39;[^&]*?&#39;|"[^"\n]*"|'[^'\n]*')|\b(fn|pub|priv|let|const|var|return|if|else|for|while|loop|match|struct|enum|impl|trait|type|def|class|import|from|export|async|await|try|catch|finally|throw|fail|needs|fails|provide|SELECT|FROM|WHERE|INSERT|UPDATE|DELETE|JOIN|CREATE|TABLE|INDEX|ORDER|BY|LIMIT|AND|OR|NOT|NULL|true|false|True|False|None|Some|Ok|Err|function)\b|\b(\d+(?:\.\d+)?)\b/g;
function escH(s){return s.replace(/[&<>]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;'}[c]))}
function escA(s){return escH(s).replace(/"/g,'&quot;')}
function hlLine(l){if(l.startsWith('+')&&!l.startsWith('+++'))return '<span class="tk-a">'+escH(l)+'</span>';if(l.startsWith('-')&&!l.startsWith('---'))return '<span class="tk-d">'+escH(l)+'</span>';if(/^\s*(\/\/|#(?!!\[)|--\s)/.test(l))return '<span class="tk-c">'+escH(l)+'</span>';return escH(l).replace(TOKR,(m,s,k,n)=>s?'<span class="tk-s">'+s+'</span>':k?'<span class="tk-k">'+k+'</span>':'<span class="tk-n">'+n+'</span>')}
function mdInl(s){const codes=[];let x=escH(s).replace(/`([^`]+)`/g,(_,c)=>{codes.push('<code>'+c+'</code>');return '\x00C'+(codes.length-1)+'\x00'});x=x.replace(/\[([^\]]+)\]\((https?:\/\/[^)\s]+)\)/g,(_,t,u)=>'<a href="'+escA(u.replace(/&amp;/g,'&'))+'" target="_blank" rel="noopener noreferrer">'+t+'</a>');x=x.replace(/\*\*([^*]+)\*\*/g,'<strong>$1</strong>').replace(/__([^_]+)__/g,'<strong>$1</strong>').replace(/~~([^~]+)~~/g,'<del>$1</del>').replace(/(^|[^\w*])\*([^*\n]+)\*(?!\*)/g,'$1<em>$2</em>');return x.replace(/\x00C(\d+)\x00/g,(_,i)=>codes[+i])}
function renderMd(src){const lines=src.replace(/\r\n/g,'\n').split('\n');let i=0,out=[];const splitRow=l=>l.trim().replace(/^\||\|$/g,'').split('|').map(c=>c.trim());while(i<lines.length){const l=lines[i];if(/^```/.test(l)){i++;const buf=[];while(i<lines.length&&!/^```/.test(lines[i])){buf.push(hlLine(lines[i]));i++}i++;out.push('<pre><code>'+buf.join('\n')+'</code></pre>');continue}const hm=l.match(/^(#{1,6})\s+(.*)$/);if(hm){const lv=hm[1].length;out.push('<h'+lv+'>'+mdInl(hm[2])+'</h'+lv+'>');i++;continue}if(/^\s*(-{3,}|\*{3,}|_{3,})\s*$/.test(l)){out.push('<hr>');i++;continue}if(/^\s*>\s?/.test(l)){const buf=[];while(i<lines.length&&/^\s*>\s?/.test(lines[i])){buf.push(mdInl(lines[i].replace(/^\s*>\s?/,'')));i++}out.push('<blockquote>'+buf.join('<br>')+'</blockquote>');continue}if(l.includes('|')&&i+1<lines.length&&/^\s*\|?[:\s-]+\|[:\s|-]*\|?\s*$/.test(lines[i+1])){const hd=splitRow(l);i+=2;let tbl='<div class="tbl-wrap"><table class="tbl"><thead><tr>'+hd.map(c=>'<th>'+mdInl(c)+'</th>').join('')+'</tr></thead><tbody>';while(i<lines.length&&lines[i].trim()&&lines[i].includes('|')){tbl+='<tr>'+splitRow(lines[i]).map(c=>'<td>'+mdInl(c)+'</td>').join('')+'</tr>';i++}out.push(tbl+'</tbody></table></div>');continue}if(/^\s*[-*+]\s+/.test(l)){let ul='<ul>';while(i<lines.length&&/^\s*[-*+]\s+/.test(lines[i])){let it=lines[i].replace(/^\s*[-*+]\s+/,'');const tm=it.match(/^\[( |x|X)\]\s+(.*)$/);if(tm)it='<input type="checkbox" disabled'+(tm[1]!==' '?' checked':'')+'> '+mdInl(tm[2]);else it=mdInl(it);ul+='<li>'+it+'</li>';i++}out.push(ul+'</ul>');continue}if(/^\s*\d+\.\s+/.test(l)){let ol='<ol>';while(i<lines.length&&/^\s*\d+\.\s+/.test(lines[i])){ol+='<li>'+mdInl(lines[i].replace(/^\s*\d+\.\s+/,''))+'</li>';i++}out.push(ol+'</ol>');continue}if(!l.trim()){i++;continue}const p=[];while(i<lines.length&&lines[i].trim()&&!/^(#{1,6}\s|```|>|[-*+]\s|\d+\.\s)/.test(lines[i])){p.push(mdInl(lines[i]));i++}out.push('<p>'+p.join('<br>')+'</p>')}return out.join('')}
function parseCsv(src,sep){const rows=[];let row=[],cur='',q=false;for(let i=0;i<src.length;i++){const c=src[i];if(q){if(c==='"'&&src[i+1]==='"'){cur+='"';i++}else if(c==='"')q=false;else cur+=c}else{if(c==='"')q=true;else if(c===sep){row.push(cur);cur=''}else if(c==='\n'||c==='\r'){if(c==='\r'&&src[i+1]==='\n')i++;row.push(cur);cur='';if(row.some(x=>x!==''))rows.push(row);row=[]}else cur+=c}}if(cur!==''||row.length){row.push(cur);rows.push(row)}return rows}
function renderTbl(src,sep){const rows=parseCsv(src,sep);if(!rows.length)return '<p>Empty file</p>';const hd=rows[0];let h='<div class="tbl-wrap"><table class="tbl"><thead><tr>'+hd.map(c=>'<th>'+escH(c)+'</th>').join('')+'</tr></thead><tbody>';for(let i=1;i<Math.min(rows.length,2000);i++){h+='<tr>'+rows[i].map(c=>'<td>'+escH(c)+'</td>').join('')+'</tr>'}return h+'</tbody></table></div>'}
if(kind==='md'){ren.className='md';ren.innerHTML=renderMd(raw);rawEl.style.display='none'}
else if(kind==='csv'||kind==='tsv'){ren.innerHTML=renderTbl(raw,kind==='tsv'?'\t':',');rawEl.style.display='none'}
else if(kind==='json'){let pretty=raw;try{pretty=JSON.stringify(JSON.parse(raw),null,2)}catch(_){}ren.innerHTML='<pre class="src">'+pretty.split('\n').map(hlLine).join('\n')+'</pre>';rawEl.style.display='none'}
else{rawEl.innerHTML=raw.split('\n').map(hlLine).join('\n')}
if(tog)tog.onclick=()=>{const sr=rawEl.style.display==='none';rawEl.style.display=sr?'':'none';ren.style.display=sr?'none':'';tog.textContent=sr?'Rendered':'Source'};
if(cpb)cpb.onclick=()=>{const done=()=>{const o=cpb.textContent;cpb.textContent='OK';setTimeout(()=>cpb.textContent=o,900)};if(navigator.clipboard&&window.isSecureContext)navigator.clipboard.writeText(raw).then(done);else{const a=document.createElement('textarea');a.value=raw;a.style.cssText='position:fixed;opacity:0';document.body.appendChild(a);a.select();try{document.execCommand('copy');done()}catch(_){}a.remove()}};
const root=document.documentElement,thm=document.getElementById('thm'),fsm=document.getElementById('fsm'),fsp=document.getElementById('fsp');
function curTheme(){const t=root.getAttribute('data-theme');if(t==='dark'||t==='light')return t;return window.matchMedia&&window.matchMedia('(prefers-color-scheme:dark)').matches?'dark':'light'}
function syncThm(){if(thm)thm.textContent=curTheme()==='dark'?'\u2600':'\u263E'}
syncThm();if(thm)thm.onclick=()=>{const nx=curTheme()==='dark'?'light':'dark';root.setAttribute('data-theme',nx);try{localStorage.setItem('pb_theme',nx)}catch(_){}syncThm()};
function adjFs(d){let v=15;try{v=parseInt(localStorage.getItem('pb_fs'),10)||15}catch(_){}v=Math.min(24,Math.max(12,v+d));root.style.setProperty('--fs',v+'px');try{localStorage.setItem('pb_fs',String(v))}catch(_){}}
if(fsm)fsm.onclick=()=>adjFs(-1);if(fsp)fsp.onclick=()=>adjFs(1);
})();</script></body></html>)pb");

    return out;
}

std::string render_help_page(std::string_view script_name) {
    std::string esc_script = html_escape(script_name);
    std::string perm_example = esc_script + (ends_with_sv(esc_script, "/") ? "id/42" : "?id=42");
    std::string perm_pattern = esc_script + (ends_with_sv(esc_script, "/") ? "id/&lt;id&gt;" : "?id=&lt;id&gt;");
    std::string help_path = esc_script + (ends_with_sv(esc_script, "/") ? "help" : "?help=1");

    std::string out;
    out.reserve(16384);

    out.append(R"pb(<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Help — pb</title><script>(function(){try{var d=document.documentElement,t=localStorage.getItem('pb_theme'),f=localStorage.getItem('pb_fs');if(t==='dark'||t==='light')d.setAttribute('data-theme',t);if(f)d.style.setProperty('--fs',Math.min(24,Math.max(12,parseInt(f,10)||15))+'px')}catch(_){}})();</script><style>)pb");
    out.append(R"pb(:root{--fs:15px;--bg:#fff;--fg:#111;--mut:#57606a;--bd:#d0d7de;--card:#f6f8fa;--acc:#0969da;--chip:#eaeef2})pb");
    out.append(R"pb(@media(prefers-color-scheme:dark){:root:not([data-theme=light]){--bg:#0d1117;--fg:#e6edf3;--mut:#8b949e;--bd:#30363d;--card:#161b22;--acc:#58a6ff;--chip:#21262d}})pb");
    out.append(R"pb(:root[data-theme=dark]{--bg:#0d1117;--fg:#e6edf3;--mut:#8b949e;--bd:#30363d;--card:#161b22;--acc:#58a6ff;--chip:#21262d})pb");
    out.append(R"pb(*{box-sizing:border-box}html,body{margin:0;padding:0;background:var(--bg);color:var(--fg);font:var(--fs)/1.55 system-ui,-apple-system,sans-serif})pb");
    out.append(R"pb(header{position:sticky;top:0;z-index:10;background:var(--bg);border-bottom:1px solid var(--bd);padding:5px 8px;display:flex;gap:6px;align-items:center;flex-wrap:wrap})pb");
    out.append(R"pb(.title{font:700 14px ui-monospace,monospace}.acts{margin-left:auto;display:flex;gap:4px;align-items:center})pb");
    out.append(R"pb(.btn{border:1px solid var(--bd);border-radius:4px;background:var(--chip);color:var(--fg);padding:4px 8px;font-size:12px;cursor:pointer;text-decoration:none;display:inline-flex;align-items:center})pb");
    out.append(R"pb(.btn:hover{border-color:var(--acc)})pb");
    out.append(R"pb(main{max-width:920px;margin:0 auto;padding:10px 8px 28px})pb");
    out.append(R"pb(.card{border:1px solid var(--bd);border-radius:5px;background:var(--card);padding:12px 16px;margin-bottom:10px})pb");
    out.append(R"pb(h1{font-size:1.45em;margin:0 0 .25em;line-height:1.25}h2{font-size:1.15em;margin:0 0 .45em;padding-bottom:.2em;border-bottom:1px solid var(--bd)}h3{font-size:1em;margin:.7em 0 .25em})pb");
    out.append(R"pb(p{margin:.35em 0}.mut{color:var(--mut);font-size:.92em}ul{margin:.3em 0;padding-left:1.4em}li{margin:.2em 0})pb");
    out.append(R"pb(code{font:calc(var(--fs) - 1px) ui-monospace,SFMono-Regular,Menlo,monospace;background:var(--chip);padding:1px 4px;border-radius:3px})pb");
    out.append(R"pb(pre{margin:.45em 0;padding:8px 10px;background:var(--bg);border:1px solid var(--bd);border-radius:4px;overflow:auto;font:calc(var(--fs) - 1.5px)/1.45 ui-monospace,SFMono-Regular,Menlo,monospace})pb");
    out.append(R"pb(pre code{background:none;padding:0;font:inherit})pb");
    out.append(R"pb(kbd{font:11.5px ui-monospace,SFMono-Regular,Menlo,monospace;background:var(--bg);border:1px solid var(--bd);border-bottom-width:2px;border-radius:3px;padding:1px 5px})pb");
    out.append(R"pb(.tbl-wrap{overflow:auto;border:1px solid var(--bd);border-radius:4px;margin:.45em 0})pb");
    out.append(R"pb(.tbl{border-collapse:collapse;width:100%;font:calc(var(--fs) - 1.5px)/1.4 system-ui,-apple-system,sans-serif})pb");
    out.append(R"pb(.tbl th,.tbl td{border:1px solid var(--bd);padding:4px 8px;text-align:left;vertical-align:top}.tbl thead th{background:var(--chip);font-weight:600}.tbl tbody tr:nth-child(even){background:var(--bg)})pb");
    out.append(R"pb(a{color:var(--acc);text-decoration:none}a:hover{text-decoration:underline})pb");
    out.append(R"pb(@media(max-width:600px){main{padding:8px 6px 20px}.card{padding:10px 11px}})</style></head><body>)pb");

    out.append("<header><a class=\"btn\" href=\"");
    out.append(esc_script);
    out.append("\">&larr; pb</a><span class=\"title\">Help &amp; Examples</span><span class=\"acts\">");
    out.append("<button type=\"button\" class=\"btn\" id=\"fsm\" title=\"Smaller font\">A-</button>");
    out.append("<button type=\"button\" class=\"btn\" id=\"fsp\" title=\"Larger font\">A+</button>");
    out.append("<button type=\"button\" class=\"btn\" id=\"thm\" title=\"Toggle dark/light mode\">&#9680;</button>");
    out.append("</span></header><main>");

    out.append("<section class=\"card\">");
    out.append("<h1>pincast (<code>pb</code>)</h1>");
    out.append("<p>A fast, compact, self-hosted pastebin for sharing messages, links, code, screenshots, and files across your devices. Entries are stored in SQLite with FTS5 prefix search and kept until explicitly deleted.</p>");
    out.append("<p class=\"mut\">This instance is served at <code>");
    out.append(esc_script);
    out.append("</code> (help: <code>");
    out.append(help_path);
    out.append("</code>).</p></section>");

    out.append("<section class=\"card\"><h2>Web UI</h2><ul>");
    out.append("<li><strong>Post text or links:</strong> Type into the compose box at the top and click <strong>Post</strong> (or press <kbd>Ctrl</kbd>/<kbd>Cmd</kbd>+<kbd>Enter</kbd>). A bare <code>http://</code> or <code>https://</code> URL is automatically classified as a link.</li>");
    out.append("<li><strong>Files &amp; screenshots:</strong> Use the file picker, drag and drop files onto the compose box, or paste a screenshot from the clipboard (<kbd>Ctrl</kbd>/<kbd>Cmd</kbd>+<kbd>V</kbd>). Multiple files can be attached to a single post.</li>");
    out.append("<li><strong>Search &amp; filter:</strong> Use the sticky search bar for SQLite FTS5 prefix matching across entry text, filenames, and host labels, or search an exact entry with <code>#42</code>. Filter chips narrow by <strong>All</strong>, <strong>Text</strong>, <strong>Links</strong>, <strong>Files</strong>, or <strong>&#9733;</strong>.</li>");
    out.append("<li><strong>Previews:</strong> Markdown posts and <code>.md</code> files render with an <strong>MD</strong>/<strong>Src</strong> toggle. <code>.csv</code>/<code>.tsv</code> render as scrollable tables, <code>.json</code> is pretty-printed, and source/config/diff files get syntax highlighting. Images, audio, video, and PDFs preview inline.</li>");
    out.append("<li><strong>Actions:</strong> Every entry supports <strong>&#9734;/&#9733;</strong> bookmarking, <strong>QR</strong> (offline SVG QR code for the permalink, or target URL for links), <strong>Copy</strong>, <strong>Raw</strong>, and <strong>Del</strong>.</li>");
    out.append("</ul></section>");

    out.append("<section class=\"card\"><h2>Keyboard Shortcuts</h2>");
    out.append("<div class=\"tbl-wrap\"><table class=\"tbl\"><thead><tr><th>Key</th><th>Action</th></tr></thead><tbody>");
    out.append("<tr><td><kbd>/</kbd></td><td>Focus the search box</td></tr>");
    out.append("<tr><td><kbd>n</kbd></td><td>Focus the compose textarea</td></tr>");
    out.append("<tr><td><kbd>Ctrl</kbd> / <kbd>Cmd</kbd> + <kbd>Enter</kbd></td><td>Submit the current post</td></tr>");
    out.append("<tr><td><kbd>Esc</kbd></td><td>Close the QR modal or blur the active input</td></tr>");
    out.append("</tbody></table></div></section>");

    out.append("<section class=\"card\"><h2>CLI Helper (<code>bloop</code>)</h2>");
    out.append("<p>Configure your instance URL once:</p>");
    out.append("<pre><code>mkdir -p ~/.config/bloop\n");
    out.append("echo \"https://&lt;your-host&gt;");
    out.append(esc_script);
    out.append("\" &gt; ~/.config/bloop/url</code></pre>");
    out.append("<p>Common commands:</p>");
    out.append("<pre><code>cmd | bloop                     # post stdin\n");
    out.append("bloop \"quick message\"           # post text\n");
    out.append("bloop https://example.com       # post a link\n");
    out.append("bloop shot.png spec.md          # upload multiple files\n");
    out.append("bloop -m \"logs\" a.log b.log     # upload files with a note\n");
    out.append("bloop -l 10                     # list latest 10 entries\n");
    out.append("bloop -s \"caddy deploy\"         # FTS5 prefix search\n");
    out.append("bloop -g 42                     # fetch raw entry / first file\n");
    out.append("bloop -S 42                     # toggle star on entry #42\n");
    out.append("bloop -d 42                     # delete entry #42</code></pre></section>");

    out.append("<section class=\"card\"><h2>HTTP / CGI API</h2>");
    out.append("<div class=\"tbl-wrap\"><table class=\"tbl\"><thead><tr><th>Request</th><th>Description</th></tr></thead><tbody>");
    out.append("<tr><td><code>GET ");
    out.append(esc_script);
    out.append("</code></td><td>Front page (<code>?q=</code> search, <code>?f=all|text|link|file|starred</code>, <code>?limit=N</code>)</td></tr>");
    out.append("<tr><td><code>GET ");
    out.append(perm_pattern);
    out.append("</code></td><td>Permalink view for a single entry</td></tr>");
    out.append("<tr><td><code>GET ");
    out.append(esc_script);
    out.append("?raw=&lt;id&gt;</code></td><td>Raw entry text or first uploaded file (download)</td></tr>");
    out.append("<tr><td><code>GET ");
    out.append(esc_script);
    out.append("?view=&lt;id&gt;</code></td><td>Raw entry text or first file inline (safe MIME allowlist)</td></tr>");
    out.append("<tr><td><code>GET ");
    out.append(esc_script);
    out.append("?file=&lt;fid&gt;</code></td><td>Download file (<code>&amp;inline=1</code> for media/PDF, <code>&amp;preview=1</code> for MD/CSV/JSON/code)</td></tr>");
    out.append("<tr><td><code>GET ");
    out.append(esc_script);
    out.append("?format=json</code></td><td>JSON listing for scripting</td></tr>");
    out.append("<tr><td><code>GET ");
    out.append(help_path);
    out.append("</code></td><td>This help page</td></tr>");
    out.append("<tr><td><code>POST ");
    out.append(esc_script);
    out.append("</code></td><td>Create entry (urlencoded or multipart; add <code>?format=text</code> or <code>?format=json</code>)</td></tr>");
    out.append("<tr><td><code>POST ");
    out.append(esc_script);
    out.append("?action=star</code></td><td>Toggle star (<code>id=&lt;id&gt;</code>)</td></tr>");
    out.append("<tr><td><code>POST ");
    out.append(esc_script);
    out.append("?action=delete</code></td><td>Delete entry and its stored files (<code>id=&lt;id&gt;</code>)</td></tr>");
    out.append("</tbody></table></div>");
    out.append("<h3><code>curl</code> examples</h3>");
    out.append("<pre><code># Post text and print the new entry ID\n");
    out.append("curl -fsS -X POST -d \"text=hello+world&amp;host=devbox\" \\\n");
    out.append("  \"https://&lt;your-host&gt;");
    out.append(esc_script);
    out.append("?format=text\"\n\n");
    out.append("# Upload a file with an optional note\n");
    out.append("curl -fsS -X POST -F \"host=devbox\" -F \"text=build log\" \\\n");
    out.append("  -F \"file=@build.log\" \"https://&lt;your-host&gt;");
    out.append(esc_script);
    out.append("?format=json\"\n\n");
    out.append("# Search and list as JSON\n");
    out.append("curl -fsS \"https://&lt;your-host&gt;");
    out.append(esc_script);
    out.append("?format=json&amp;q=deploy&amp;limit=10\"\n\n");
    out.append("# Fetch raw entry, star, or delete\n");
    out.append("curl -fsS \"https://&lt;your-host&gt;");
    out.append(esc_script);
    out.append("?raw=42\"\n");
    out.append("curl -fsS -X POST -d \"id=42\" \"https://&lt;your-host&gt;");
    out.append(esc_script);
    out.append("?action=star&amp;format=json\"\n");
    out.append("curl -fsS -X POST -d \"id=42\" \"https://&lt;your-host&gt;");
    out.append(esc_script);
    out.append("?action=delete&amp;format=json\"\n\n");
    out.append("# Permalink\n");
    out.append("https://&lt;your-host&gt;");
    out.append(perm_example);
    out.append("</code></pre></section>");

    out.append("<section class=\"card\"><h2>Host Labels &amp; Config</h2><ul>");
    out.append("<li><code>PASTEBIN_DATA_DIR</code> — directory for <code>pastebin.db</code>, <code>files/</code>, and optional <code>hosts.txt</code> (default: <code>$HOME/appdata/pastebin</code>).</li>");
    out.append("<li><code>PASTEBIN_MAX_BYTES</code> — maximum POST body size in bytes (default: <code>52428800</code> / 50 MiB).</li>");
    out.append("<li><code>hosts.txt</code> — optional IP-to-label map (<code>&lt;ip&gt; &lt;label&gt;</code> per line) used when no explicit host label or Tailscale header is present.</li>");
    out.append("</ul></section>");

    out.append("</main><script>(function(){");
    out.append(R"pb(const root=document.documentElement,thm=document.getElementById('thm'),fsm=document.getElementById('fsm'),fsp=document.getElementById('fsp');
function curTheme(){const t=root.getAttribute('data-theme');if(t==='dark'||t==='light')return t;return window.matchMedia&&window.matchMedia('(prefers-color-scheme:dark)').matches?'dark':'light'}
function syncThm(){if(thm)thm.textContent=curTheme()==='dark'?'\u2600':'\u263E'}
syncThm();if(thm)thm.onclick=()=>{const nx=curTheme()==='dark'?'light':'dark';root.setAttribute('data-theme',nx);try{localStorage.setItem('pb_theme',nx)}catch(_){}syncThm()};
function adjFs(d){let v=15;try{v=parseInt(localStorage.getItem('pb_fs'),10)||15}catch(_){}v=Math.min(24,Math.max(12,v+d));root.style.setProperty('--fs',v+'px');try{localStorage.setItem('pb_fs',String(v))}catch(_){}}
if(fsm)fsm.onclick=()=>adjFs(-1);if(fsp)fsp.onclick=()=>adjFs(1);
})();</script></body></html>)pb");

    return out;
}

} // namespace pastebin
