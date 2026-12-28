#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kp {

struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolVal = false;
    double numVal = 0.0;
    std::string strVal;
    std::vector<JsonValue> arrayVal;
    std::map<std::string, JsonValue> objVal;

    bool isNull() const { return type == Type::Null; }
    bool isBool() const { return type == Type::Bool; }
    bool isNumber() const { return type == Type::Number; }
    bool isString() const { return type == Type::String; }
    bool isArray() const { return type == Type::Array; }
    bool isObject() const { return type == Type::Object; }

    const JsonValue* get(const std::string& key) const {
        if (!isObject()) return nullptr;
        auto it = objVal.find(key);
        return it == objVal.end() ? nullptr : &it->second;
    }

    int getInt(const std::string& key, int fallback = 0) const {
        const auto* v = get(key);
        return (v && v->isNumber()) ? static_cast<int>(v->numVal) : fallback;
    }

    double getDouble(const std::string& key, double fallback = 0.0) const {
        const auto* v = get(key);
        return (v && v->isNumber()) ? v->numVal : fallback;
    }

    std::string getString(const std::string& key, const std::string& fallback = "") const {
        const auto* v = get(key);
        return (v && v->isString()) ? v->strVal : fallback;
    }

    size_t size() const {
        if (isArray()) return arrayVal.size();
        if (isObject()) return objVal.size();
        return 0;
    }

    const JsonValue* at(size_t i) const {
        if (!isArray() || i >= arrayVal.size()) return nullptr;
        return &arrayVal[i];
    }
};

bool parseJson(const char* data, size_t len, JsonValue& outValue, std::string& outError);

} // namespace kp
