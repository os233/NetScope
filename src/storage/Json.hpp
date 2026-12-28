#pragma once
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace netscope::storage {

class Json {
public:
    using Object = std::map<std::string, Json>;
    using Array = std::vector<Json>;
    using Value = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;

    Json() : value_(nullptr) {}
    Json(std::nullptr_t) : value_(nullptr) {}
    Json(bool v) : value_(v) {}
    Json(int v) : value_(static_cast<double>(v)) {}
    Json(long long v) : value_(static_cast<double>(v)) {}
    Json(double v) : value_(v) {}
    Json(std::string v) : value_(std::move(v)) {}
    Json(const char* v) : value_(std::string(v)) {}
    Json(Array v) : value_(std::move(v)) {}
    Json(Object v) : value_(std::move(v)) {}

    bool is_null() const noexcept { return std::holds_alternative<std::nullptr_t>(value_); }
    bool is_bool() const noexcept { return std::holds_alternative<bool>(value_); }
    bool is_number() const noexcept { return std::holds_alternative<double>(value_); }
    bool is_string() const noexcept { return std::holds_alternative<std::string>(value_); }
    bool is_array() const noexcept { return std::holds_alternative<Array>(value_); }
    bool is_object() const noexcept { return std::holds_alternative<Object>(value_); }

    bool as_bool(bool fallback = false) const;
    double as_number(double fallback = 0.0) const;
    std::string as_string(std::string fallback = {}) const;
    const Array& as_array() const;
    const Object& as_object() const;
    Json& operator[](const std::string& key);
    const Json* find(const std::string& key) const;
    void push_back(Json v);

    const Value& raw_value() const noexcept { return value_; }
    std::string dump() const;
    static std::optional<Json> parse(const std::string& text);

private:
    Value value_;
};

} // namespace netscope::storage
