#include "Json.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

const std::string kEmptyString;

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    std::optional<Json> ParseRoot(std::string& error) {
        SkipWhitespace();
        auto value = ParseValue(0);
        if (!value) {
            error = error_;
            return std::nullopt;
        }
        SkipWhitespace();
        if (pos_ != text_.size()) {
            error = "unexpected trailing characters at byte " + std::to_string(pos_);
            return std::nullopt;
        }
        return value;
    }

private:
    std::string_view text_;
    size_t pos_ = 0;
    std::string error_;

    bool Fail(const std::string& message) {
        if (error_.empty()) {
            error_ = message + " at byte " + std::to_string(pos_);
        }
        return false;
    }

    void SkipWhitespace() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    std::optional<Json> ParseValue(int depth) {
        if (depth > 64) {
            Fail("nesting is too deep");
            return std::nullopt;
        }
        SkipWhitespace();
        if (pos_ >= text_.size()) {
            Fail("unexpected end of input");
            return std::nullopt;
        }
        const char c = text_[pos_];
        switch (c) {
            case '{':
                return ParseObject(depth + 1);
            case '[':
                return ParseArray(depth + 1);
            case '"': {
                auto str = ParseString();
                if (!str) {
                    return std::nullopt;
                }
                return Json(std::move(*str));
            }
            case 't':
                if (text_.substr(pos_, 4) == "true") {
                    pos_ += 4;
                    return Json(true);
                }
                Fail("invalid literal");
                return std::nullopt;
            case 'f':
                if (text_.substr(pos_, 5) == "false") {
                    pos_ += 5;
                    return Json(false);
                }
                Fail("invalid literal");
                return std::nullopt;
            case 'n':
                if (text_.substr(pos_, 4) == "null") {
                    pos_ += 4;
                    return Json(nullptr);
                }
                Fail("invalid literal");
                return std::nullopt;
            default:
                if (c == '-' || (c >= '0' && c <= '9')) {
                    return ParseNumber();
                }
                Fail("unexpected character");
                return std::nullopt;
        }
    }

    std::optional<Json> ParseObject(int depth) {
        ++pos_;  // {
        Json::Object object;
        SkipWhitespace();
        if (pos_ < text_.size() && text_[pos_] == '}') {
            ++pos_;
            return Json(std::move(object));
        }
        for (;;) {
            SkipWhitespace();
            if (pos_ >= text_.size() || text_[pos_] != '"') {
                Fail("expected object key string");
                return std::nullopt;
            }
            auto key = ParseString();
            if (!key) {
                return std::nullopt;
            }
            SkipWhitespace();
            if (pos_ >= text_.size() || text_[pos_] != ':') {
                Fail("expected ':'");
                return std::nullopt;
            }
            ++pos_;
            auto value = ParseValue(depth);
            if (!value) {
                return std::nullopt;
            }
            object.insert_or_assign(std::move(*key), std::move(*value));
            SkipWhitespace();
            if (pos_ >= text_.size()) {
                Fail("unterminated object");
                return std::nullopt;
            }
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == '}') {
                ++pos_;
                return Json(std::move(object));
            }
            Fail("expected ',' or '}'");
            return std::nullopt;
        }
    }

    std::optional<Json> ParseArray(int depth) {
        ++pos_;  // [
        Json::Array array;
        SkipWhitespace();
        if (pos_ < text_.size() && text_[pos_] == ']') {
            ++pos_;
            return Json(std::move(array));
        }
        for (;;) {
            auto value = ParseValue(depth);
            if (!value) {
                return std::nullopt;
            }
            array.push_back(std::move(*value));
            SkipWhitespace();
            if (pos_ >= text_.size()) {
                Fail("unterminated array");
                return std::nullopt;
            }
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == ']') {
                ++pos_;
                return Json(std::move(array));
            }
            Fail("expected ',' or ']'");
            return std::nullopt;
        }
    }

    static void AppendUtf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    static int HexDigit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    bool ParseHex4(uint32_t& value) {
        if (pos_ + 4 > text_.size()) {
            return Fail("incomplete unicode escape");
        }
        value = 0;
        for (int i = 0; i < 4; ++i) {
            const int digit = HexDigit(text_[pos_ + static_cast<size_t>(i)]);
            if (digit < 0) {
                return Fail("invalid unicode escape");
            }
            value = (value << 4) | static_cast<uint32_t>(digit);
        }
        pos_ += 4;
        return true;
    }

    std::optional<std::string> ParseString() {
        ++pos_;  // opening quote
        std::string out;
        while (pos_ < text_.size()) {
            const unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"') {
                return out;
            }
            if (c < 0x20) {
                Fail("control character in string");
                return std::nullopt;
            }
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (pos_ >= text_.size()) {
                Fail("unterminated escape");
                return std::nullopt;
            }
            const char esc = text_[pos_++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!ParseHex4(cp)) {
                        return std::nullopt;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (pos_ + 2 > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u') {
                            Fail("missing low surrogate");
                            return std::nullopt;
                        }
                        pos_ += 2;
                        uint32_t low = 0;
                        if (!ParseHex4(low)) {
                            return std::nullopt;
                        }
                        if (low < 0xDC00 || low > 0xDFFF) {
                            Fail("invalid low surrogate");
                            return std::nullopt;
                        }
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        Fail("unexpected low surrogate");
                        return std::nullopt;
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default:
                    Fail("unknown escape sequence");
                    return std::nullopt;
            }
        }
        Fail("unterminated string");
        return std::nullopt;
    }

    std::optional<Json> ParseNumber() {
        const size_t start = pos_;
        if (text_[pos_] == '-') {
            ++pos_;
        }
        if (pos_ >= text_.size()) {
            Fail("invalid number");
            return std::nullopt;
        }
        if (text_[pos_] == '0') {
            ++pos_;
        } else if (text_[pos_] >= '1' && text_[pos_] <= '9') {
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                ++pos_;
            }
        } else {
            Fail("invalid number");
            return std::nullopt;
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') {
                Fail("invalid number fraction");
                return std::nullopt;
            }
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                ++pos_;
            }
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
                ++pos_;
            }
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') {
                Fail("invalid number exponent");
                return std::nullopt;
            }
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                ++pos_;
            }
        }
        const std::string_view token = text_.substr(start, pos_ - start);
        double value = 0.0;
        const auto result = std::from_chars(token.data(), token.data() + token.size(), value);
        if (result.ec != std::errc{} || result.ptr != token.data() + token.size()) {
            Fail("invalid number");
            return std::nullopt;
        }
        return Json(value);
    }
};

}  // namespace

std::string JsonEscape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (const unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buffer[8];
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(c));
                    out += buffer;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

Json Json::MakeObject() {
    Json value;
    value.value_ = Object{};
    return value;
}

Json Json::MakeArray() {
    Json value;
    value.value_ = Array{};
    return value;
}

bool Json::AsBool(bool fallback) const {
    if (const bool* b = std::get_if<bool>(&value_)) {
        return *b;
    }
    return fallback;
}

double Json::AsNumber(double fallback) const {
    if (const double* n = std::get_if<double>(&value_)) {
        return *n;
    }
    return fallback;
}

int Json::AsInt(int fallback) const {
    if (const double* n = std::get_if<double>(&value_)) {
        return static_cast<int>(std::lround(*n));
    }
    return fallback;
}

const std::string& Json::AsString() const {
    if (const std::string* s = std::get_if<std::string>(&value_)) {
        return *s;
    }
    return kEmptyString;
}

std::string Json::AsString(std::string_view fallback) const {
    if (const std::string* s = std::get_if<std::string>(&value_)) {
        return *s;
    }
    return std::string(fallback);
}

bool Json::Has(std::string_view key) const {
    return Find(key) != nullptr;
}

const Json* Json::Find(std::string_view key) const {
    const auto* object = std::get_if<Object>(&value_);
    if (object == nullptr) {
        return nullptr;
    }
    const auto it = object->find(std::string(key));
    return it == object->end() ? nullptr : &it->second;
}

void Json::Set(const std::string& key, Json value) {
    if (!IsObject()) {
        value_ = Object{};
    }
    std::get<Object>(value_).insert_or_assign(key, std::move(value));
}

void Json::Push(Json value) {
    if (!IsArray()) {
        value_ = Array{};
    }
    std::get<Array>(value_).push_back(std::move(value));
}

std::string Json::Dump(int indent) const {
    std::string out;
    DumpTo(out, indent, 0);
    return out;
}

void Json::DumpTo(std::string& out, int indent, int depth) const {
    if (IsNull()) {
        out += "null";
    } else if (const bool* b = std::get_if<bool>(&value_)) {
        out += *b ? "true" : "false";
    } else if (const double* n = std::get_if<double>(&value_)) {
        char buffer[64];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), *n, std::chars_format::general);
        if (result.ec == std::errc{}) {
            out.append(buffer, result.ptr);
        } else {
            out += "0";
        }
    } else if (const std::string* s = std::get_if<std::string>(&value_)) {
        out.push_back('"');
        out += JsonEscape(*s);
        out.push_back('"');
    } else if (const Array* array = std::get_if<Array>(&value_)) {
        out.push_back('[');
        for (size_t i = 0; i < array->size(); ++i) {
            if (i != 0) {
                out.push_back(',');
            }
            if (indent > 0) {
                out.push_back('\n');
                out.append(static_cast<size_t>((depth + 1) * indent), ' ');
            }
            (*array)[i].DumpTo(out, indent, depth + 1);
        }
        if (indent > 0 && !array->empty()) {
            out.push_back('\n');
            out.append(static_cast<size_t>(depth * indent), ' ');
        }
        out.push_back(']');
    } else if (const Object* object = std::get_if<Object>(&value_)) {
        out.push_back('{');
        bool first = true;
        for (const auto& [key, value] : *object) {
            if (!first) {
                out.push_back(',');
            }
            first = false;
            if (indent > 0) {
                out.push_back('\n');
                out.append(static_cast<size_t>((depth + 1) * indent), ' ');
            }
            out.push_back('"');
            out += JsonEscape(key);
            out += indent > 0 ? "\": " : "\":";
            value.DumpTo(out, indent, depth + 1);
        }
        if (indent > 0 && !object->empty()) {
            out.push_back('\n');
            out.append(static_cast<size_t>(depth * indent), ' ');
        }
        out.push_back('}');
    }
}

std::optional<Json> Json::Parse(std::string_view text, std::string* error) {
    Parser parser(text);
    std::string localError;
    auto value = parser.ParseRoot(localError);
    if (!value && error != nullptr) {
        *error = localError;
    }
    return value;
}
