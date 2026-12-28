#include "Json.hpp"
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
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
                std::ostringstream ss;
                ss.precision(10);
                ss << x;
                out += ss.str();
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
        skip();
        auto v = parse_value();
        if (!v) return std::nullopt;
        skip();
        if (pos_ != s_.size()) return std::nullopt;
        return v;
    }
private:
    void skip() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }
    std::optional<Json> parse_value() {
        skip();
        if (pos_ >= s_.size()) return std::nullopt;
        char c = s_[pos_];
        if (c == '"') {
            auto str = parse_string();
            if (!str) return std::nullopt;
            return Json(std::move(*str));
        }
        if (c == '{') return parse_object();
        if (c == '[') return parse_array();
        if (s_.compare(pos_, 4, "true") == 0) { pos_ += 4; return Json(true); }
        if (s_.compare(pos_, 5, "false") == 0) { pos_ += 5; return Json(false); }
        if (s_.compare(pos_, 4, "null") == 0) { pos_ += 4; return Json(nullptr); }
        return parse_number();
    }
    std::optional<std::string> parse_string() {
        if (pos_ >= s_.size() || s_[pos_] != '"') return std::nullopt;
        ++pos_;
        std::string out;
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return out;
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
                case 'u': {
                    if (pos_ + 4 > s_.size()) return std::nullopt;
                    unsigned code = 0;
                    for (int i = 0; i < 4; ++i) {
                        char h = s_[pos_++];
                        code <<= 4;
                        if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
                        else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
                        else return std::nullopt;
                    }
                    if (code < 0x80) out.push_back(static_cast<char>(code));
                    else out += "?";
                    break;
                }
                default: return std::nullopt;
            }
        }
        return std::nullopt;
    }
    std::optional<Json> parse_number() {
        std::size_t begin = pos_;
        if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (begin == pos_) return std::nullopt;
        try {
            return Json(std::stod(s_.substr(begin, pos_ - begin)));
        } catch (...) {
            return std::nullopt;
        }
    }
    std::optional<Json> parse_array() {
        ++pos_; // [
        Json::Array arr;
        skip();
        if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return Json(std::move(arr)); }
        for (;;) {
            auto v = parse_value();
            if (!v) return std::nullopt;
            arr.push_back(std::move(*v));
            skip();
            if (pos_ >= s_.size()) return std::nullopt;
            if (s_[pos_] == ']') { ++pos_; return Json(std::move(arr)); }
            if (s_[pos_] != ',') return std::nullopt;
            ++pos_;
        }
    }
    std::optional<Json> parse_object() {
        ++pos_; // {
        Json::Object obj;
        skip();
        if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return Json(std::move(obj)); }
        for (;;) {
            auto key = parse_string();
            if (!key) return std::nullopt;
            skip();
            if (pos_ >= s_.size() || s_[pos_] != ':') return std::nullopt;
            ++pos_;
            auto v = parse_value();
            if (!v) return std::nullopt;
            obj[std::move(*key)] = std::move(*v);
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
    dump_value(value_, out);
    return out;
}

std::optional<Json> Json::parse(const std::string& text) {
    return Parser(text).parse();
}

} // namespace netscope::storage
