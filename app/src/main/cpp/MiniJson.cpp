#include "MiniJson.h"

#include <cstdlib>
#include <cstring>

namespace kp {

namespace {

class Parser {
public:
    Parser(const char* data, size_t len) : cur_(data), end_(data + len) {}

    bool parse(JsonValue& out, std::string& err) {
        skipWs();
        if (!parseValue(out, 0)) {
            err = err_.empty() ? "Invalid JSON" : err_;
            return false;
        }
        return true;
    }

private:
    const char* cur_;
    const char* end_;
    std::string err_;

    void skipWs() {
        while (cur_ < end_) {
            char c = *cur_;
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++cur_;
            else break;
        }
    }

    bool parseValue(JsonValue& out, int depth) {
        if (depth > 128) { err_ = "JSON too deep"; return false; }
        skipWs();
        if (cur_ >= end_) { err_ = "Unexpected EOF"; return false; }
        char c = *cur_;
        if (c == '{') return parseObject(out, depth + 1);
        if (c == '[') return parseArray(out, depth + 1);
        if (c == '"') return parseString(out);
        if (c == 't') return parseLiteral("true", JsonValue::Type::Bool, true, out);
        if (c == 'f') return parseLiteral("false", JsonValue::Type::Bool, false, out);
        if (c == 'n') return parseLiteral("null", JsonValue::Type::Null, false, out);
        if (c == '-' || (c >= '0' && c <= '9')) return parseNumber(out);
        err_ = "Unexpected token";
        return false;
    }

    bool parseLiteral(const char* lit, JsonValue::Type t, bool bval, JsonValue& out) {
        size_t n = std::strlen(lit);
        if (static_cast<size_t>(end_ - cur_) < n || std::memcmp(cur_, lit, n) != 0) {
            err_ = "Invalid literal";
            return false;
        }
        cur_ += n;
        out.type = t;
        out.boolVal = bval;
        return true;
    }

    bool parseNumber(JsonValue& out) {
        const char* start = cur_;
        if (*cur_ == '-') ++cur_;
        while (cur_ < end_ && *cur_ >= '0' && *cur_ <= '9') ++cur_;
        if (cur_ < end_ && *cur_ == '.') {
            ++cur_;
            while (cur_ < end_ && *cur_ >= '0' && *cur_ <= '9') ++cur_;
        }
        if (cur_ < end_ && (*cur_ == 'e' || *cur_ == 'E')) {
            ++cur_;
            if (cur_ < end_ && (*cur_ == '+' || *cur_ == '-')) ++cur_;
            while (cur_ < end_ && *cur_ >= '0' && *cur_ <= '9') ++cur_;
        }
        std::string tmp(start, cur_);
        char* stop = nullptr;
        out.numVal = std::strtod(tmp.c_str(), &stop);
        out.type = JsonValue::Type::Number;
        return true;
    }

    bool parseRawString(std::string& s) {
        if (cur_ >= end_ || *cur_ != '"') { err_ = "Expected '\"'"; return false; }
        ++cur_;
        s.clear();
        while (cur_ < end_) {
            char c = *cur_++;
            if (c == '"') return true;
            if (c == '\\') {
                if (cur_ >= end_) { err_ = "Unterminated escape"; return false; }
                char e = *cur_++;
                switch (e) {
                    case '"':  s.push_back('"'); break;
                    case '\\': s.push_back('\\'); break;
                    case '/':  s.push_back('/'); break;
                    case 'b':  s.push_back('\b'); break;
                    case 'f':  s.push_back('\f'); break;
                    case 'n':  s.push_back('\n'); break;
                    case 'r':  s.push_back('\r'); break;
                    case 't':  s.push_back('\t'); break;
                    case 'u': {
                        if (end_ - cur_ < 4) return false;
                        // Simple ASCII pass-through for \u00xx
                        unsigned int code = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = *cur_++;
                            code <<= 4;
                            if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
                            else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
                        }
                        if (code < 0x80) s.push_back(static_cast<char>(code));
                        else if (code < 0x800) {
                            s.push_back(static_cast<char>(0xC0 | (code >> 6)));
                            s.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                        } else {
                            s.push_back(static_cast<char>(0xE0 | (code >> 12)));
                            s.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                            s.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                        }
                        break;
                    }
                    default: s.push_back(e); break;
                }
            } else {
                s.push_back(c);
            }
        }
        err_ = "Unterminated string";
        return false;
    }

    bool parseString(JsonValue& out) {
        out.type = JsonValue::Type::String;
        return parseRawString(out.strVal);
    }

    bool parseArray(JsonValue& out, int depth) {
        ++cur_; // '['
        out.type = JsonValue::Type::Array;
        skipWs();
        if (cur_ < end_ && *cur_ == ']') { ++cur_; return true; }
        while (cur_ < end_) {
            JsonValue elem;
            if (!parseValue(elem, depth)) return false;
            out.arrayVal.push_back(std::move(elem));
            skipWs();
            if (cur_ < end_ && *cur_ == ',') { ++cur_; continue; }
            if (cur_ < end_ && *cur_ == ']') { ++cur_; return true; }
            err_ = "Expected ',' or ']'";
            return false;
        }
        err_ = "Unterminated array";
        return false;
    }

    bool parseObject(JsonValue& out, int depth) {
        ++cur_; // '{'
        out.type = JsonValue::Type::Object;
        skipWs();
        if (cur_ < end_ && *cur_ == '}') { ++cur_; return true; }
        while (cur_ < end_) {
            skipWs();
            std::string key;
            if (!parseRawString(key)) return false;
            skipWs();
            if (cur_ >= end_ || *cur_ != ':') { err_ = "Expected ':'"; return false; }
            ++cur_;
            JsonValue val;
            if (!parseValue(val, depth)) return false;
            out.objVal[std::move(key)] = std::move(val);
            skipWs();
            if (cur_ < end_ && *cur_ == ',') { ++cur_; continue; }
            if (cur_ < end_ && *cur_ == '}') { ++cur_; return true; }
            err_ = "Expected ',' or '}'";
            return false;
        }
        err_ = "Unterminated object";
        return false;
    }
};

} // namespace

bool parseJson(const char* data, size_t len, JsonValue& outValue, std::string& outError) {
    Parser p(data, len);
    return p.parse(outValue, outError);
}

} // namespace kp
