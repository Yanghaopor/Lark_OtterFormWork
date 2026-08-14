#pragma once
// ============================================================
//  OpenAIResponses — OpenAI Responses API 前置依赖（header-only）
//
//  设计边界：
//   1. 不依赖 Otter 或编辑器 UI；应用通过本头文件的 C++ API 调用 AI。
//   2. 内置 JSON 与 WinHTTP，避免给当前 C++20/Windows 工程再引第三方库。
//   3. 支持文本 Responses、JSON Schema 输出、SSE、Function tools 自动循环、
//      内存 LRU 缓存与服务端/预估 token 统计。
//   4. API key 只保存在 ClientConfig 内存中，绝不写日志、落盘或参与缓存键。
// ============================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iomanip>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace Otter::AI
{

// ============================================================
//  通用错误与 Result
// ============================================================
struct ApiError
{
    int         httpStatus = 0;
    std::string code;
    std::string type;
    std::string message;
    std::string param;

    bool empty() const
    {
        return httpStatus == 0 && code.empty() && type.empty()
            && message.empty() && param.empty();
    }
};

template<typename T>
struct Result
{
    bool     ok = false;
    T        value;
    ApiError error;
};

// ============================================================
//  轻量 UTF-8 JSON
//
//  Object 使用 std::map，天然保证输出顺序稳定；缓存键可直接基于
//  stringify() 的结果做 SHA-256。
// ============================================================
class JsonValue
{
public:
    enum class Type : uint8_t
    {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object
    };

    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue, std::less<>>;

    JsonValue() : value_(std::nullptr_t{}) {}
    JsonValue(std::nullptr_t) : value_(std::nullptr_t{}) {}
    JsonValue(bool value) : value_(value) {}
    JsonValue(int value) : value_(static_cast<double>(value)) {}
    JsonValue(int64_t value) : value_(static_cast<double>(value)) {}
    JsonValue(double value) : value_(value) {}
    JsonValue(const char* value) : value_(std::string(value ? value : "")) {}
    JsonValue(const std::string& value) : value_(value) {}
    JsonValue(std::string&& value) : value_(std::move(value)) {}
    JsonValue(const Array& value) : value_(value) {}
    JsonValue(Array&& value) : value_(std::move(value)) {}
    JsonValue(const Object& value) : value_(value) {}
    JsonValue(Object&& value) : value_(std::move(value)) {}

    static JsonValue array()
    {
        return JsonValue(Array());
    }

    static JsonValue object()
    {
        return JsonValue(Object());
    }

    Type type() const
    {
        if (std::holds_alternative<std::nullptr_t>(value_)) return Type::Null;
        if (std::holds_alternative<bool>(value_)) return Type::Bool;
        if (std::holds_alternative<double>(value_)) return Type::Number;
        if (std::holds_alternative<std::string>(value_)) return Type::String;
        if (std::holds_alternative<Array>(value_)) return Type::Array;
        return Type::Object;
    }

    bool is_null() const { return type() == Type::Null; }
    bool is_bool() const { return type() == Type::Bool; }
    bool is_number() const { return type() == Type::Number; }
    bool is_string() const { return type() == Type::String; }
    bool is_array() const { return type() == Type::Array; }
    bool is_object() const { return type() == Type::Object; }

    bool boolean(bool fallback = false) const
    {
        const bool* value = std::get_if<bool>(&value_);
        return value ? *value : fallback;
    }

    double number(double fallback = 0.0) const
    {
        const double* value = std::get_if<double>(&value_);
        return value ? *value : fallback;
    }

    int64_t integer(int64_t fallback = 0) const
    {
        const double* value = std::get_if<double>(&value_);
        if (!value || !std::isfinite(*value)) return fallback;
        if (*value > static_cast<double>(std::numeric_limits<int64_t>::max())) return fallback;
        if (*value < static_cast<double>(std::numeric_limits<int64_t>::min())) return fallback;
        return static_cast<int64_t>(*value);
    }

    const std::string& string() const
    {
        static const std::string kEmpty;
        const std::string* value = std::get_if<std::string>(&value_);
        return value ? *value : kEmpty;
    }

    const Array& array_items() const
    {
        static const Array kEmpty;
        const Array* value = std::get_if<Array>(&value_);
        return value ? *value : kEmpty;
    }

    const Object& object_items() const
    {
        static const Object kEmpty;
        const Object* value = std::get_if<Object>(&value_);
        return value ? *value : kEmpty;
    }

    Array& array_items()
    {
        if (!is_array()) value_ = Array();
        return std::get<Array>(value_);
    }

    Object& object_items()
    {
        if (!is_object()) value_ = Object();
        return std::get<Object>(value_);
    }

    JsonValue& operator[](const std::string& key)
    {
        return object_items()[key];
    }

    const JsonValue* find(const std::string& key) const
    {
        if (!is_object()) return nullptr;
        const Object& object = object_items();
        Object::const_iterator it = object.find(key);
        return it == object.end() ? nullptr : &it->second;
    }

    void push_back(const JsonValue& value)
    {
        array_items().push_back(value);
    }

    void push_back(JsonValue&& value)
    {
        array_items().push_back(std::move(value));
    }

    std::string stringify() const;

private:
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> value_;
};

struct JsonParseResult
{
    bool        ok = false;
    JsonValue   value;
    std::string error;
    size_t      offset = 0u;
};

namespace detail
{

inline void append_utf8_code_point(std::string& out, uint32_t cp)
{
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

inline bool is_json_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline void append_json_string(std::string& out, const std::string& text)
{
    static const char* kHex = "0123456789abcdef";
    out.push_back('"');
    for (size_t i = 0u; i < text.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20u) {
                out += "\\u00";
                out.push_back(kHex[(c >> 4) & 0x0Fu]);
                out.push_back(kHex[c & 0x0Fu]);
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
}

inline void append_json_value(std::string& out, const JsonValue& value)
{
    switch (value.type()) {
    case JsonValue::Type::Null:
        out += "null";
        return;
    case JsonValue::Type::Bool:
        out += value.boolean() ? "true" : "false";
        return;
    case JsonValue::Type::Number:
    {
        double number = value.number();
        if (!std::isfinite(number)) { out += "null"; return; }
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream << std::setprecision(std::numeric_limits<double>::max_digits10) << number;
        std::string text = stream.str();
        if (text == "-0") text = "0";
        out += text;
        return;
    }
    case JsonValue::Type::String:
        append_json_string(out, value.string());
        return;
    case JsonValue::Type::Array:
    {
        out.push_back('[');
        const JsonValue::Array& array = value.array_items();
        for (size_t i = 0u; i < array.size(); ++i) {
            if (i > 0u) out.push_back(',');
            append_json_value(out, array[i]);
        }
        out.push_back(']');
        return;
    }
    case JsonValue::Type::Object:
    {
        out.push_back('{');
        const JsonValue::Object& object = value.object_items();
        bool first = true;
        for (JsonValue::Object::const_iterator it = object.begin(); it != object.end(); ++it) {
            if (!first) out.push_back(',');
            first = false;
            append_json_string(out, it->first);
            out.push_back(':');
            append_json_value(out, it->second);
        }
        out.push_back('}');
        return;
    }
    }
}

class JsonParser
{
public:
    explicit JsonParser(std::string_view source) : source_(source) {}

    JsonParseResult parse()
    {
        JsonParseResult result;
        skip_space();
        if (!parse_value(result.value, 0u)) {
            result.error = error_;
            result.offset = pos_;
            return result;
        }
        skip_space();
        if (pos_ != source_.size()) {
            result.error = "JSON value 后存在多余字符";
            result.offset = pos_;
            return result;
        }
        result.ok = true;
        result.offset = pos_;
        return result;
    }

private:
    static constexpr size_t kMaxDepth = 128u;

    void skip_space()
    {
        while (pos_ < source_.size() && is_json_space(source_[pos_])) ++pos_;
    }

    bool fail(const char* message)
    {
        if (error_.empty()) error_ = message;
        return false;
    }

    bool parse_value(JsonValue& out, size_t depth)
    {
        if (depth > kMaxDepth) return fail("JSON 嵌套层级超过上限");
        if (pos_ >= source_.size()) return fail("JSON 输入意外结束");

        char c = source_[pos_];
        if (c == 'n') return parse_literal("null", JsonValue(), out);
        if (c == 't') return parse_literal("true", JsonValue(true), out);
        if (c == 'f') return parse_literal("false", JsonValue(false), out);
        if (c == '"') {
            std::string string;
            if (!parse_string(string)) return false;
            out = JsonValue(std::move(string));
            return true;
        }
        if (c == '[') return parse_array(out, depth + 1u);
        if (c == '{') return parse_object(out, depth + 1u);
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number(out);
        return fail("JSON 值类型无效");
    }

    bool parse_literal(const char* literal, const JsonValue& value, JsonValue& out)
    {
        size_t length = std::strlen(literal);
        if (source_.substr(pos_, length) != literal) return fail("JSON 字面量无效");
        pos_ += length;
        out = value;
        return true;
    }

    bool parse_hex4(uint32_t& out)
    {
        if (pos_ + 4u > source_.size()) return fail("JSON Unicode 转义不完整");
        uint32_t value = 0u;
        for (int i = 0; i < 4; ++i) {
            char c = source_[pos_++];
            uint32_t part = 0u;
            if (c >= '0' && c <= '9') part = static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') part = static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') part = static_cast<uint32_t>(c - 'A' + 10);
            else return fail("JSON Unicode 转义包含非法十六进制字符");
            value = (value << 4u) | part;
        }
        out = value;
        return true;
    }

    bool parse_string(std::string& out)
    {
        if (pos_ >= source_.size() || source_[pos_] != '"') return fail("JSON 字符串缺少引号");
        ++pos_;
        out.clear();

        while (pos_ < source_.size()) {
            unsigned char c = static_cast<unsigned char>(source_[pos_++]);
            if (c == '"') return true;
            if (c < 0x20u) return fail("JSON 字符串包含控制字符");
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                continue;
            }

            if (pos_ >= source_.size()) return fail("JSON 转义序列不完整");
            char escape = source_[pos_++];
            switch (escape) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u':
            {
                uint32_t first = 0u;
                if (!parse_hex4(first)) return false;
                if (first >= 0xD800u && first <= 0xDBFFu) {
                    if (pos_ + 2u > source_.size() || source_[pos_] != '\\' || source_[pos_ + 1u] != 'u') {
                        return fail("JSON 高代理项缺少低代理项");
                    }
                    pos_ += 2u;
                    uint32_t second = 0u;
                    if (!parse_hex4(second)) return false;
                    if (second < 0xDC00u || second > 0xDFFFu) return fail("JSON 代理项对无效");
                    uint32_t codePoint = 0x10000u + ((first - 0xD800u) << 10u) + (second - 0xDC00u);
                    append_utf8_code_point(out, codePoint);
                } else if (first >= 0xDC00u && first <= 0xDFFFu) {
                    return fail("JSON 出现孤立低代理项");
                } else {
                    append_utf8_code_point(out, first);
                }
                break;
            }
            default:
                return fail("JSON 转义字符无效");
            }
        }
        return fail("JSON 字符串未闭合");
    }

    bool parse_array(JsonValue& out, size_t depth)
    {
        ++pos_;
        JsonValue::Array array;
        skip_space();
        if (pos_ < source_.size() && source_[pos_] == ']') {
            ++pos_;
            out = JsonValue(std::move(array));
            return true;
        }

        while (true) {
            skip_space();
            JsonValue value;
            if (!parse_value(value, depth)) return false;
            array.push_back(std::move(value));
            skip_space();
            if (pos_ >= source_.size()) return fail("JSON 数组未闭合");
            char separator = source_[pos_++];
            if (separator == ']') break;
            if (separator != ',') return fail("JSON 数组缺少逗号");
        }

        out = JsonValue(std::move(array));
        return true;
    }

    bool parse_object(JsonValue& out, size_t depth)
    {
        ++pos_;
        JsonValue::Object object;
        skip_space();
        if (pos_ < source_.size() && source_[pos_] == '}') {
            ++pos_;
            out = JsonValue(std::move(object));
            return true;
        }

        while (true) {
            skip_space();
            std::string key;
            if (!parse_string(key)) return false;
            skip_space();
            if (pos_ >= source_.size() || source_[pos_] != ':') return fail("JSON 对象缺少冒号");
            ++pos_;
            skip_space();
            JsonValue value;
            if (!parse_value(value, depth)) return false;
            object[key] = std::move(value);
            skip_space();
            if (pos_ >= source_.size()) return fail("JSON 对象未闭合");
            char separator = source_[pos_++];
            if (separator == '}') break;
            if (separator != ',') return fail("JSON 对象缺少逗号");
        }

        out = JsonValue(std::move(object));
        return true;
    }

    bool parse_number(JsonValue& out)
    {
        size_t begin = pos_;
        if (source_[pos_] == '-') ++pos_;
        if (pos_ >= source_.size()) return fail("JSON 数字不完整");

        if (source_[pos_] == '0') {
            ++pos_;
        } else if (source_[pos_] >= '1' && source_[pos_] <= '9') {
            while (pos_ < source_.size() && source_[pos_] >= '0' && source_[pos_] <= '9') ++pos_;
        } else {
            return fail("JSON 数字整数部分无效");
        }

        if (pos_ < source_.size() && source_[pos_] == '.') {
            ++pos_;
            size_t digits = pos_;
            while (pos_ < source_.size() && source_[pos_] >= '0' && source_[pos_] <= '9') ++pos_;
            if (digits == pos_) return fail("JSON 数字小数部分无效");
        }

        if (pos_ < source_.size() && (source_[pos_] == 'e' || source_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < source_.size() && (source_[pos_] == '+' || source_[pos_] == '-')) ++pos_;
            size_t digits = pos_;
            while (pos_ < source_.size() && source_[pos_] >= '0' && source_[pos_] <= '9') ++pos_;
            if (digits == pos_) return fail("JSON 数字指数部分无效");
        }

        std::string number(source_.substr(begin, pos_ - begin));
        char* end = nullptr;
        double parsed = std::strtod(number.c_str(), &end);
        if (end != number.c_str() + number.size() || !std::isfinite(parsed)) return fail("JSON 数字超出范围");
        out = JsonValue(parsed);
        return true;
    }

    std::string_view source_;
    size_t           pos_ = 0u;
    std::string      error_;
};

// 小型 SHA-256，实现只用于本地缓存键，避免额外 bcrypt 依赖。
class Sha256
{
public:
    Sha256()
    {
        state_[0] = 0x6a09e667u;
        state_[1] = 0xbb67ae85u;
        state_[2] = 0x3c6ef372u;
        state_[3] = 0xa54ff53au;
        state_[4] = 0x510e527fu;
        state_[5] = 0x9b05688cu;
        state_[6] = 0x1f83d9abu;
        state_[7] = 0x5be0cd19u;
    }

    void update(const unsigned char* data, size_t size)
    {
        if (!data || size == 0u) return;
        totalBytes_ += static_cast<uint64_t>(size);

        if (bufferSize_ > 0u) {
            size_t need = 64u - bufferSize_;
            size_t take = size < need ? size : need;
            std::memcpy(buffer_.data() + bufferSize_, data, take);
            bufferSize_ += take;
            data += take;
            size -= take;
            if (bufferSize_ == 64u) {
                transform(buffer_.data());
                bufferSize_ = 0u;
            }
        }

        while (size >= 64u) {
            transform(data);
            data += 64u;
            size -= 64u;
        }

        if (size > 0u) {
            std::memcpy(buffer_.data(), data, size);
            bufferSize_ = size;
        }
    }

    std::array<unsigned char, 32> finish()
    {
        uint64_t bits = totalBytes_ * 8u;
        buffer_[bufferSize_++] = 0x80u;
        if (bufferSize_ > 56u) {
            while (bufferSize_ < 64u) buffer_[bufferSize_++] = 0u;
            transform(buffer_.data());
            bufferSize_ = 0u;
        }
        while (bufferSize_ < 56u) buffer_[bufferSize_++] = 0u;
        for (int i = 7; i >= 0; --i) {
            buffer_[bufferSize_++] = static_cast<unsigned char>((bits >> (i * 8)) & 0xFFu);
        }
        transform(buffer_.data());
        bufferSize_ = 0u;

        std::array<unsigned char, 32> digest{};
        for (size_t i = 0u; i < 8u; ++i) {
            digest[i * 4u]     = static_cast<unsigned char>((state_[i] >> 24u) & 0xFFu);
            digest[i * 4u + 1] = static_cast<unsigned char>((state_[i] >> 16u) & 0xFFu);
            digest[i * 4u + 2] = static_cast<unsigned char>((state_[i] >> 8u) & 0xFFu);
            digest[i * 4u + 3] = static_cast<unsigned char>(state_[i] & 0xFFu);
        }
        return digest;
    }

private:
    static uint32_t rotate_right(uint32_t value, uint32_t bits)
    {
        return (value >> bits) | (value << (32u - bits));
    }

    static uint32_t read_be32(const unsigned char* data)
    {
        return (static_cast<uint32_t>(data[0]) << 24u)
             | (static_cast<uint32_t>(data[1]) << 16u)
             | (static_cast<uint32_t>(data[2]) << 8u)
             | static_cast<uint32_t>(data[3]);
    }

    void transform(const unsigned char* block)
    {
        static constexpr uint32_t k[64] = {
            0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
            0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
            0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
            0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
            0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
            0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
            0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
            0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
        };

        uint32_t w[64]{};
        for (size_t i = 0u; i < 16u; ++i) w[i] = read_be32(block + i * 4u);
        for (size_t i = 16u; i < 64u; ++i) {
            uint32_t s0 = rotate_right(w[i - 15u], 7u) ^ rotate_right(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
            uint32_t s1 = rotate_right(w[i - 2u], 17u) ^ rotate_right(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }

        uint32_t a = state_[0];
        uint32_t b = state_[1];
        uint32_t c = state_[2];
        uint32_t d = state_[3];
        uint32_t e = state_[4];
        uint32_t f = state_[5];
        uint32_t g = state_[6];
        uint32_t h = state_[7];

        for (size_t i = 0u; i < 64u; ++i) {
            uint32_t s1 = rotate_right(e, 6u) ^ rotate_right(e, 11u) ^ rotate_right(e, 25u);
            uint32_t choice = (e & f) ^ ((~e) & g);
            uint32_t temp1 = h + s1 + choice + k[i] + w[i];
            uint32_t s0 = rotate_right(a, 2u) ^ rotate_right(a, 13u) ^ rotate_right(a, 22u);
            uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
            uint32_t temp2 = s0 + majority;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::array<uint32_t, 8> state_{};
    std::array<unsigned char, 64> buffer_{};
    size_t   bufferSize_ = 0u;
    uint64_t totalBytes_ = 0u;
};

inline std::string sha256_hex(const std::string& text)
{
    static const char* kHex = "0123456789abcdef";
    Sha256 hash;
    hash.update(reinterpret_cast<const unsigned char*>(text.data()), text.size());
    std::array<unsigned char, 32> digest = hash.finish();
    std::string output;
    output.reserve(64u);
    for (size_t i = 0u; i < digest.size(); ++i) {
        output.push_back(kHex[(digest[i] >> 4u) & 0x0Fu]);
        output.push_back(kHex[digest[i] & 0x0Fu]);
    }
    return output;
}

} // namespace detail

inline std::string JsonValue::stringify() const
{
    std::string output;
    detail::append_json_value(output, *this);
    return output;
}

inline JsonParseResult parse_json(std::string_view source)
{
    detail::JsonParser parser(source);
    return parser.parse();
}

inline std::string canonical_json(const JsonValue& value)
{
    return value.stringify();
}

// ============================================================
//  Responses 请求、响应与 token 数据模型
// ============================================================
enum class CacheDisposition : uint8_t
{
    Disabled,
    Miss,
    Hit,
    Bypass
};

inline const char* cache_disposition_name(CacheDisposition value)
{
    switch (value) {
    case CacheDisposition::Disabled: return "disabled";
    case CacheDisposition::Miss:     return "miss";
    case CacheDisposition::Hit:      return "hit";
    case CacheDisposition::Bypass:   return "bypass";
    default:                         return "disabled";
    }
}

struct TokenUsage
{
    bool    available = false;
    int64_t inputTokens = 0;
    int64_t outputTokens = 0;
    int64_t totalTokens = 0;
    int64_t cachedInputTokens = 0;
    // 5.6+ 才有：本轮写入缓存的 token 数（按 1.25× 输入价计费）。
    // 排查"从不命中"时看这个 —— 它 > 0 说明写入在发生，命中失败是
    // 断点位置的问题，不是没写进去
    int64_t cacheWriteTokens = 0;
    int64_t reasoningTokens = 0;

    void add(const TokenUsage& other)
    {
        if (!other.available) return;
        available = true;
        inputTokens += other.inputTokens;
        outputTokens += other.outputTokens;
        totalTokens += other.totalTokens;
        cachedInputTokens += other.cachedInputTokens;
        cacheWriteTokens += other.cacheWriteTokens;
        reasoningTokens += other.reasoningTokens;
    }
};

struct TokenEstimate
{
    // 本地估算只用于请求前预算。精确值以 Responses 返回的 usage 为准。
    bool    approximate = true;
    int64_t inputTokens = 0;
    int64_t maxOutputTokens = 0;
};

struct InputMessage
{
    std::string role = "user";
    std::string content;

    // ── 缓存断点标记（具体序列化成什么由 CacheDialect 决定） ──
    //  置 true 表示"可复用前缀在这条消息处结束"。到底怎么落到 JSON 上
    //  取决于方言：
    //   - None           完全忽略，content 保持裸字符串
    //   - OpenAIExplicit content 展开成块数组，块上挂 prompt_cache_breakpoint
    //   - AnthropicStyle content 展开成块数组，块上挂 cache_control
    //
    //  ⚠ 只往 user / developer / system 这类走 input_text 的消息上挂。
    //  assistant 回复走 output_text，挂上去会 400。
    bool cacheBreakpoint = false;
};

// ── prompt_cache_options（仅 OpenAI GPT-5.6+ 认） ──
//  mode = "explicit"：关掉隐式断点，只有显式标记的块参与读写。
//  ttl 目前只支持 "30m"，语义是**最短存活**而非保留策略。
//  5.6+ 上旧的 prompt_cache_retention 已废弃，两者不要同时发。
//
//  ⚠ 这是 GPT-5.6+ 这一**代模型**的方言，与端点无关：第三方网关后面
//  的真 5.6 同样需要它。不认这个字段的服务（DeepSeek/GLM/Kimi 等自动
//  缓存的服务，以及只做透传的老网关）会 400 "Unsupported parameter"，
//  由 CacheDialect 控制发不发、并靠 400 逐级降级兜底。
struct PromptCacheOptions
{
    std::string mode = "explicit";
    std::string ttl  = "30m";
};

// ============================================================
//  缓存方言 —— 各家的 prompt 缓存机制并不统一
//
//  这个库连的是"OpenAI 兼容"端点，背后可能是任何模型。缓存这块
//  恰恰是兼容性最差的地方：
//
//   None          不发任何缓存专用参数。**默认，也是唯一到处都安全的
//                 选择。** DeepSeek / GLM / Kimi / OpenAI≤5.5 都是隐式
//                 自动缓存：只要请求前缀逐字节稳定就会命中，不需要、
//                 也不接受额外参数。多发就是 400。
//
//   OpenAIExplicit GPT-5.6 及以后（任何端点，含第三方网关）。5.6 起不再回退到
//                 最长匹配的未标记前缀，必须显式标断点，否则隐式断点
//                 落在每轮都变的最新提问上，永远写入却永远读不到。
//                 发 prompt_cache_options + prompt_cache_breakpoint。
//
//   AnthropicStyle Claude 与 Qwen 的显式标记：在内容块上挂
//                 cache_control:{type:"ephemeral"}。语义与 OpenAI 的
//                 断点相近但字段名完全不同。
//
//  ⚠ 决定性事实：**前缀稳定对所有方言都有效，且是唯一通用手段。**
//  显式方言只是在此之上多榨一点命中率。所以默认 None 不是妥协 ——
//  它在绝大多数端点上就是正确答案。
// ============================================================
enum class CacheDialect : uint8_t
{
    None = 0,
    OpenAIImplicit,   // OpenAI ≤5.5：自动缓存，但 retention 字段可用
    OpenAIExplicit,   // OpenAI 5.6+：必须显式标断点
    AnthropicStyle    // Claude / Qwen：cache_control ephemeral
};

inline const char* cache_dialect_name(CacheDialect value)
{
    switch (value) {
    case CacheDialect::OpenAIImplicit: return "openai-implicit";
    case CacheDialect::OpenAIExplicit: return "openai-explicit";
    case CacheDialect::AnthropicStyle: return "anthropic-style";
    default:                           return "none";
    }
}

// prompt_cache_key / prompt_cache_retention / prompt_cache_options 都是
// OpenAI 顶层字段，两种 OpenAI 方言下才发
inline bool dialect_sends_openai_fields(CacheDialect value)
{
    return value == CacheDialect::OpenAIImplicit
        || value == CacheDialect::OpenAIExplicit;
}

// 只有这两种方言认"断点"这个概念（字段名不同，语义相近）
inline bool dialect_sends_breakpoint(CacheDialect value)
{
    return value == CacheDialect::OpenAIExplicit
        || value == CacheDialect::AnthropicStyle;
}

struct FunctionTool
{
    std::string name;
    std::string description;
    JsonValue   parameters = JsonValue::object();
    bool        strict = false;
};

struct StructuredOutputSpec
{
    std::string name;
    JsonValue   schema = JsonValue::object();
    bool        strict = true;
};

struct ResponsesRequest
{
    // OpenAI Responses 要求调用方明确选择模型；本依赖不猜测默认值。
    std::string model;
    std::string instructions;
    std::string inputText;
    std::vector<InputMessage> messages;
    std::vector<FunctionTool> tools;
    // OpenAI 托管工具（例如 {"type":"web_search"}）。与本地 function
    // tools 分开保存，避免把没有 handler 的托管工具误送进本地工具循环。
    std::vector<JsonValue> hostedTools;

    std::string previousResponseId;
    JsonValue   toolChoice;             // null = 不发送；可传 "auto"、"required" 或对象
    JsonValue   metadata;               // null = 不发送；必须是 JSON object
    std::optional<StructuredOutputSpec> structuredOutput;
    std::optional<bool> store;
    std::optional<int> maxOutputTokens;
    std::optional<double> temperature;
    std::optional<double> topP;
    // ── 缓存相关 ──
    //  cacheDialect 决定下面这些字段发不发。默认 None = 只靠前缀稳定，
    //  不发任何缓存专用参数（唯一到处都安全的行为）
    CacheDialect cacheDialect = CacheDialect::None;
    // 分片路由键。OpenAI 认；多数兼容端点会忽略未知顶层字段，但
    //  严格的网关可能拒 —— 同样受 cacheDialect 控制
    std::string promptCacheKey;
    // 旧模型（OpenAI ≤5.5）的保留策略。5.6+ 已废弃
    std::string promptCacheRetention;
    // OpenAI 5.6+ 的显式缓存开关
    std::optional<PromptCacheOptions> promptCacheOptions;
    bool stream = false;

    // 推理强度（"思考强度"）。留空 = 不发送 reasoning 字段，交给服务端
    // 默认值；仅推理模型（如 gpt-5.x 系列）认这个参数，普通模型收到了
    // 通常直接忽略，不需要调用方先判断模型是否支持
    std::string reasoningEffort;

    // ============================================================
    //  要不要服务端把思考过程摘要一起流回来
    //
    //  推理模型默认**不**回传思考内容：raw CoT 不对外，只有请求
    //  reasoning.summary 才会拿到服务端生成的摘要（"auto"/"concise"/
    //  "detailed"）。不发这个字段就只有最终答案，UI 上永远等不到
    //  思考流。
    //
    //  ⚠ 与 reasoningEffort 独立：effort 决定想多久，summary 决定
    //  想的过程是否可见。只设 effort 不设 summary 是常见的"为什么
    //  没有思考过程"原因。
    //
    //  兼容端点差异很大：DeepSeek-R1 系列走自己的 reasoning_content
    //  增量、不认这个字段；不认的服务通常忽略未知子字段，所以发了
    //  也不至于 400。真被拒时由调用方决定是否重试。
    // ============================================================
    std::string reasoningSummary;

    bool has_text_input() const
    {
        return !inputText.empty() || !messages.empty();
    }

    std::string validate() const
    {
        if (model.empty()) return "ResponsesRequest.model 不能为空";
        if (!inputText.empty() && !messages.empty()) return "inputText 与 messages 不能同时设置";
        if (!metadata.is_null() && !metadata.is_object()) return "metadata 必须是 JSON object";
        if (!toolChoice.is_null() && !toolChoice.is_string() && !toolChoice.is_object()) {
            return "toolChoice 必须是字符串或 JSON object";
        }
        if (maxOutputTokens.has_value() && *maxOutputTokens <= 0) return "maxOutputTokens 必须大于 0";
        if (!reasoningEffort.empty()
            && reasoningEffort != "minimal" && reasoningEffort != "low"
            && reasoningEffort != "medium" && reasoningEffort != "high") {
            return "reasoningEffort 必须是 minimal/low/medium/high 之一";
        }
        if (!reasoningSummary.empty()
            && reasoningSummary != "auto" && reasoningSummary != "concise"
            && reasoningSummary != "detailed") {
            return "reasoningSummary 必须是 auto/concise/detailed 之一";
        }
        if (temperature.has_value() && !std::isfinite(*temperature)) return "temperature 不是有限数值";
        if (topP.has_value() && (!std::isfinite(*topP) || *topP <= 0.0 || *topP > 1.0)) {
            return "topP 必须在 (0, 1] 范围内";
        }
        if (structuredOutput.has_value()) {
            if (structuredOutput->name.empty()) return "StructuredOutputSpec.name 不能为空";
            if (!structuredOutput->schema.is_object()) return "StructuredOutputSpec.schema 必须是 JSON object";
        }

        std::map<std::string, bool, std::less<>> names;
        for (size_t i = 0u; i < tools.size(); ++i) {
            const FunctionTool& tool = tools[i];
            if (tool.name.empty()) return "Function tool 名称不能为空";
            if (!tool.parameters.is_object()) return "Function tool parameters 必须是 JSON object";
            if (names.find(tool.name) != names.end()) return "Function tool 名称不能重复";
            names[tool.name] = true;
        }
        for (size_t i = 0u; i < hostedTools.size(); ++i) {
            if (!hostedTools[i].is_object()) return "Hosted tool 必须是 JSON object";
            const JsonValue* type = hostedTools[i].find("type");
            if (!type || !type->is_string() || type->string().empty()) {
                return "Hosted tool.type 不能为空";
            }
        }

        for (size_t i = 0u; i < messages.size(); ++i) {
            if (messages[i].role.empty()) return "InputMessage.role 不能为空";
        }
        return std::string();
    }

    JsonValue to_json() const
    {
        JsonValue body = JsonValue::object();
        body["model"] = model;
        if (!instructions.empty()) body["instructions"] = instructions;

        if (!messages.empty()) {
            JsonValue input = JsonValue::array();
            for (size_t i = 0u; i < messages.size(); ++i) {
                JsonValue message = JsonValue::object();
                message["role"] = messages[i].role;

                // 断点标记只有在支持它的方言下才展开成块数组。不支持时
                // 保持裸字符串 —— 既避免未知字段被网关拒，也不无谓改变
                // 前缀字节（自动缓存的服务照样能命中）
                bool emitBreakpoint = messages[i].cacheBreakpoint
                    && dialect_sends_breakpoint(cacheDialect);

                if (emitBreakpoint) {
                    // 断点只能挂在内容块上，所以这条消息必须展开成
                    // content 数组而不是裸字符串
                    JsonValue block = JsonValue::object();
                    block["type"] = "input_text";
                    block["text"] = messages[i].content;

                    if (cacheDialect == CacheDialect::AnthropicStyle) {
                        JsonValue control = JsonValue::object();
                        control["type"] = "ephemeral";
                        block["cache_control"] = std::move(control);
                    } else {
                        JsonValue breakpoint = JsonValue::object();
                        breakpoint["mode"] = "explicit";
                        block["prompt_cache_breakpoint"] = std::move(breakpoint);
                    }

                    JsonValue content = JsonValue::array();
                    content.push_back(std::move(block));
                    message["content"] = std::move(content);
                } else {
                    message["content"] = messages[i].content;
                }
                input.push_back(std::move(message));
            }
            body["input"] = std::move(input);
        } else if (!inputText.empty()) {
            body["input"] = inputText;
        }

        if (!previousResponseId.empty()) body["previous_response_id"] = previousResponseId;
        if (!toolChoice.is_null()) body["tool_choice"] = toolChoice;
        if (!metadata.is_null()) body["metadata"] = metadata;
        if (store.has_value()) body["store"] = *store;
        if (maxOutputTokens.has_value()) body["max_output_tokens"] = *maxOutputTokens;
        if (temperature.has_value()) body["temperature"] = *temperature;
        if (topP.has_value()) body["top_p"] = *topP;
        // 缓存专用顶层字段只在 OpenAI 方言下发。兼容端点对未知参数
        // 的处理不一致：宽松的忽略，严格的直接 400
        // "Unsupported parameter: prompt_cache_options"（实测第三方
        // 网关就是这么拒的）。默认方言 None 一个都不发
        if (dialect_sends_openai_fields(cacheDialect)) {
            if (!promptCacheKey.empty()) body["prompt_cache_key"] = promptCacheKey;
            if (!promptCacheRetention.empty()) {
                body["prompt_cache_retention"] = promptCacheRetention;
            }
            if (promptCacheOptions.has_value()) {
                JsonValue options = JsonValue::object();
                if (!promptCacheOptions->mode.empty()) options["mode"] = promptCacheOptions->mode;
                if (!promptCacheOptions->ttl.empty()) options["ttl"] = promptCacheOptions->ttl;
                body["prompt_cache_options"] = std::move(options);
            }
        }
        if (stream) body["stream"] = true;
        // effort 与 summary 共用 reasoning 对象；只设了其中一个也要发，
        // 单独设 summary 是"用默认强度但要看思考过程"的合法组合
        if (!reasoningEffort.empty() || !reasoningSummary.empty()) {
            JsonValue reasoning = JsonValue::object();
            if (!reasoningEffort.empty()) reasoning["effort"] = reasoningEffort;
            if (!reasoningSummary.empty()) reasoning["summary"] = reasoningSummary;
            body["reasoning"] = std::move(reasoning);
        }

        if (!tools.empty() || !hostedTools.empty()) {
            JsonValue toolArray = JsonValue::array();
            for (size_t i = 0u; i < tools.size(); ++i) {
                JsonValue tool = JsonValue::object();
                tool["type"] = "function";
                tool["name"] = tools[i].name;
                if (!tools[i].description.empty()) tool["description"] = tools[i].description;
                tool["parameters"] = tools[i].parameters;
                if (tools[i].strict) tool["strict"] = true;
                toolArray.push_back(std::move(tool));
            }
            for (size_t i = 0u; i < hostedTools.size(); ++i) {
                toolArray.push_back(hostedTools[i]);
            }
            body["tools"] = std::move(toolArray);
        }

        if (structuredOutput.has_value()) {
            JsonValue format = JsonValue::object();
            format["type"] = "json_schema";
            format["name"] = structuredOutput->name;
            format["schema"] = structuredOutput->schema;
            format["strict"] = structuredOutput->strict;

            JsonValue text = JsonValue::object();
            text["format"] = std::move(format);
            body["text"] = std::move(text);
        }

        return body;
    }

    // 缓存键专用序列化：对话历史（input 数组）只保留最后一条 ——
    // 即触发本次回复的那句提问。
    //
    // 两种极端都验证过是错的：
    //  - 整段历史参与键值 → 同样的提问永远 miss（第二次问的时候
    //    历史已经变了，"重发同一句话应该命中"落空）
    //  - 完全剔除 input → 不同提问全部命中同一条缓存回复（实测
    //    "怎么问都是第一条回复"）
    // 取最后一条是两者的中点：同一句话重发 → 命中；不同的话 →
    // 正常 miss 拿新回复。同一句话在不同上下文里仍可能拿到同一
    // 条缓存回复，由 5 分钟 TTL 限制陈旧。
    // 注意非常量：object_items() 暴露的是 map 的可变引用
    JsonValue to_cache_key_json()
    {
        JsonValue body = to_json();
        JsonValue::Object& object = body.object_items();
        JsonValue::Object::iterator inputIt = object.find("input");
        if (inputIt != object.end() && inputIt->second.is_array()) {
            JsonValue::Array& input = inputIt->second.array_items();
            if (!input.empty()) {
                JsonValue last = input.back();   // 先拷到局部，赋值安全
                inputIt->second = std::move(last);
            }
        }
        return body;
    }
};

struct FunctionCall
{
    std::string callId;
    std::string name;
    std::string argumentsText;
    JsonValue   arguments;
    bool        argumentsValid = false;
};

struct UrlCitation
{
    std::string title;
    std::string url;
    int64_t startIndex = 0;
    int64_t endIndex = 0;
};

struct ResponsesResult
{
    bool        ok = false;
    ApiError    error;
    std::string responseId;
    std::string status;
    std::string model;
    std::string outputText;
    // 思考过程摘要（请求了 reasoning.summary 才有）。与 outputText 分开
    // 存：它不是回复正文，不能进对话历史、不参与结构化输出解析
    std::string reasoningText;
    std::vector<FunctionCall> functionCalls;
    bool        usedWebSearch = false;
    std::vector<UrlCitation> citations;
    JsonValue   raw;
    JsonValue   structuredOutput;
    bool        structuredOutputValid = false;
    TokenUsage  usage;                // 最后一轮的服务端 usage
    TokenUsage  aggregateUsage;       // 自动工具循环全部轮次的 usage 累积
    CacheDisposition cacheDisposition = CacheDisposition::Disabled;
    // 服务端拒过缓存参数、本次已自动降级重试
    bool        cacheParamsRejected = false;
    // 降级后最终生效的方言。调用方应记住它，后续请求直接用这一级，
    // 省掉每轮白费的 400 + 重试往返
    CacheDialect effectiveCacheDialect = CacheDialect::None;
    int         toolRounds = 0;
};

struct StreamEvent
{
    std::string type;
    std::string rawData;
    JsonValue   data;
    bool        dataValid = false;
};

using StreamCallback = std::function<bool(const StreamEvent& event)>;

namespace detail
{

inline const JsonValue* json_field(const JsonValue& object, const char* name)
{
    return object.find(std::string(name));
}

inline std::string json_string_field(const JsonValue& object, const char* name)
{
    const JsonValue* value = json_field(object, name);
    return value && value->is_string() ? value->string() : std::string();
}

inline int64_t json_integer_field(const JsonValue& object, const char* name)
{
    const JsonValue* value = json_field(object, name);
    return value && value->is_number() ? value->integer() : 0;
}

inline bool is_cjk_or_symbol_code_point(uint32_t cp)
{
    return (cp >= 0x2E80u && cp <= 0x9FFFu)
        || (cp >= 0xF900u && cp <= 0xFAFFu)
        || (cp >= 0xFF00u && cp <= 0xFFEFu)
        || (cp >= 0x1F000u && cp <= 0x1FAFFu);
}

inline bool next_utf8_code_point(const std::string& text, size_t& offset, uint32_t& outCodePoint,
                                 size_t& outBytes)
{
    if (offset >= text.size()) return false;
    unsigned char first = static_cast<unsigned char>(text[offset]);
    if (first < 0x80u) {
        outCodePoint = first;
        outBytes = 1u;
        ++offset;
        return true;
    }

    size_t count = 0u;
    uint32_t cp = 0u;
    if ((first & 0xE0u) == 0xC0u && first >= 0xC2u) { count = 2u; cp = first & 0x1Fu; }
    else if ((first & 0xF0u) == 0xE0u) { count = 3u; cp = first & 0x0Fu; }
    else if ((first & 0xF8u) == 0xF0u && first <= 0xF4u) { count = 4u; cp = first & 0x07u; }
    else {
        outCodePoint = first;
        outBytes = 1u;
        ++offset;
        return true;
    }
    if (offset + count > text.size()) {
        outCodePoint = first;
        outBytes = 1u;
        ++offset;
        return true;
    }
    for (size_t i = 1u; i < count; ++i) {
        unsigned char next = static_cast<unsigned char>(text[offset + i]);
        if ((next & 0xC0u) != 0x80u) {
            outCodePoint = first;
            outBytes = 1u;
            ++offset;
            return true;
        }
        cp = (cp << 6u) | (next & 0x3Fu);
    }
    outCodePoint = cp;
    outBytes = count;
    offset += count;
    return true;
}

inline int64_t estimate_utf8_tokens(const std::string& text)
{
    int64_t total = 0;
    size_t offset = 0u;
    size_t asciiRun = 0u;
    while (offset < text.size()) {
        uint32_t codePoint = 0u;
        size_t bytes = 0u;
        if (!next_utf8_code_point(text, offset, codePoint, bytes)) break;
        if (codePoint < 0x80u && codePoint >= 0x20u && codePoint != ' ') {
            ++asciiRun;
            continue;
        }
        if (asciiRun > 0u) {
            total += static_cast<int64_t>((asciiRun + 3u) / 4u);
            asciiRun = 0u;
        }
        if (is_cjk_or_symbol_code_point(codePoint)) {
            ++total;
        } else if (codePoint < 0x80u) {
            ++total;
        } else {
            total += static_cast<int64_t>((bytes + 2u) / 3u);
        }
    }
    if (asciiRun > 0u) total += static_cast<int64_t>((asciiRun + 3u) / 4u);
    return total;
}

} // namespace detail

inline TokenEstimate estimate_tokens(const ResponsesRequest& request)
{
    TokenEstimate estimate;
    JsonValue body = request.to_json();
    estimate.inputTokens = detail::estimate_utf8_tokens(body.stringify()) + 4;
    estimate.maxOutputTokens = request.maxOutputTokens.has_value()
        ? static_cast<int64_t>(*request.maxOutputTokens) : 0;
    return estimate;
}

// ============================================================
//  Function tools
// ============================================================
struct ToolCallContext
{
    std::string callId;
    std::string name;
    std::string argumentsText;
    JsonValue   arguments;
};

struct ToolResult
{
    bool        ok = true;
    std::string text;
    JsonValue   json;
    bool        hasJson = false;

    static ToolResult text_result(const std::string& output)
    {
        ToolResult result;
        result.text = output;
        return result;
    }

    static ToolResult json_result(const JsonValue& output)
    {
        ToolResult result;
        result.json = output;
        result.hasJson = true;
        return result;
    }

    static ToolResult error_result(const std::string& message)
    {
        ToolResult result;
        result.ok = false;
        result.text = message;
        return result;
    }

    std::string output_string() const
    {
        return hasJson ? json.stringify() : text;
    }
};

using ToolHandler = std::function<ToolResult(const ToolCallContext& context)>;

class ToolRegistry
{
public:
    bool register_tool(const FunctionTool& definition, ToolHandler handler, std::string* error = nullptr)
    {
        if (definition.name.empty()) {
            if (error) *error = "Function tool 名称不能为空";
            return false;
        }
        if (!definition.parameters.is_object()) {
            if (error) *error = "Function tool parameters 必须是 JSON object";
            return false;
        }
        if (!handler) {
            if (error) *error = "Function tool handler 不能为空";
            return false;
        }
        if (entries_.find(definition.name) != entries_.end()) {
            if (error) *error = "Function tool 名称重复";
            return false;
        }

        Entry entry;
        entry.definition = definition;
        entry.handler = std::move(handler);
        entries_[definition.name] = std::move(entry);
        return true;
    }

    const ToolHandler* find_handler(const std::string& name) const
    {
        std::map<std::string, Entry, std::less<>>::const_iterator it = entries_.find(name);
        return it == entries_.end() ? nullptr : &it->second.handler;
    }

    std::vector<FunctionTool> definitions() const
    {
        std::vector<FunctionTool> output;
        output.reserve(entries_.size());
        for (std::map<std::string, Entry, std::less<>>::const_iterator it = entries_.begin(); it != entries_.end(); ++it) {
            output.push_back(it->second.definition);
        }
        return output;
    }

    bool empty() const { return entries_.empty(); }
    size_t size() const { return entries_.size(); }

private:
    struct Entry
    {
        FunctionTool definition;
        ToolHandler  handler;
    };

    std::map<std::string, Entry, std::less<>> entries_;
};

// ============================================================
//  内存 LRU 响应缓存
//
//  缓存对象必须由调用方显式传入 Client；没有 ResponseCache 就不会缓存。
// ============================================================
struct ResponseCacheConfig
{
    size_t maxEntries = 128u;
    std::chrono::milliseconds ttl = std::chrono::minutes(5);
};

class ResponseCache
{
public:
    explicit ResponseCache(const ResponseCacheConfig& config = ResponseCacheConfig())
        : config_(config)
    {
        if (config_.maxEntries == 0u) config_.maxEntries = 1u;
        if (config_.ttl.count() < 0) config_.ttl = std::chrono::milliseconds(0);
    }

    bool lookup(const std::string& key, ResponsesResult& out)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        remove_expired_locked();
        std::map<std::string, Entry, std::less<>>::iterator it = entries_.find(key);
        if (it == entries_.end()) return false;

        order_.splice(order_.begin(), order_, it->second.order);
        out = it->second.result;
        out.cacheDisposition = CacheDisposition::Hit;
        return true;
    }

    void store(const std::string& key, const ResponsesResult& result)
    {
        if (key.empty() || !result.ok) return;

        std::lock_guard<std::mutex> lock(mutex_);
        remove_expired_locked();
        std::map<std::string, Entry, std::less<>>::iterator existing = entries_.find(key);
        if (existing != entries_.end()) {
            existing->second.result = result;
            existing->second.expiresAt = Clock::now() + config_.ttl;
            order_.splice(order_.begin(), order_, existing->second.order);
            return;
        }

        order_.push_front(key);
        Entry entry;
        entry.result = result;
        entry.expiresAt = Clock::now() + config_.ttl;
        entry.order = order_.begin();
        entries_[key] = std::move(entry);

        while (entries_.size() > config_.maxEntries) {
            const std::string& oldest = order_.back();
            entries_.erase(oldest);
            order_.pop_back();
        }
    }

    void clear()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_.clear();
        order_.clear();
    }

    size_t size() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const_cast<ResponseCache*>(this)->remove_expired_locked();
        return entries_.size();
    }

private:
    using Clock = std::chrono::steady_clock;

    struct Entry
    {
        ResponsesResult        result;
        Clock::time_point      expiresAt;
        std::list<std::string>::iterator order;
    };

    void remove_expired_locked()
    {
        Clock::time_point now = Clock::now();
        for (std::map<std::string, Entry, std::less<>>::iterator it = entries_.begin(); it != entries_.end();) {
            if (it->second.expiresAt <= now) {
                order_.erase(it->second.order);
                it = entries_.erase(it);
            } else {
                ++it;
            }
        }
    }

    ResponseCacheConfig config_;
    mutable std::mutex  mutex_;
    std::map<std::string, Entry, std::less<>> entries_;
    std::list<std::string> order_;
};

// ============================================================
//  HTTP 抽象与 WinHTTP 实现
// ============================================================
struct HttpRequest
{
    std::string method = "POST";
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    int     connectTimeoutMs = 10000;
    int     receiveTimeoutMs = 60000;
    size_t  maxResponseBytes = 16u * 1024u * 1024u;
};

struct HttpResponse
{
    bool        transportOk = false;
    int         statusCode = 0;
    std::string body;
    std::string error;
};

using HttpChunkCallback = std::function<bool(std::string_view chunk)>;

class IHttpTransport
{
public:
    virtual ~IHttpTransport() = default;
    virtual HttpResponse send(const HttpRequest& request) = 0;

    // 默认实现把完整响应一次性交给回调，方便 mock；WinHTTP 会覆写为真流式读取。
    virtual HttpResponse send_stream(const HttpRequest& request, const HttpChunkCallback& callback)
    {
        HttpResponse response = send(request);
        if (response.transportOk && callback && !response.body.empty() && !callback(response.body)) {
            response.transportOk = false;
            response.error = "流式回调取消了请求";
        }
        return response;
    }
};

namespace detail
{

inline bool utf8_to_wide(const std::string& input, std::wstring& output)
{
    output.clear();
    if (input.empty()) return true;
    if (input.size() > static_cast<size_t>(std::numeric_limits<int>::max())) return false;
    int need = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(),
                                   static_cast<int>(input.size()), nullptr, 0);
    if (need <= 0) return false;
    output.resize(static_cast<size_t>(need));
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(),
                               static_cast<int>(input.size()), output.data(), need) == need;
}

inline std::string win_error_text(DWORD error)
{
    return "WinHTTP 错误 " + std::to_string(static_cast<unsigned long>(error));
}

class InternetHandle
{
public:
    InternetHandle() = default;
    explicit InternetHandle(HINTERNET handle) : handle_(handle) {}
    ~InternetHandle() { reset(); }

    InternetHandle(const InternetHandle&) = delete;
    InternetHandle& operator=(const InternetHandle&) = delete;

    InternetHandle(InternetHandle&& other) noexcept : handle_(other.release()) {}
    InternetHandle& operator=(InternetHandle&& other) noexcept
    {
        if (this != &other) reset(other.release());
        return *this;
    }

    HINTERNET get() const { return handle_; }
    HINTERNET release()
    {
        HINTERNET output = handle_;
        handle_ = nullptr;
        return output;
    }
    void reset(HINTERNET handle = nullptr)
    {
        if (handle_) WinHttpCloseHandle(handle_);
        handle_ = handle;
    }

private:
    HINTERNET handle_ = nullptr;
};

} // namespace detail

class WinHttpTransport : public IHttpTransport
{
public:
    HttpResponse send(const HttpRequest& request) override
    {
        HttpChunkCallback none;
        return perform(request, none);
    }

    HttpResponse send_stream(const HttpRequest& request, const HttpChunkCallback& callback) override
    {
        return perform(request, callback);
    }

private:
    static HttpResponse perform(const HttpRequest& request, const HttpChunkCallback& callback)
    {
        HttpResponse response;
        if (request.url.empty()) {
            response.error = "HTTP URL 不能为空";
            return response;
        }
        if (request.body.size() > static_cast<size_t>(std::numeric_limits<DWORD>::max())) {
            response.error = "HTTP 请求体超过 WinHTTP 单请求上限";
            return response;
        }

        std::wstring url;
        std::wstring method;
        if (!detail::utf8_to_wide(request.url, url) || !detail::utf8_to_wide(request.method, method)) {
            response.error = "HTTP URL 或方法不是合法 UTF-8";
            return response;
        }

        URL_COMPONENTS components{};
        components.dwStructSize = sizeof(components);
        // 长度字段清 0 会让 WinHttpCrackUrl 直接跳过对应分量的解析
        // （lpsz 指针和长度都保持 0），host/path 永远拿不到值。
        // 置为 -1 才是"把指针指回原 url 缓冲区、把实际长度写回来"的用法
        components.dwSchemeLength    = static_cast<DWORD>(-1);
        components.dwHostNameLength  = static_cast<DWORD>(-1);
        components.dwUrlPathLength   = static_cast<DWORD>(-1);
        components.dwExtraInfoLength = static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &components)) {
            response.error = detail::win_error_text(GetLastError());
            return response;
        }
        if (components.nScheme != INTERNET_SCHEME_HTTP && components.nScheme != INTERNET_SCHEME_HTTPS) {
            response.error = "HTTP URL 仅支持 http 或 https";
            return response;
        }
        if (!components.lpszHostName || components.dwHostNameLength == 0u) {
            response.error = "HTTP URL 缺少主机名";
            return response;
        }

        std::wstring host(components.lpszHostName, components.dwHostNameLength);
        std::wstring path;
        if (components.lpszUrlPath && components.dwUrlPathLength > 0u) {
            path.assign(components.lpszUrlPath, components.dwUrlPathLength);
        }
        if (components.lpszExtraInfo && components.dwExtraInfoLength > 0u) {
            path.append(components.lpszExtraInfo, components.dwExtraInfoLength);
        }
        if (path.empty()) path = L"/";

        detail::InternetHandle session(WinHttpOpen(L"Otter-OpenAIResponses/1.0",
                                                    WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                                    WINHTTP_NO_PROXY_NAME,
                                                    WINHTTP_NO_PROXY_BYPASS, 0));
        if (!session.get()) {
            response.error = detail::win_error_text(GetLastError());
            return response;
        }

        int connectTimeout = request.connectTimeoutMs > 0 ? request.connectTimeoutMs : 10000;
        int receiveTimeout = request.receiveTimeoutMs > 0 ? request.receiveTimeoutMs : 60000;
        WinHttpSetTimeouts(session.get(), connectTimeout, connectTimeout, connectTimeout, receiveTimeout);

        detail::InternetHandle connection(WinHttpConnect(session.get(), host.c_str(), components.nPort, 0));
        if (!connection.get()) {
            response.error = detail::win_error_text(GetLastError());
            return response;
        }

        DWORD flags = components.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0u;
        detail::InternetHandle handle(WinHttpOpenRequest(connection.get(), method.c_str(), path.c_str(),
                                                          nullptr, WINHTTP_NO_REFERER,
                                                          WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
        if (!handle.get()) {
            response.error = detail::win_error_text(GetLastError());
            return response;
        }

        std::wstring headers;
        for (size_t i = 0u; i < request.headers.size(); ++i) {
            std::wstring key;
            std::wstring value;
            if (!detail::utf8_to_wide(request.headers[i].first, key)
                || !detail::utf8_to_wide(request.headers[i].second, value)) {
                response.error = "HTTP 请求头不是合法 UTF-8";
                return response;
            }
            headers += key;
            headers += L": ";
            headers += value;
            headers += L"\r\n";
        }

        LPCWSTR headerPointer = headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str();
        DWORD headerLength = headers.empty() ? 0u : static_cast<DWORD>(headers.size());
        LPVOID bodyPointer = request.body.empty() ? WINHTTP_NO_REQUEST_DATA
                                                  : const_cast<char*>(request.body.data());
        DWORD bodyLength = static_cast<DWORD>(request.body.size());
        if (!WinHttpSendRequest(handle.get(), headerPointer, headerLength,
                                bodyPointer, bodyLength, bodyLength, 0)) {
            response.error = detail::win_error_text(GetLastError());
            return response;
        }
        if (!WinHttpReceiveResponse(handle.get(), nullptr)) {
            response.error = detail::win_error_text(GetLastError());
            return response;
        }

        DWORD status = 0u;
        DWORD statusSize = sizeof(status);
        if (!WinHttpQueryHeaders(handle.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                                 WINHTTP_NO_HEADER_INDEX)) {
            response.error = detail::win_error_text(GetLastError());
            return response;
        }
        response.statusCode = static_cast<int>(status);

        while (true) {
            DWORD available = 0u;
            if (!WinHttpQueryDataAvailable(handle.get(), &available)) {
                response.error = detail::win_error_text(GetLastError());
                return response;
            }
            if (available == 0u) break;
            if (response.body.size() + static_cast<size_t>(available) > request.maxResponseBytes) {
                response.error = "HTTP 响应超过 maxResponseBytes 上限";
                return response;
            }

            std::string chunk(static_cast<size_t>(available), '\0');
            DWORD read = 0u;
            if (!WinHttpReadData(handle.get(), chunk.data(), available, &read)) {
                response.error = detail::win_error_text(GetLastError());
                return response;
            }
            chunk.resize(static_cast<size_t>(read));
            response.body += chunk;
            if (callback && !chunk.empty() && !callback(chunk)) {
                response.error = "流式回调取消了请求";
                return response;
            }
        }

        response.transportOk = true;
        return response;
    }
};

// ============================================================
//  Responses 解析与 SSE 解码
// ============================================================
namespace detail
{

inline ApiError api_error_from_json(const JsonValue& root, int httpStatus)
{
    ApiError error;
    error.httpStatus = httpStatus;

    const JsonValue* candidate = root.find("error");
    if (candidate && candidate->is_object()) {
        error.message = json_string_field(*candidate, "message");
        error.type = json_string_field(*candidate, "type");
        error.code = json_string_field(*candidate, "code");
        error.param = json_string_field(*candidate, "param");
    } else if (root.is_object()) {
        error.message = json_string_field(root, "message");
        error.type = json_string_field(root, "type");
        error.code = json_string_field(root, "code");
    }

    if (error.message.empty()) {
        error.message = httpStatus >= 400 ? "OpenAI Responses 请求失败" : "OpenAI Responses 返回了错误";
    }
    if (error.type.empty()) error.type = "api_error";
    return error;
}

inline TokenUsage parse_usage(const JsonValue& root)
{
    TokenUsage usage;
    const JsonValue* value = root.find("usage");
    if (!value || !value->is_object()) return usage;

    usage.available = true;
    usage.inputTokens = json_integer_field(*value, "input_tokens");
    usage.outputTokens = json_integer_field(*value, "output_tokens");
    usage.totalTokens = json_integer_field(*value, "total_tokens");

    // ── 命中量：各家字段名和位置都不一样，逐个兜 ──
    //  OpenAI Responses  usage.input_tokens_details.cached_tokens
    //  OpenAI Chat 兼容  usage.prompt_tokens_details.cached_tokens
    //                    （GLM / Kimi / 多数兼容网关走这个形状）
    //  DeepSeek          usage.prompt_cache_hit_tokens（顶层，无嵌套）
    //  Claude            usage.cache_read_input_tokens（顶层）
    //
    //  一律取"第一个非零"而不是相加 —— 同一个响应里不会同时出现两种
    //  口径，但兼容网关有时会把同一个数字同时塞进新旧两个字段，
    //  相加就翻倍了
    const JsonValue* inputDetails = value->find("input_tokens_details");
    if (inputDetails && inputDetails->is_object()) {
        usage.cachedInputTokens = json_integer_field(*inputDetails, "cached_tokens");
        usage.cacheWriteTokens = json_integer_field(*inputDetails, "cache_write_tokens");
    }
    if (usage.cachedInputTokens == 0) {
        const JsonValue* promptDetails = value->find("prompt_tokens_details");
        if (promptDetails && promptDetails->is_object()) {
            usage.cachedInputTokens = json_integer_field(*promptDetails, "cached_tokens");
        }
    }
    if (usage.cachedInputTokens == 0) {
        usage.cachedInputTokens = json_integer_field(*value, "prompt_cache_hit_tokens");
    }
    if (usage.cachedInputTokens == 0) {
        usage.cachedInputTokens = json_integer_field(*value, "cache_read_input_tokens");
    }
    if (usage.cacheWriteTokens == 0) {
        usage.cacheWriteTokens = json_integer_field(*value, "cache_creation_input_tokens");
    }

    // DeepSeek 只给命中量，input_tokens 有时缺；用 hit+miss 兜一下，
    // 否则 UI 算不出命中率（分母是 0）
    if (usage.inputTokens == 0) {
        int64_t hit = json_integer_field(*value, "prompt_cache_hit_tokens");
        int64_t miss = json_integer_field(*value, "prompt_cache_miss_tokens");
        if (hit > 0 || miss > 0) usage.inputTokens = hit + miss;
    }
    const JsonValue* outputDetails = value->find("output_tokens_details");
    if (outputDetails && outputDetails->is_object()) {
        usage.reasoningTokens = json_integer_field(*outputDetails, "reasoning_tokens");
    }
    return usage;
}

inline void parse_function_call(const JsonValue& item, ResponsesResult& result)
{
    FunctionCall call;
    call.callId = json_string_field(item, "call_id");
    call.name = json_string_field(item, "name");
    call.argumentsText = json_string_field(item, "arguments");
    JsonParseResult arguments = parse_json(call.argumentsText);
    if (arguments.ok && arguments.value.is_object()) {
        call.arguments = std::move(arguments.value);
        call.argumentsValid = true;
    }
    result.functionCalls.push_back(std::move(call));
}

inline ResponsesResult parse_responses_object(const JsonValue& root, int httpStatus)
{
    ResponsesResult result;
    result.raw = root;
    if (!root.is_object()) {
        result.error.httpStatus = httpStatus;
        result.error.type = "protocol_error";
        result.error.code = "invalid_response";
        result.error.message = "Responses 响应根节点必须是 JSON object";
        return result;
    }

    const JsonValue* errorNode = root.find("error");
    if ((errorNode && !errorNode->is_null()) || httpStatus < 200 || httpStatus >= 300) {
        result.error = api_error_from_json(root, httpStatus);
        return result;
    }

    result.responseId = json_string_field(root, "id");
    result.status = json_string_field(root, "status");
    result.model = json_string_field(root, "model");
    result.usage = parse_usage(root);
    result.aggregateUsage = result.usage;

    const JsonValue* output = root.find("output");
    if (output && output->is_array()) {
        const JsonValue::Array& items = output->array_items();
        for (size_t i = 0u; i < items.size(); ++i) {
            if (!items[i].is_object()) continue;
            std::string type = json_string_field(items[i], "type");
            if (type == "function_call") {
                parse_function_call(items[i], result);
                continue;
            }
            if (type == "web_search_call") {
                result.usedWebSearch = true;
                continue;
            }
            // 思考摘要是独立的 output item（type="reasoning"），内容在
            // summary 数组里，每块 {type:"summary_text", text:...}。
            // 必须在 message 分支之前拦下来，它不是回复正文
            if (type == "reasoning") {
                const JsonValue* summary = items[i].find("summary");
                if (summary && summary->is_array()) {
                    const JsonValue::Array& blocks = summary->array_items();
                    for (size_t s = 0u; s < blocks.size(); ++s) {
                        if (!blocks[s].is_object()) continue;
                        std::string text = json_string_field(blocks[s], "text");
                        if (text.empty()) continue;
                        if (!result.reasoningText.empty()) result.reasoningText += "\n";
                        result.reasoningText += text;
                    }
                }
                continue;
            }
            if (type != "message") continue;

            const JsonValue* content = items[i].find("content");
            if (!content || !content->is_array()) continue;
            const JsonValue::Array& contentItems = content->array_items();
            for (size_t c = 0u; c < contentItems.size(); ++c) {
                if (!contentItems[c].is_object()) continue;
                if (json_string_field(contentItems[c], "type") == "output_text") {
                    result.outputText += json_string_field(contentItems[c], "text");
                    const JsonValue* annotations = contentItems[c].find("annotations");
                    if (!annotations || !annotations->is_array()) continue;
                    const JsonValue::Array& items = annotations->array_items();
                    for (size_t a = 0u; a < items.size(); ++a) {
                        if (!items[a].is_object()
                            || json_string_field(items[a], "type") != "url_citation") continue;
                        UrlCitation citation;
                        citation.title = json_string_field(items[a], "title");
                        citation.url = json_string_field(items[a], "url");
                        citation.startIndex = json_integer_field(items[a], "start_index");
                        citation.endIndex = json_integer_field(items[a], "end_index");
                        if (citation.url.empty()) continue;
                        bool duplicate = false;
                        for (size_t old = 0u; old < result.citations.size(); ++old) {
                            if (result.citations[old].url == citation.url) {
                                duplicate = true;
                                break;
                            }
                        }
                        if (!duplicate) result.citations.push_back(std::move(citation));
                    }
                }
            }
        }
    }

    if (!result.outputText.empty()) {
        JsonParseResult structured = parse_json(result.outputText);
        if (structured.ok) {
            result.structuredOutput = std::move(structured.value);
            result.structuredOutputValid = true;
        }
    }

    if (result.status == "failed" || result.status == "incomplete") {
        result.error.httpStatus = httpStatus;
        result.error.type = result.status;
        result.error.code = result.status;
        result.error.message = result.status == "incomplete"
            ? "Responses 输出不完整" : "Responses 处理失败";
        const JsonValue* incomplete = root.find("incomplete_details");
        if (incomplete && incomplete->is_object()) {
            std::string reason = json_string_field(*incomplete, "reason");
            if (!reason.empty()) result.error.message += ": " + reason;
        }
        return result;
    }

    result.ok = true;
    return result;
}

inline ResponsesResult response_from_http(const HttpResponse& response)
{
    ResponsesResult result;
    if (!response.transportOk) {
        result.error.type = "transport_error";
        result.error.code = "http_transport_failed";
        result.error.message = response.error.empty() ? "HTTP 传输失败" : response.error;
        result.error.httpStatus = response.statusCode;
        return result;
    }

    JsonParseResult parsed = parse_json(response.body);
    if (!parsed.ok) {
        result.error.httpStatus = response.statusCode;
        result.error.type = "protocol_error";
        result.error.code = "invalid_json";
        result.error.message = "Responses 响应不是有效 JSON：" + parsed.error;
        return result;
    }
    return parse_responses_object(parsed.value, response.statusCode);
}

class SseDecoder
{
public:
    using EventCallback = std::function<bool(const StreamEvent& event)>;

    bool feed(std::string_view chunk, const EventCallback& callback, std::string& error)
    {
        buffer_.append(chunk.data(), chunk.size());
        while (true) {
            size_t ending = buffer_.find('\n');
            if (ending == std::string::npos) break;
            std::string line = buffer_.substr(0u, ending);
            buffer_.erase(0u, ending + 1u);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!process_line(line, callback, error)) return false;
        }
        return true;
    }

    bool finish(const EventCallback& callback, std::string& error)
    {
        if (!buffer_.empty()) {
            std::string line = std::move(buffer_);
            buffer_.clear();
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!process_line(line, callback, error)) return false;
        }
        return dispatch(callback, error);
    }

private:
    bool process_line(const std::string& line, const EventCallback& callback, std::string& error)
    {
        if (line.empty()) return dispatch(callback, error);
        if (line[0] == ':') return true;

        size_t colon = line.find(':');
        std::string field = colon == std::string::npos ? line : line.substr(0u, colon);
        std::string value;
        if (colon != std::string::npos) {
            value = line.substr(colon + 1u);
            if (!value.empty() && value[0] == ' ') value.erase(0u, 1u);
        }

        if (field == "event") {
            eventType_ = value;
        } else if (field == "data") {
            if (!data_.empty()) data_.push_back('\n');
            data_ += value;
        }
        return true;
    }

    bool dispatch(const EventCallback& callback, std::string& error)
    {
        if (data_.empty() && eventType_.empty()) return true;

        StreamEvent event;
        event.type = eventType_;
        event.rawData = data_;
        if (data_ != "[DONE]" && !data_.empty()) {
            JsonParseResult parsed = parse_json(data_);
            if (parsed.ok) {
                event.data = std::move(parsed.value);
                event.dataValid = true;
                if (event.type.empty()) event.type = json_string_field(event.data, "type");
            }
        }
        if (event.type.empty() && data_ == "[DONE]") event.type = "done";

        eventType_.clear();
        data_.clear();
        if (callback && !callback(event)) {
            error = "流式事件回调取消了请求";
            return false;
        }
        return true;
    }

    std::string buffer_;
    std::string eventType_;
    std::string data_;
};

// ============================================================
//  这个 400 是不是"服务端不认缓存参数"？
//
//  兼容端点对未知参数的处理不一致：宽松的忽略，严格的直接拒。实测
//  第三方网关会回
//      400 Unsupported parameter: prompt_cache_options
//  这种情况下必须**去掉缓存参数重试一次**，而不是把错误糊到用户脸上
//  —— 缓存是可选优化，为它牺牲整个对话功能是本末倒置。
//
//  只匹配确实指向缓存字段的错误。宁可漏判（多一条错误信息）也不能
//  错判：把真正的请求错误当成缓存问题去重试，会掩盖真实原因。
// ============================================================
inline bool is_cache_param_rejection(const ApiError& error)
{
    if (error.httpStatus != 400) return false;

    std::string haystack = error.message + " " + error.param + " " + error.code;
    for (size_t i = 0u; i < haystack.size(); ++i) {
        haystack[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(haystack[i])));
    }

    static const char* kNeedles[] = {
        "prompt_cache_options",
        "prompt_cache_breakpoint",
        "prompt_cache_key",
        "prompt_cache_retention",
        "cache_control",
    };
    for (size_t i = 0u; i < sizeof(kNeedles) / sizeof(kNeedles[0]); ++i) {
        if (haystack.find(kNeedles[i]) != std::string::npos) return true;
    }
    return false;
}

// Some compatible gateways do not retain function-call state for previous_response_id.
// They may surface that limitation as either a precise stateful-field error or
// the generic "invalid argument" response used by older adapters. In both
// cases a full input replay is a valid, one-shot fallback for a tool follow-up.
inline bool is_missing_tool_call_state(const ApiError& error)
{
    std::string haystack = error.message + " " + error.param + " " + error.code + " " + error.type;
    for (size_t i = 0u; i < haystack.size(); ++i) {
        haystack[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(haystack[i])));
    }
    bool missingToolCall = haystack.find("no tool call found") != std::string::npos
        && (haystack.find("call_id") != std::string::npos
            || haystack.find("call id") != std::string::npos);
    bool statefulFieldUnsupported = haystack.find(
        "responses to chat conversion does not support stateful fields") != std::string::npos;
    bool previousResponseUnsupported = haystack.find("previous_response_id") != std::string::npos
        && (haystack.find("not support") != std::string::npos
            || haystack.find("unsupported") != std::string::npos
            || haystack.find("only supported") != std::string::npos
            || haystack.find("invalid") != std::string::npos);
    bool genericInvalidArgument = error.httpStatus == 400
        && haystack.find("request contains an invalid argument") != std::string::npos;
    return missingToolCall || statefulFieldUnsupported || previousResponseUnsupported
        || genericInvalidArgument;
}

inline JsonValue tool_error_payload(const std::string& code, const std::string& message)
{
    JsonValue error = JsonValue::object();
    error["code"] = code;
    error["message"] = message;
    JsonValue body = JsonValue::object();
    body["ok"] = false;
    body["error"] = std::move(error);
    return body;
}

} // namespace detail

// ============================================================
//  客户端
// ============================================================
struct ClientConfig
{
    std::string apiKey;
    std::string baseUrl = "https://api.openai.com/v1";
    int         connectTimeoutMs = 10000;
    int         receiveTimeoutMs = 60000;
    size_t      maxResponseBytes = 16u * 1024u * 1024u;
    int         maxToolRounds = 8;
    // A model can ask for several function calls in one response, so a round
    // limit alone cannot bound work. The client enforces an absolute ceiling
    // of twelve calls even if an embedding config accidentally asks for more.
    int         maxToolCalls = 12;
};

class ResponsesClient
{
public:
    explicit ResponsesClient(const ClientConfig& config,
                             std::shared_ptr<IHttpTransport> transport = std::shared_ptr<IHttpTransport>(),
                             ResponseCache* cache = nullptr)
        : config_(config), transport_(std::move(transport)), cache_(cache)
    {
        if (!transport_) transport_ = std::make_shared<WinHttpTransport>();
        if (config_.baseUrl.empty()) config_.baseUrl = "https://api.openai.com/v1";
        while (!config_.baseUrl.empty() && config_.baseUrl.back() == '/') config_.baseUrl.pop_back();
        if (config_.maxToolRounds < 1) config_.maxToolRounds = 1;
        if (config_.maxToolCalls < 1) config_.maxToolCalls = 1;
        if (config_.maxToolCalls > 12) config_.maxToolCalls = 12;
        if (config_.maxResponseBytes == 0u) config_.maxResponseBytes = 16u * 1024u * 1024u;
    }

    const ClientConfig& config() const { return config_; }
    void set_cache(ResponseCache* cache) { cache_ = cache; }
    TokenEstimate estimate_tokens(const ResponsesRequest& request) const { return AI::estimate_tokens(request); }

    ResponsesResult run(const ResponsesRequest& request, const ToolRegistry* registry = nullptr)
    {
        if (request.stream) {
            return local_error("invalid_request", "run() 不处理 stream=true 请求；请调用 run_streaming()", 0);
        }

        ResponsesRequest effective = prepare_request(request, registry);
        std::string validation = effective.validate();
        if (!validation.empty()) return local_error("invalid_request", validation, 0);
        if (!effective.has_text_input() && effective.previousResponseId.empty()) {
            return local_error("invalid_request", "首个 Responses 请求必须提供 inputText 或 messages", 0);
        }
        if (config_.apiKey.empty()) return local_error("missing_api_key", "ClientConfig.apiKey 不能为空", 0);

        bool cacheable = is_cacheable(effective);
        std::string cacheKey;
        if (cacheable && cache_) {
            cacheKey = detail::sha256_hex(effective.to_cache_key_json().stringify());
            ResponsesResult cached;
            if (cache_->lookup(cacheKey, cached)) return cached;
        }

        JsonValue initialRequestBody = effective.to_json();
        ResponsesResult result = send_json(initialRequestBody);

        // ============================================================
        //  缓存参数被拒 → 逐级降级重试
        //
        //  端点不认某个缓存字段时会 400。缓存只是优化，不能因此让整个
        //  对话失败。但也不该一步退到"什么都不发"：网关可能只拒
        //  prompt_cache_options 而接受断点，一刀切会白丢命中率。
        //
        //  回退阶梯（每级只摘掉被拒的那一层）：
        //    OpenAIExplicit → OpenAIImplicit → None
        //    AnthropicStyle → None
        //
        //  每级最多重试一次，最坏情况两次额外往返，之后调用方会记住
        //  结果不再重试（见 result.effectiveCacheDialect）。
        //  降级后前缀稳定依然有效 —— 自动缓存的服务照样能命中。
        // ============================================================
        while (!result.ok && detail::is_cache_param_rejection(result.error)
               && effective.cacheDialect != CacheDialect::None) {
            CacheDialect next = CacheDialect::None;
            if (effective.cacheDialect == CacheDialect::OpenAIExplicit) {
                // 先只摘掉 5.6 专用的 options + 断点，保留 key/retention
                next = CacheDialect::OpenAIImplicit;
                effective.promptCacheOptions.reset();
                if (effective.promptCacheRetention.empty()) {
                    effective.promptCacheRetention = "in_memory";
                }
            } else {
                // OpenAIImplicit / AnthropicStyle 被拒 → 彻底不发
                effective.promptCacheOptions.reset();
                effective.promptCacheRetention.clear();
                effective.promptCacheKey.clear();
            }
            effective.cacheDialect = next;
            initialRequestBody = effective.to_json();
            result = send_json(initialRequestBody);
            result.cacheParamsRejected = true;
        }
        // 告诉调用方最终真正用的是哪一级，好让它记住、别每轮重试
        result.effectiveCacheDialect = effective.cacheDialect;

        result.cacheDisposition = cacheable ? (cache_ ? CacheDisposition::Miss : CacheDisposition::Disabled)
                                            : (cache_ ? CacheDisposition::Bypass : CacheDisposition::Disabled);
        if (!result.ok) return result;
        result.aggregateUsage = result.usage;

        result = continue_tool_loop(std::move(result), effective.model, initialRequestBody,
                                    registry, false, StreamCallback());
        if (result.ok && cacheable && cache_ && result.functionCalls.empty()) {
            result.cacheDisposition = CacheDisposition::Miss;
            cache_->store(cacheKey, result);
        }
        return result;
    }

    ResponsesResult run_streaming(const ResponsesRequest& request, const ToolRegistry* registry,
                                  const StreamCallback& callback)
    {
        ResponsesRequest effective = prepare_request(request, registry);
        effective.stream = true;
        std::string validation = effective.validate();
        if (!validation.empty()) return local_error("invalid_request", validation, 0);
        if (!effective.has_text_input() && effective.previousResponseId.empty()) {
            return local_error("invalid_request", "首个 Responses 请求必须提供 inputText 或 messages", 0);
        }
        if (config_.apiKey.empty()) return local_error("missing_api_key", "ClientConfig.apiKey 不能为空", 0);

        JsonValue initialRequestBody = effective.to_json();
        ResponsesResult result = send_stream(initialRequestBody, callback);
        result.cacheDisposition = cache_ ? CacheDisposition::Bypass : CacheDisposition::Disabled;
        if (!result.ok) return result;
        result.aggregateUsage = result.usage;
        return continue_tool_loop(std::move(result), effective.model, initialRequestBody,
                                  registry, true, callback);
    }

    ResponsesResult run_streaming(const ResponsesRequest& request, const StreamCallback& callback)
    {
        return run_streaming(request, nullptr, callback);
    }

private:
    ResponsesRequest prepare_request(const ResponsesRequest& request, const ToolRegistry* registry) const
    {
        ResponsesRequest effective = request;
        if (effective.tools.empty() && registry && !registry->empty()) {
            effective.tools = registry->definitions();
        }
        return effective;
    }

    bool is_cacheable(const ResponsesRequest& request) const
    {
        return !request.stream && request.tools.empty() && request.hostedTools.empty()
            && request.previousResponseId.empty();
    }

    ResponsesResult local_error(const std::string& code, const std::string& message, int status) const
    {
        ResponsesResult result;
        result.error.httpStatus = status;
        result.error.type = "client_error";
        result.error.code = code;
        result.error.message = message;
        return result;
    }

    HttpRequest make_http_request(const JsonValue& body, bool stream) const
    {
        HttpRequest request;
        request.method = "POST";
        request.url = config_.baseUrl + "/responses";
        request.headers.push_back(std::make_pair(std::string("Authorization"), "Bearer " + config_.apiKey));
        request.headers.push_back(std::make_pair(std::string("Content-Type"), std::string("application/json")));
        request.headers.push_back(std::make_pair(std::string("Accept"),
                                                 stream ? std::string("text/event-stream")
                                                        : std::string("application/json")));
        request.body = body.stringify();
        request.connectTimeoutMs = config_.connectTimeoutMs;
        request.receiveTimeoutMs = config_.receiveTimeoutMs;
        request.maxResponseBytes = config_.maxResponseBytes;
        return request;
    }

    ResponsesResult send_json(const JsonValue& body) const
    {
        HttpRequest request = make_http_request(body, false);
        HttpResponse response = transport_->send(request);
        return detail::response_from_http(response);
    }

    ResponsesResult send_followup(const std::string& model,
                                  const std::string& previousResponseId,
                                  const JsonValue& outputs, bool stream,
                                  const StreamCallback& callback) const
    {
        if (model.empty()) {
            return local_error("missing_model", "工具续请求缺少 model", 0);
        }
        if (previousResponseId.empty()) {
            return local_error("missing_response_id", "工具调用响应缺少 response id", 0);
        }
        JsonValue body = JsonValue::object();
        body["model"] = model;
        body["previous_response_id"] = previousResponseId;
        body["input"] = outputs;
        if (stream) body["stream"] = true;
        return stream ? send_stream(body, callback) : send_json(body);
    }

    static bool make_manual_tool_input(const JsonValue& originalRequestBody, JsonValue& input)
    {
        const JsonValue* originalInput = originalRequestBody.find("input");
        if (!originalInput) return false;

        input = JsonValue::array();
        if (originalInput->is_array()) {
            const JsonValue::Array& items = originalInput->array_items();
            for (size_t i = 0u; i < items.size(); ++i) input.push_back(items[i]);
            return true;
        }
        if (originalInput->is_string()) {
            JsonValue userMessage = JsonValue::object();
            userMessage["role"] = "user";
            userMessage["content"] = originalInput->string();
            input.push_back(std::move(userMessage));
            return true;
        }
        return false;
    }

    static bool append_response_output_items(const ResponsesResult& response, JsonValue& input)
    {
        const JsonValue* output = response.raw.find("output");
        if (!output || !output->is_array() || output->array_items().empty()) return false;
        const JsonValue::Array& items = output->array_items();
        for (size_t i = 0u; i < items.size(); ++i) input.push_back(items[i]);
        return true;
    }

    static bool append_input_items(const JsonValue& items, JsonValue& input)
    {
        if (!items.is_array()) return false;
        const JsonValue::Array& values = items.array_items();
        for (size_t i = 0u; i < values.size(); ++i) input.push_back(values[i]);
        return true;
    }

    ResponsesResult send_manual_followup(const JsonValue& originalRequestBody,
                                         const JsonValue& input, bool stream,
                                         const StreamCallback& callback) const
    {
        if (!originalRequestBody.is_object() || !input.is_array()) {
            return local_error("invalid_manual_tool_context",
                               "无法重建 function tool 的完整请求上下文", 0);
        }

        JsonValue body = originalRequestBody;
        body.object_items().erase("previous_response_id");
        body["input"] = input;
        if (stream) {
            body["stream"] = true;
        } else {
            body.object_items().erase("stream");
        }
        return stream ? send_stream(body, callback) : send_json(body);
    }

    JsonValue execute_tools(const std::vector<FunctionCall>& calls, const ToolRegistry* registry) const
    {
        JsonValue outputs = JsonValue::array();
        for (size_t i = 0u; i < calls.size(); ++i) {
            std::string output;
            if (calls[i].callId.empty()) {
                output = detail::tool_error_payload("missing_call_id", "function_call 缺少 call_id").stringify();
            } else if (!calls[i].argumentsValid) {
                output = detail::tool_error_payload("invalid_arguments", "function_call arguments 不是 JSON object").stringify();
            } else {
                const ToolHandler* handler = registry ? registry->find_handler(calls[i].name) : nullptr;
                if (!handler) {
                    output = detail::tool_error_payload("tool_not_found", "未注册的工具：" + calls[i].name).stringify();
                } else {
                    ToolCallContext context;
                    context.callId = calls[i].callId;
                    context.name = calls[i].name;
                    context.argumentsText = calls[i].argumentsText;
                    context.arguments = calls[i].arguments;
                    try {
                        ToolResult toolResult = (*handler)(context);
                        if (toolResult.ok) {
                            output = toolResult.output_string();
                        } else {
                            output = detail::tool_error_payload("tool_error", toolResult.output_string()).stringify();
                        }
                    } catch (const std::exception& exception) {
                        output = detail::tool_error_payload("tool_exception", exception.what()).stringify();
                    } catch (...) {
                        output = detail::tool_error_payload("tool_exception", "工具回调抛出了未知异常").stringify();
                    }
                }
            }

            JsonValue item = JsonValue::object();
            item["type"] = "function_call_output";
            item["call_id"] = calls[i].callId;
            item["output"] = output;
            outputs.push_back(std::move(item));
        }
        return outputs;
    }

    ResponsesResult continue_tool_loop(ResponsesResult result, const std::string& model,
                                       const JsonValue& originalRequestBody,
                                       const ToolRegistry* registry, bool streaming,
                                       const StreamCallback& callback) const
    {
        TokenUsage aggregate = result.aggregateUsage;
        int rounds = 0;
        size_t toolCalls = 0u;
        JsonValue manualInput;
        bool canReplayManually = make_manual_tool_input(originalRequestBody, manualInput);
        while (result.ok && !result.functionCalls.empty()) {
            if (rounds >= config_.maxToolRounds) {
                result.ok = false;
                result.error.httpStatus = 0;
                result.error.type = "tool_loop_error";
                result.error.code = "max_tool_rounds_exceeded";
                result.error.message = "Function tools 自动循环超过 maxToolRounds 上限";
                result.aggregateUsage = aggregate;
                result.toolRounds = rounds;
                return result;
            }

            if (toolCalls + result.functionCalls.size()
                > static_cast<size_t>(config_.maxToolCalls)) {
                result.ok = false;
                result.error.httpStatus = 0;
                result.error.type = "tool_loop_error";
                result.error.code = "max_tool_calls_exceeded";
                result.error.message = "Function tools 自动调用超过 maxToolCalls 上限（最多 12 次）";
                result.aggregateUsage = aggregate;
                result.toolRounds = rounds;
                return result;
            }

            JsonValue outputs = execute_tools(result.functionCalls, registry);
            toolCalls += result.functionCalls.size();
            canReplayManually = canReplayManually
                && append_response_output_items(result, manualInput)
                && append_input_items(outputs, manualInput);
            ResponsesResult next = send_followup(model, result.responseId, outputs, streaming,
                                                 callback);
            if (!next.ok && canReplayManually && detail::is_missing_tool_call_state(next.error)) {
                next = send_manual_followup(originalRequestBody, manualInput, streaming, callback);
            }
            ++rounds;
            if (next.usage.available) aggregate.add(next.usage);
            next.aggregateUsage = aggregate;
            next.toolRounds = rounds;
            next.cacheDisposition = CacheDisposition::Bypass;
            result = std::move(next);
        }
        result.aggregateUsage = aggregate;
        result.toolRounds = rounds;
        return result;
    }

    ResponsesResult send_stream(const JsonValue& body, const StreamCallback& callback) const
    {
        HttpRequest request = make_http_request(body, true);
        detail::SseDecoder decoder;
        ResponsesResult completed;
        bool completedReceived = false;
        bool callbackCancelled = false;
        std::string decoderError;

        detail::SseDecoder::EventCallback onEvent = [&completed, &completedReceived, &callbackCancelled,
                                                      &decoderError, &callback](const StreamEvent& event) -> bool {
            if (event.dataValid && event.type == "response.output_text.delta") {
                std::string delta = detail::json_string_field(event.data, "delta");
                if (!delta.empty()) completed.outputText += delta;
            }

            // ============================================================
            //  思考过程增量
            //
            //  OpenAI 走 response.reasoning_summary_text.delta；DeepSeek-R1
            //  这类兼容服务走自己的 reasoning_content 增量事件。两种都收，
            //  累进 reasoningText 而不是 outputText —— 混进正文会让思考
            //  内容被当成回复写进对话历史，下一轮前缀就脏了。
            //
            //  part.added/done 是分块边界事件，多段摘要之间补一个换行，
            //  否则几段思考会首尾粘成一行
            // ============================================================
            if (event.dataValid
                && (event.type == "response.reasoning_summary_text.delta"
                    || event.type == "response.reasoning_text.delta")) {
                std::string delta = detail::json_string_field(event.data, "delta");
                if (delta.empty()) delta = detail::json_string_field(event.data, "reasoning_content");
                if (!delta.empty()) completed.reasoningText += delta;
            }
            if (event.dataValid && event.type == "response.reasoning_summary_part.added") {
                if (!completed.reasoningText.empty()) completed.reasoningText += "\n";
            }

            if (event.dataValid && event.type == "response.completed") {
                const JsonValue* response = event.data.find("response");
                if (response && response->is_object()) {
                    ResponsesResult parsed = detail::parse_responses_object(*response, 200);
                    // 累积的增量在 parsed 里是没有的（它只反映最终对象）。
                    // 服务端漏回某一路时用增量兜底，两路都有则以最终对象
                    // 为准 —— 它才是权威文本
                    std::string deltaText = std::move(completed.outputText);
                    std::string deltaReasoning = std::move(completed.reasoningText);
                    completed = std::move(parsed);
                    if (completed.outputText.empty()) completed.outputText = std::move(deltaText);
                    if (completed.reasoningText.empty()) {
                        completed.reasoningText = std::move(deltaReasoning);
                    }
                    completedReceived = true;
                } else {
                    decoderError = "response.completed 事件缺少 response object";
                    return false;
                }
            }

            if (event.dataValid && (event.type == "response.failed" || event.type == "error")) {
                const JsonValue* response = event.data.find("response");
                if (response && response->is_object()) {
                    completed = detail::parse_responses_object(*response, 200);
                } else {
                    completed.raw = event.data;
                    completed.error = detail::api_error_from_json(event.data, 0);
                }
                completedReceived = true;
            }

            if (callback && !callback(event)) {
                callbackCancelled = true;
                return false;
            }
            return true;
        };

        HttpChunkCallback onChunk = [&decoder, &onEvent, &decoderError](std::string_view chunk) -> bool {
            return decoder.feed(chunk, onEvent, decoderError);
        };
        HttpResponse response = transport_->send_stream(request, onChunk);
        if (!response.transportOk) {
            ResponsesResult failure;
            failure.error.httpStatus = response.statusCode;
            failure.error.type = callbackCancelled ? "cancelled" : "transport_error";
            failure.error.code = callbackCancelled ? "stream_cancelled" : "http_stream_failed";
            failure.error.message = !decoderError.empty() ? decoderError
                : (response.error.empty() ? "HTTP 流式传输失败" : response.error);
            return failure;
        }
        if (!decoder.finish(onEvent, decoderError)) {
            ResponsesResult failure;
            failure.error.httpStatus = response.statusCode;
            failure.error.type = callbackCancelled ? "cancelled" : "protocol_error";
            failure.error.code = callbackCancelled ? "stream_cancelled" : "invalid_sse";
            failure.error.message = decoderError.empty() ? "SSE 解码失败" : decoderError;
            return failure;
        }

        if (response.statusCode < 200 || response.statusCode >= 300) {
            return detail::response_from_http(response);
        }
        if (!completedReceived) {
            ResponsesResult failure;
            failure.error.httpStatus = response.statusCode;
            failure.error.type = "protocol_error";
            failure.error.code = "stream_not_completed";
            failure.error.message = "SSE 流结束前未收到 response.completed 事件";
            return failure;
        }
        if (!completed.ok && completed.error.empty()) {
            completed.ok = true;
        }
        return completed;
    }

    ClientConfig                    config_;
    std::shared_ptr<IHttpTransport> transport_;
    ResponseCache*                  cache_ = nullptr;
};

} // namespace Otter::AI
