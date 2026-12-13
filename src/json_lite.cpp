#include "json_lite.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace offsync {

namespace {

std::string escape_json_string(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (unsigned char c : s) {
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
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : src_(src), pos_(0) {}

    bool parse(JsonValue& out, std::string& error) {
        if (src_.size() >= 3 &&
            static_cast<unsigned char>(src_[0]) == 0xEF &&
            static_cast<unsigned char>(src_[1]) == 0xBB &&
            static_cast<unsigned char>(src_[2]) == 0xBF) {
            pos_ = 3;
        }
        skip_ws();
        if (!parse_value(out, error)) {
            return false;
        }
        skip_ws();
        if (pos_ != src_.size()) {
            error = "Unexpected trailing characters at position " + std::to_string(pos_);
            return false;
        }
        return true;
    }

private:
    const std::string& src_;
    size_t pos_;

    void skip_ws() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    bool match(const char* lit) {
        size_t i = 0;
        while (lit[i] != '\0') {
            if (pos_ + i >= src_.size() || src_[pos_ + i] != lit[i]) {
                return false;
            }
            ++i;
        }
        pos_ += i;
        return true;
    }

    bool parse_value(JsonValue& out, std::string& error) {
        skip_ws();
        if (pos_ >= src_.size()) {
            error = "Unexpected end of JSON input";
            return false;
        }
        char c = src_[pos_];
        if (c == '{') return parse_object(out, error);
        if (c == '[') return parse_array(out, error);
        if (c == '"') {
            std::string s;
            if (!parse_string(s, error)) return false;
            out = JsonValue(std::move(s));
            return true;
        }
        if (c == 't') {
            if (!match("true")) {
                error = "Invalid token at position " + std::to_string(pos_);
                return false;
            }
            out = JsonValue(true);
            return true;
        }
        if (c == 'f') {
            if (!match("false")) {
                error = "Invalid token at position " + std::to_string(pos_);
                return false;
            }
            out = JsonValue(false);
            return true;
        }
        if (c == 'n') {
            if (!match("null")) {
                error = "Invalid token at position " + std::to_string(pos_);
                return false;
            }
            out = JsonValue();
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parse_number(out, error);
        }
        error = "Unexpected character at position " + std::to_string(pos_);
        return false;
    }

    bool parse_object(JsonValue& out, std::string& error) {
        ++pos_;
        out = JsonValue::make_object();
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            skip_ws();
            if (pos_ >= src_.size() || src_[pos_] != '"') {
                error = "Expected string key at position " + std::to_string(pos_);
                return false;
            }
            std::string key;
            if (!parse_string(key, error)) return false;
            skip_ws();
            if (pos_ >= src_.size() || src_[pos_] != ':') {
                error = "Expected ':' after key at position " + std::to_string(pos_);
                return false;
            }
            ++pos_;
            JsonValue val;
            if (!parse_value(val, error)) return false;
            out.set(key, std::move(val));
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < src_.size() && src_[pos_] == '}') {
                ++pos_;
                return true;
            }
            error = "Expected ',' or '}' in object at position " + std::to_string(pos_);
            return false;
        }
        error = "Unterminated JSON object";
        return false;
    }

    bool parse_array(JsonValue& out, std::string& error) {
        ++pos_;
        out = JsonValue::make_array();
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            JsonValue val;
            if (!parse_value(val, error)) return false;
            out.push_back(std::move(val));
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < src_.size() && src_[pos_] == ']') {
                ++pos_;
                return true;
            }
            error = "Expected ',' or ']' in array at position " + std::to_string(pos_);
            return false;
        }
        error = "Unterminated JSON array";
        return false;
    }

    bool parse_string(std::string& out, std::string& error) {
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= src_.size()) {
                    error = "Unterminated escape sequence";
                    return false;
                }
                char esc = src_[pos_++];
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
                        if (pos_ + 4 > src_.size()) {
                            error = "Incomplete unicode escape";
                            return false;
                        }
                        unsigned int cp = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = src_[pos_++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= static_cast<unsigned int>(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned int>(10 + h - 'a');
                            else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned int>(10 + h - 'A');
                            else {
                                error = "Invalid hex in unicode escape";
                                return false;
                            }
                        }
                        if (cp < 0x80) {
                            out.push_back(static_cast<char>(cp));
                        } else if (cp < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default:
                        error = "Invalid escape sequence at position " + std::to_string(pos_);
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        error = "Unterminated JSON string";
        return false;
    }

    bool parse_number(JsonValue& out, std::string& error) {
        size_t start = pos_;
        bool is_float = false;
        if (src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            error = "Invalid number at position " + std::to_string(start);
            return false;
        }
        while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
        if (pos_ < src_.size() && src_[pos_] == '.') {
            is_float = true;
            ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                error = "Invalid fraction in number at position " + std::to_string(start);
                return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                error = "Invalid exponent in number at position " + std::to_string(start);
                return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }
        std::string token = src_.substr(start, pos_ - start);
        if (is_float) {
            char* endp = nullptr;
            double v = std::strtod(token.c_str(), &endp);
            if (!endp || *endp != '\0') {
                error = "Failed to parse float: " + token;
                return false;
            }
            out = JsonValue(v);
        } else {
            char* endp = nullptr;
            long long v = std::strtoll(token.c_str(), &endp, 10);
            if (!endp || *endp != '\0') {
                error = "Failed to parse integer: " + token;
                return false;
            }
            out = JsonValue(static_cast<int64_t>(v));
        }
        return true;
    }
};

}

JsonValue::JsonValue() : type_(Type::Null), bool_val_(false), int_val_(0), double_val_(0.0) {}
JsonValue::JsonValue(bool value) : type_(Type::Bool), bool_val_(value), int_val_(0), double_val_(0.0) {}
JsonValue::JsonValue(int64_t value) : type_(Type::Int), bool_val_(false), int_val_(value), double_val_(static_cast<double>(value)) {}
JsonValue::JsonValue(uint64_t value) : type_(Type::Int), bool_val_(false), int_val_(static_cast<int64_t>(value)), double_val_(static_cast<double>(value)) {}
JsonValue::JsonValue(int value) : type_(Type::Int), bool_val_(false), int_val_(value), double_val_(static_cast<double>(value)) {}
JsonValue::JsonValue(double value) : type_(Type::Double), bool_val_(false), int_val_(static_cast<int64_t>(value)), double_val_(value) {}
JsonValue::JsonValue(std::string value) : type_(Type::String), bool_val_(false), int_val_(0), double_val_(0.0), str_val_(std::move(value)) {}
JsonValue::JsonValue(const char* value) : type_(Type::String), bool_val_(false), int_val_(0), double_val_(0.0), str_val_(value ? value : "") {}
JsonValue::JsonValue(Array value) : type_(Type::Array), bool_val_(false), int_val_(0), double_val_(0.0), arr_val_(std::move(value)) {}
JsonValue::JsonValue(Object value) : type_(Type::Object), bool_val_(false), int_val_(0), double_val_(0.0), obj_val_(std::move(value)) {}

JsonValue JsonValue::make_array() {
    return JsonValue(Array{});
}

JsonValue JsonValue::make_object() {
    return JsonValue(Object{});
}

JsonValue::Type JsonValue::type() const { return type_; }
bool JsonValue::is_null() const { return type_ == Type::Null; }
bool JsonValue::is_bool() const { return type_ == Type::Bool; }
bool JsonValue::is_int() const { return type_ == Type::Int; }
bool JsonValue::is_double() const { return type_ == Type::Double; }
bool JsonValue::is_number() const { return type_ == Type::Int || type_ == Type::Double; }
bool JsonValue::is_string() const { return type_ == Type::String; }
bool JsonValue::is_array() const { return type_ == Type::Array; }
bool JsonValue::is_object() const { return type_ == Type::Object; }

bool JsonValue::as_bool(bool fallback) const {
    return type_ == Type::Bool ? bool_val_ : fallback;
}

int64_t JsonValue::as_int(int64_t fallback) const {
    if (type_ == Type::Int) return int_val_;
    if (type_ == Type::Double) return static_cast<int64_t>(double_val_);
    return fallback;
}

double JsonValue::as_double(double fallback) const {
    if (type_ == Type::Double) return double_val_;
    if (type_ == Type::Int) return static_cast<double>(int_val_);
    return fallback;
}

const std::string& JsonValue::as_string() const {
    static const std::string empty;
    return type_ == Type::String ? str_val_ : empty;
}

const JsonValue::Array& JsonValue::as_array() const {
    static const Array empty;
    return type_ == Type::Array ? arr_val_ : empty;
}

JsonValue::Array& JsonValue::as_array() {
    return arr_val_;
}

const JsonValue::Object& JsonValue::as_object() const {
    static const Object empty;
    return type_ == Type::Object ? obj_val_ : empty;
}

JsonValue::Object& JsonValue::as_object() {
    return obj_val_;
}

void JsonValue::push_back(JsonValue value) {
    if (type_ != Type::Array) {
        type_ = Type::Array;
        arr_val_.clear();
    }
    arr_val_.push_back(std::move(value));
}

void JsonValue::set(const std::string& key, JsonValue value) {
    if (type_ != Type::Object) {
        type_ = Type::Object;
        obj_val_.clear();
    }
    for (auto& kv : obj_val_) {
        if (kv.first == key) {
            kv.second = std::move(value);
            return;
        }
    }
    obj_val_.emplace_back(key, std::move(value));
}

bool JsonValue::has(const std::string& key) const {
    return get(key) != nullptr;
}

const JsonValue* JsonValue::get(const std::string& key) const {
    if (type_ != Type::Object) return nullptr;
    for (const auto& kv : obj_val_) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

std::string JsonValue::dump(int indent) const {
    std::string out;
    dump_impl(out, indent, 0);
    return out;
}

void JsonValue::dump_impl(std::string& out, int indent, int depth) const {
    auto pad = [&](int d) {
        if (indent > 0) {
            out.append(static_cast<size_t>(d * indent), ' ');
        }
    };

    switch (type_) {
        case Type::Null:
            out += "null";
            break;
        case Type::Bool:
            out += bool_val_ ? "true" : "false";
            break;
        case Type::Int:
            out += std::to_string(int_val_);
            break;
        case Type::Double: {
            if (!std::isfinite(double_val_)) {
                out += "null";
            } else {
                std::ostringstream oss;
                oss << std::setprecision(15) << double_val_;
                out += oss.str();
            }
            break;
        }
        case Type::String:
            out += escape_json_string(str_val_);
            break;
        case Type::Array: {
            if (arr_val_.empty()) {
                out += "[]";
                break;
            }
            out.push_back('[');
            if (indent > 0) out.push_back('\n');
            for (size_t i = 0; i < arr_val_.size(); ++i) {
                pad(depth + 1);
                arr_val_[i].dump_impl(out, indent, depth + 1);
                if (i + 1 < arr_val_.size()) out.push_back(',');
                if (indent > 0) out.push_back('\n');
            }
            pad(depth);
            out.push_back(']');
            break;
        }
        case Type::Object: {
            if (obj_val_.empty()) {
                out += "{}";
                break;
            }
            out.push_back('{');
            if (indent > 0) out.push_back('\n');
            for (size_t i = 0; i < obj_val_.size(); ++i) {
                pad(depth + 1);
                out += escape_json_string(obj_val_[i].first);
                out += indent > 0 ? ": " : ":";
                obj_val_[i].second.dump_impl(out, indent, depth + 1);
                if (i + 1 < obj_val_.size()) out.push_back(',');
                if (indent > 0) out.push_back('\n');
            }
            pad(depth);
            out.push_back('}');
            break;
        }
    }
}

bool JsonValue::parse(const std::string& input, JsonValue& out, std::string& error) {
    JsonParser parser(input);
    return parser.parse(out, error);
}

}
