#include "Json.hpp"
#include <charconv>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace netscope::storage {

bool Json::as_bool(bool fallback) const {
    return is_bool() ? std::get<bool>(value_) : fallback;
}
double Json::as_number(double fallback) const {
    return is_number() ? std::get<double>(value_) : fallback;
}
std::string Json::as_string(std::string fallback) const {
    return is_string() ? std::get<std::string>(value_) : std::move(fallback);
}
const Json::Array& Json::as_array() const {
    static const Array empty;
    return is_array() ? std::get<Array>(value_) : empty;
}
const Json::Object& Json::as_object() const {
    static const Object empty;
    return is_object() ? std::get<Object>(value_) : empty;
}
Json& Json::operator[](const std::string& key) {
    if (!is_object()) value_ = Object{};
    return std::get<Object>(value_)[key];
}
const Json* Json::find(const std::string& key) const {
    if (!is_object()) return nullptr;
    const auto& obj = std::get<Object>(value_);
    auto it = obj.find(key);
    return it == obj.end() ? nullptr : &it->second;
}
void Json::push_back(Json v) {
    if (!is_array()) value_ = Array{};
    std::get<Array>(value_).push_back(std::move(v));
}

namespace {

void dump_string(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

void dump_value(const Json::Value& v, std::string& out) {
    std::visit([&](const auto& x) {
        using T = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<T, std::nullptr_t>) {
            out += "null";
        } else if constexpr (std::is_same_v<T, bool>) {
            out += x ? "true" : "false";
        } else if constexpr (std::is_same_v<T, double>) {
            if (!std::isfinite(x)) out += "null";
            else {
                char buf[64];
                const auto [end, error] = std::to_chars(buf, buf + sizeof(buf), x, std::chars_format::general);
                if (error != std::errc{}) throw std::length_error("JSON number buffer exceeded");
                out.append(buf, end);
            }
        } else if constexpr (std::is_same_v<T, std::string>) {
            dump_string(x, out);
        } else if constexpr (std::is_same_v<T, Json::Array>) {
            out.push_back('[');
            for (std::size_t i = 0; i < x.size(); ++i) {
                if (i) out.push_back(',');
                dump_value(x[i].raw_value(), out);
            }
            out.push_back(']');
        } else {
            out.push_back('{');
            bool first = true;
            for (const auto& [k, val] : x) {
                if (!first) out.push_back(',');
                first = false;
                dump_string(k, out);
                out.push_back(':');
                dump_value(val.raw_value(), out);
            }
            out.push_back('}');
        }
    }, v);
}

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}
    std::optional<Json> parse() {
        auto v = parse_value(0);
        if (!v) return std::nullopt;
        skip();
        if (pos_ != s_.size()) return std::nullopt;
        return v;
    }
private:
    void skip() {
        while (pos_ < s_.size()) {
            const char c = s_[pos_];
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return;
            ++pos_;
        }
    }
    std::optional<Json> parse_value(unsigned depth) {
        skip();
        if (pos_ >= s_.size()) return std::nullopt;
        char c = s_[pos_];
        if (c == '"') {
            auto str = parse_string();
            if (!str) return std::nullopt;
            return Json(std::move(*str));
        }
        if (c == '{' || c == '[') {
            if (depth >= 64) return std::nullopt;
            return c == '{' ? parse_object(depth + 1) : parse_array(depth + 1);
        }
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number();
        if (s_.compare(pos_, 4, "true") == 0) { pos_ += 4; return Json(true); }
        if (s_.compare(pos_, 5, "false") == 0) { pos_ += 5; return Json(false); }
        if (s_.compare(pos_, 4, "null") == 0) { pos_ += 4; return Json(nullptr); }
        return std::nullopt;
    }
    bool hex_quad(unsigned& value) {
        if (s_.size() - pos_ < 4) return false;
        const char* start = s_.data() + pos_;
        const auto [end, error] = std::from_chars(start, start + 4, value, 16);
        if (error != std::errc{} || end != start + 4) return false;
        pos_ += 4;
        return true;
    }
    bool read_escape(std::string& out) {
        unsigned code = 0;
        if (!hex_quad(code)) return false;
        if (code >= 0xD800 && code <= 0xDBFF) {
            if (s_.compare(pos_, 2, "\\u") != 0) return false;
            pos_ += 2;
            unsigned low = 0;
            if (!hex_quad(low) || low < 0xDC00 || low > 0xDFFF) return false;
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        } else if (code >= 0xDC00 && code <= 0xDFFF) {
            return false;
        }
        if (code < 0x80) {
            out.push_back(static_cast<char>(code));
        } else {
            if (code < 0x800) {
                out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            } else {
                if (code < 0x10000) {
                    out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                } else {
                    out.push_back(static_cast<char>(0xF0 | (code >> 18)));
                    out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
                }
                out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            }
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
        return true;
    }
    bool read_utf8(unsigned char lead, std::string& out) {
        if (lead < 0xC2 || lead > 0xF4) return false;
        const unsigned count = lead < 0xE0 ? 1u : lead < 0xF0 ? 2u : 3u;
        if (s_.size() - pos_ < count) return false;
        unsigned code = lead & (0x3Fu >> count);
        for (unsigned i = 0; i < count; ++i) {
            const auto next = static_cast<unsigned char>(s_[pos_ + i]);
            if ((next & 0xC0) != 0x80) return false;
            code = (code << 6) | (next & 0x3F);
        }
        if ((count == 2 && code < 0x800) || (count == 3 && code < 0x10000) ||
            (code >= 0xD800 && code <= 0xDFFF) || code > 0x10FFFF) return false;
        out.append(s_, pos_ - 1, count + 1);
        pos_ += count;
        return true;
    }
    std::optional<std::string> parse_string() {
        if (pos_ >= s_.size() || s_[pos_] != '"') return std::nullopt;
        ++pos_;
        std::string out;
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return out;
            const auto byte = static_cast<unsigned char>(c);
            if (byte < 0x20) return std::nullopt;
            if (byte >= 0x80) {
                if (!read_utf8(byte, out)) return std::nullopt;
                continue;
            }
            if (c != '\\') { out.push_back(c); continue; }
            if (pos_ >= s_.size()) return std::nullopt;
            char e = s_[pos_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'u':
                    if (!read_escape(out)) return std::nullopt;
                    break;
                default: return std::nullopt;
            }
        }
        return std::nullopt;
    }
    bool digits() {
        const auto start = pos_;
        while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        return pos_ != start;
    }
    std::optional<Json> parse_number() {
        const auto begin = pos_;
        if (s_[pos_] == '-') ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '0') ++pos_;
        else if (!digits()) return std::nullopt;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (!digits()) return std::nullopt;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (!digits()) return std::nullopt;
        }
        double value = 0;
        const char* end = s_.data() + pos_;
        const auto result = std::from_chars(s_.data() + begin, end, value);
        if (result.ec != std::errc{} || result.ptr != end) return std::nullopt;
        return Json(value);
    }
    std::optional<Json> parse_array(unsigned depth) {
        ++pos_; // [
        Json::Array arr;
        skip();
        if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return Json(std::move(arr)); }
        for (;;) {
            auto v = parse_value(depth);
            if (!v) return std::nullopt;
            arr.push_back(std::move(*v));
            skip();
            if (pos_ >= s_.size()) return std::nullopt;
            if (s_[pos_] == ']') { ++pos_; return Json(std::move(arr)); }
            if (s_[pos_] != ',') return std::nullopt;
            ++pos_;
        }
    }
    std::optional<Json> parse_object(unsigned depth) {
        ++pos_; // {
        Json::Object obj;
        skip();
        if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return Json(std::move(obj)); }
        for (;;) {
            skip();
            auto key = parse_string();
            if (!key) return std::nullopt;
            skip();
            if (pos_ >= s_.size() || s_[pos_] != ':') return std::nullopt;
            ++pos_;
            auto v = parse_value(depth);
            if (!v) return std::nullopt;
            if (!obj.emplace(std::move(*key), std::move(*v)).second) return std::nullopt;
            skip();
            if (pos_ >= s_.size()) return std::nullopt;
            if (s_[pos_] == '}') { ++pos_; return Json(std::move(obj)); }
            if (s_[pos_] != ',') return std::nullopt;
            ++pos_;
        }
    }
    const std::string& s_;
    std::size_t pos_ = 0;
};

} // namespace

std::string Json::dump() const {
    std::string out;
    if (is_object()) out.reserve(512);
    dump_value(value_, out);
    return out;
}

std::optional<Json> Json::parse(const std::string& text) {
    return Parser(text).parse();
}

} // namespace netscope::storage
