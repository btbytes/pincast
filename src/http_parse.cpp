#include "http_parse.hpp"

#include <cstring>

namespace pastebin {

uint8_t ascii_lower_byte(uint8_t b) {
    return (b >= 'A' && b <= 'Z') ? static_cast<uint8_t>(b + 32) : b;
}

std::string ascii_lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(ascii_lower_byte(c)));
    }
    return out;
}

std::optional<uint8_t> hex_val(uint8_t b) {
    if (b >= '0' && b <= '9') return static_cast<uint8_t>(b - '0');
    if (b >= 'A' && b <= 'F') return static_cast<uint8_t>(b - 'A' + 10);
    if (b >= 'a' && b <= 'f') return static_cast<uint8_t>(b - 'a' + 10);
    return std::nullopt;
}

std::string percent_decode(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        unsigned char b = static_cast<unsigned char>(s[i]);
        if (b == '+') {
            out.push_back(' ');
            ++i;
        } else if (b == '%' && i + 2 < n) {
            auto h1 = hex_val(static_cast<uint8_t>(s[i + 1]));
            auto h2 = hex_val(static_cast<uint8_t>(s[i + 2]));
            if (h1 && h2) {
                out.push_back(static_cast<char>((*h1 << 4) | *h2));
                i += 3;
            } else {
                out.push_back(static_cast<char>(b));
                ++i;
            }
        } else {
            out.push_back(static_cast<char>(b));
            ++i;
        }
    }
    return out;
}

std::string percent_encode_component(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char b : s) {
        bool unreserved = (b >= 'A' && b <= 'Z') ||
                          (b >= 'a' && b <= 'z') ||
                          (b >= '0' && b <= '9') ||
                          b == '-' || b == '_' || b == '.' || b == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(b));
        } else {
            out.push_back('%');
            out.push_back(kHex[(b >> 4) & 0x0F]);
            out.push_back(kHex[b & 0x0F]);
        }
    }
    return out;
}

std::string trim_ascii_ws(std::string_view s) {
    size_t start = 0;
    while (start < s.size()) {
        unsigned char b = static_cast<unsigned char>(s[start]);
        if (b == ' ' || b == '\t' || b == '\r' || b == '\n') ++start;
        else break;
    }
    size_t end = s.size();
    while (end > start) {
        unsigned char b = static_cast<unsigned char>(s[end - 1]);
        if (b == ' ' || b == '\t' || b == '\r' || b == '\n') --end;
        else break;
    }
    return std::string(s.substr(start, end - start));
}

std::string strip_quotes(std::string_view s) {
    std::string t = trim_ascii_ws(s);
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') {
        return t.substr(1, t.size() - 2);
    }
    return t;
}

std::vector<FormField> parse_urlencoded(std::string_view raw) {
    std::vector<FormField> fields;
    if (raw.empty()) return fields;
    size_t start = 0;
    while (start <= raw.size()) {
        size_t amp = raw.find('&', start);
        size_t end = (amp == std::string_view::npos) ? raw.size() : amp;
        std::string_view part = raw.substr(start, end - start);
        if (!part.empty()) {
            size_t eq = part.find('=');
            std::string_view k = (eq == std::string_view::npos) ? part : part.substr(0, eq);
            std::string_view v = (eq == std::string_view::npos) ? std::string_view{} : part.substr(eq + 1);
            fields.push_back(FormField{percent_decode(k), percent_decode(v)});
        }
        if (amp == std::string_view::npos) break;
        start = amp + 1;
    }
    return fields;
}

std::optional<std::string> field_get(const std::vector<FormField>& fields, std::string_view name) {
    for (const auto& f : fields) {
        if (f.name == name) return f.value;
    }
    return std::nullopt;
}

std::string field_get_or(const std::vector<FormField>& fields, std::string_view name, std::string_view fallback) {
    if (auto v = field_get(fields, name)) return *v;
    return std::string(fallback);
}

std::optional<size_t> find_bytes(
    const uint8_t* haystack, size_t hlen,
    size_t start,
    const uint8_t* needle, size_t nlen
) {
    if (nlen == 0) {
        if (start <= hlen) return start;
        return std::nullopt;
    }
    if (start > hlen || nlen > hlen - start) return std::nullopt;
    const uint8_t first = needle[0];
    const size_t limit = hlen - nlen + 1;
    for (size_t i = start; i < limit; ++i) {
        if (haystack[i] == first && std::memcmp(haystack + i, needle, nlen) == 0) {
            return i;
        }
    }
    return std::nullopt;
}

std::optional<std::string> extract_header_param(std::string_view header_val, std::string_view param_name) {
    std::string target = ascii_lower(param_name);
    size_t start = 0;
    while (start <= header_val.size()) {
        size_t semi = header_val.find(';', start);
        size_t end = (semi == std::string_view::npos) ? header_val.size() : semi;
        std::string part = trim_ascii_ws(header_val.substr(start, end - start));
        size_t eq = part.find('=');
        if (eq != std::string::npos) {
            std::string k = ascii_lower(trim_ascii_ws(std::string_view(part).substr(0, eq)));
            if (k == target) {
                return strip_quotes(std::string_view(part).substr(eq + 1));
            }
        }
        if (semi == std::string_view::npos) break;
        start = semi + 1;
    }
    return std::nullopt;
}

std::optional<std::string> extract_boundary(std::string_view content_type) {
    std::string lower = ascii_lower(content_type);
    if (!lower.contains("multipart/form-data")) {
        return std::nullopt;
    }
    auto b = extract_header_param(content_type, "boundary");
    if (!b || b->empty()) return std::nullopt;
    return b;
}

MultipartData parse_multipart(const std::vector<uint8_t>& body, std::string_view boundary) {
    MultipartData result;
    std::string delim = "--";
    delim.append(boundary);
    const auto* dp = reinterpret_cast<const uint8_t*>(delim.data());
    const size_t dlen = delim.size();

    static constexpr uint8_t kCrlfCrlf[4] = {'\r', '\n', '\r', '\n'};
    static constexpr uint8_t kLfLf[2] = {'\n', '\n'};

    const uint8_t* bp = body.data();
    const size_t blen = body.size();

    auto pos_opt = find_bytes(bp, blen, 0, dp, dlen);
    if (!pos_opt) return result;
    size_t pos = *pos_opt;

    while (true) {
        size_t after = pos + dlen;
        if (after >= blen) break;
        // Closing boundary "--"
        if (after + 1 < blen && bp[after] == '-' && bp[after + 1] == '-') break;

        // Skip CRLF or LF after boundary
        size_t hdr_start = after;
        if (hdr_start + 1 < blen && bp[hdr_start] == '\r' && bp[hdr_start + 1] == '\n') {
            hdr_start += 2;
        } else if (hdr_start < blen && bp[hdr_start] == '\n') {
            hdr_start += 1;
        } else {
            break;
        }

        // Find end of headers (prefer CRLFCRLF before LFLF)
        size_t hdr_end = 0;
        size_t data_start = 0;
        auto crlf_pos = find_bytes(bp, blen, hdr_start, kCrlfCrlf, 4);
        auto lf_pos = find_bytes(bp, blen, hdr_start, kLfLf, 2);
        if (crlf_pos && (!lf_pos || *crlf_pos < *lf_pos)) {
            hdr_end = *crlf_pos;
            data_start = *crlf_pos + 4;
        } else if (lf_pos) {
            hdr_end = *lf_pos;
            data_start = *lf_pos + 2;
        } else {
            break;
        }

        // Find next boundary
        auto next_opt = find_bytes(bp, blen, data_start, dp, dlen);
        if (!next_opt) break;
        size_t next_pos = *next_opt;

        // Trim preceding CRLF or LF right before next boundary
        size_t data_end = next_pos;
        if (data_end >= data_start + 2 && bp[data_end - 2] == '\r' && bp[data_end - 1] == '\n') {
            data_end -= 2;
        } else if (data_end >= data_start + 1 && bp[data_end - 1] == '\n') {
            data_end -= 1;
        }

        std::string_view headers_str(reinterpret_cast<const char*>(bp + hdr_start), hdr_end - hdr_start);
        std::string field_name;
        std::string filename;
        bool has_filename = false;
        std::string part_ct = "application/octet-stream";

        size_t ls = 0;
        while (ls <= headers_str.size()) {
            size_t nl = headers_str.find('\n', ls);
            size_t le = (nl == std::string_view::npos) ? headers_str.size() : nl;
            std::string line = trim_ascii_ws(headers_str.substr(ls, le - ls));
            if (!line.empty()) {
                size_t colon = line.find(':');
                if (colon != std::string::npos) {
                    std::string hname = ascii_lower(trim_ascii_ws(std::string_view(line).substr(0, colon)));
                    std::string hval = trim_ascii_ws(std::string_view(line).substr(colon + 1));
                    if (hname == "content-disposition") {
                        if (auto n = extract_header_param(hval, "name")) field_name = *n;
                        if (auto fn = extract_header_param(hval, "filename")) {
                            filename = *fn;
                            has_filename = true;
                        }
                    } else if (hname == "content-type" && !hval.empty()) {
                        part_ct = hval;
                    }
                }
            }
            if (nl == std::string_view::npos) break;
            ls = nl + 1;
        }

        if (has_filename && !filename.empty()) {
            std::vector<uint8_t> fdata;
            if (data_end > data_start) {
                fdata.assign(bp + data_start, bp + data_end);
            }
            result.files.push_back(UploadFile{
                std::move(field_name),
                std::move(filename),
                std::move(part_ct),
                std::move(fdata),
            });
        } else if (!field_name.empty()) {
            std::string val(reinterpret_cast<const char*>(bp + data_start), data_end - data_start);
            result.fields.push_back(FormField{std::move(field_name), std::move(val)});
        }

        pos = next_pos;
    }

    return result;
}

} // namespace pastebin
