#pragma once

// Small JSON reader for addon manifests and web API answers (UTF-8 in, UTF-8 out).

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace oge {

class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string str;
    std::vector<JsonValue> items;                            // Array
    std::vector<std::pair<std::string, JsonValue>> members;  // Object (file order)

    bool IsObject() const { return type == Type::Object; }
    bool IsArray() const { return type == Type::Array; }
    bool IsString() const { return type == Type::String; }
    bool IsNumber() const { return type == Type::Number; }

    // nullptr when missing or not an object.
    const JsonValue* Get(const std::string& key) const;
    std::string GetString(const std::string& key, const std::string& fallback = std::string()) const;
    double GetNumber(const std::string& key, double fallback = 0.0) const;
};

// Returns false (and a short reason) on malformed input.
bool ParseJson(const std::string& text, JsonValue& out, std::string* outError = nullptr);

} // namespace oge
