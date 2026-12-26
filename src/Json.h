#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// Small dependency-free JSON DOM used for the user settings file.
class Json {
public:
    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json>;

    Json() : value_(nullptr) {}
    Json(std::nullptr_t) : value_(nullptr) {}
    Json(bool value) : value_(value) {}
    Json(int value) : value_(static_cast<double>(value)) {}
    Json(double value) : value_(value) {}
    Json(const char* value) : value_(std::string(value)) {}
    Json(std::string value) : value_(std::move(value)) {}

    explicit Json(Array value) : value_(std::move(value)) {}
    explicit Json(Object value) : value_(std::move(value)) {}

    static Json MakeObject();
    static Json MakeArray();

    bool IsNull() const { return std::holds_alternative<std::nullptr_t>(value_); }
    bool IsBool() const { return std::holds_alternative<bool>(value_); }
    bool IsNumber() const { return std::holds_alternative<double>(value_); }
    bool IsString() const { return std::holds_alternative<std::string>(value_); }
    bool IsArray() const { return std::holds_alternative<Array>(value_); }
    bool IsObject() const { return std::holds_alternative<Object>(value_); }

    bool AsBool(bool fallback = false) const;
    double AsNumber(double fallback = 0.0) const;
    int AsInt(int fallback = 0) const;
    const std::string& AsString() const;
    std::string AsString(std::string_view fallback) const;

    bool Has(std::string_view key) const;
    const Json* Find(std::string_view key) const;

    // Mutating helpers for object/array nodes.
    void Set(const std::string& key, Json value);
    void Push(Json value);

    std::string Dump(int indent = 2) const;
    static std::optional<Json> Parse(std::string_view text, std::string* error = nullptr);

private:
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> value_;

    void DumpTo(std::string& out, int indent, int depth) const;
};

std::string JsonEscape(std::string_view text);
