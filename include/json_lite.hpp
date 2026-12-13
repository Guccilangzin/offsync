#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace offsync {

class JsonValue {
public:
    enum class Type {
        Null,
        Bool,
        Int,
        Double,
        String,
        Array,
        Object
    };

    using Array = std::vector<JsonValue>;
    using Object = std::vector<std::pair<std::string, JsonValue>>;

    JsonValue();
    explicit JsonValue(bool value);
    explicit JsonValue(int64_t value);
    explicit JsonValue(uint64_t value);
    explicit JsonValue(int value);
    explicit JsonValue(double value);
    explicit JsonValue(std::string value);
    explicit JsonValue(const char* value);
    explicit JsonValue(Array value);
    explicit JsonValue(Object value);

    static JsonValue make_array();
    static JsonValue make_object();

    Type type() const;
    bool is_null() const;
    bool is_bool() const;
    bool is_int() const;
    bool is_double() const;
    bool is_number() const;
    bool is_string() const;
    bool is_array() const;
    bool is_object() const;

    bool as_bool(bool fallback = false) const;
    int64_t as_int(int64_t fallback = 0) const;
    double as_double(double fallback = 0.0) const;
    const std::string& as_string() const;
    const Array& as_array() const;
    Array& as_array();
    const Object& as_object() const;
    Object& as_object();

    void push_back(JsonValue value);
    void set(const std::string& key, JsonValue value);
    bool has(const std::string& key) const;
    const JsonValue* get(const std::string& key) const;

    std::string dump(int indent = 2) const;
    static bool parse(const std::string& input, JsonValue& out, std::string& error);

private:
    Type type_;
    bool bool_val_;
    int64_t int_val_;
    double double_val_;
    std::string str_val_;
    Array arr_val_;
    Object obj_val_;

    void dump_impl(std::string& out, int indent, int depth) const;
};

}
