#pragma once
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace pw_json {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool bval = false;
    double nval = 0.0;
    int64_t ival = 0;
    std::string sval;
    std::vector<Value> arr;
    std::map<std::string, Value> obj;

    bool is_null() const { return type == Type::Null; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_number() const { return type == Type::Number; }
    bool is_string() const { return type == Type::String; }
    bool is_array() const { return type == Type::Array; }
    bool is_object() const { return type == Type::Object; }

    static Value make_null() { return Value{}; }
    static Value make_bool(bool b) { Value v; v.type = Type::Bool; v.bval = b; return v; }
    static Value make_int(int64_t i) { Value v; v.type = Type::Number; v.ival = i; v.nval = static_cast<double>(i); return v; }
    static Value make_number(double d) { Value v; v.type = Type::Number; v.nval = d; v.ival = static_cast<int64_t>(d); return v; }
    static Value make_string(std::string s) { Value v; v.type = Type::String; v.sval = std::move(s); return v; }
    static Value make_array() { Value v; v.type = Type::Array; return v; }
    static Value make_object() { Value v; v.type = Type::Object; return v; }

    const Value *find(const std::string &key) const {
        if (type != Type::Object) return nullptr;
        auto it = obj.find(key);
        return it == obj.end() ? nullptr : &it->second;
    }
    std::string get_string(const std::string &key, const std::string &def = "") const {
        const Value *v = find(key);
        return (v && v->is_string()) ? v->sval : def;
    }
    int64_t get_int(const std::string &key, int64_t def = 0) const {
        const Value *v = find(key);
        return (v && v->is_number()) ? v->ival : def;
    }
    bool get_bool(const std::string &key, bool def = false) const {
        const Value *v = find(key);
        return (v && v->is_bool()) ? v->bval : def;
    }
};

class Parser {
public:
    explicit Parser(const std::string &src) : s_(src) {}

    bool parse(Value &out) {
        pos_ = 0;
        // Skip optional UTF-8 BOM
        if (s_.size() >= 3 &&
            static_cast<unsigned char>(s_[0]) == 0xEF &&
            static_cast<unsigned char>(s_[1]) == 0xBB &&
            static_cast<unsigned char>(s_[2]) == 0xBF) {
            pos_ = 3;
        }
        skip_ws();
        if (!parse_value(out, 0)) return false;
        skip_ws();
        return pos_ == s_.size();
    }

private:
    const std::string &s_;
    size_t pos_ = 0;

    void skip_ws() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
            ++pos_;
        }
    }

    static void append_utf8(std::string &out, uint32_t cp) {
        if (cp <= 0x7Fu) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0x10FFFFu) {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool parse_hex4(uint32_t &out) {
        if (pos_ + 4 > s_.size()) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(10 + c - 'A');
            else return false;
        }
        out = v;
        return true;
    }

    bool parse_string(std::string &out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) return false;
                char e = s_[pos_++];
                switch (e) {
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
                        if (!parse_hex4(cp)) return false;
                        if (cp >= 0xD800u && cp <= 0xDBFFu && pos_ + 2 <= s_.size() &&
                            s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            uint32_t lo = 0;
                            if (!parse_hex4(lo)) return false;
                            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                                cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default:
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_number(Value &out) {
        size_t start = pos_;
        if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
        bool has_digits = false;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            ++pos_;
            has_digits = true;
        }
        if (!has_digits) return false;
        bool is_float = false;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            is_float = true;
            ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        std::string tok = s_.substr(start, pos_ - start);
        out.type = Value::Type::Number;
        if (!is_float) {
            out.ival = std::strtoll(tok.c_str(), nullptr, 10);
            out.nval = static_cast<double>(out.ival);
        } else {
            out.nval = std::strtod(tok.c_str(), nullptr);
            out.ival = static_cast<int64_t>(out.nval);
        }
        return true;
    }

    bool parse_value(Value &out, int depth) {
        if (depth > 64) return false;
        skip_ws();
        if (pos_ >= s_.size()) return false;
        char c = s_[pos_];
        if (c == '"') {
            out.type = Value::Type::String;
            return parse_string(out.sval);
        }
        if (c == '{') {
            ++pos_;
            out = Value::make_object();
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
            for (;;) {
                skip_ws();
                std::string k;
                if (!parse_string(k)) return false;
                skip_ws();
                if (pos_ >= s_.size() || s_[pos_] != ':') return false;
                ++pos_;
                Value v;
                if (!parse_value(v, depth + 1)) return false;
                out.obj[std::move(k)] = std::move(v);
                skip_ws();
                if (pos_ >= s_.size()) return false;
                if (s_[pos_] == '}') { ++pos_; return true; }
                if (s_[pos_] != ',') return false;
                ++pos_;
            }
        }
        if (c == '[') {
            ++pos_;
            out = Value::make_array();
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
            for (;;) {
                Value v;
                if (!parse_value(v, depth + 1)) return false;
                out.arr.push_back(std::move(v));
                skip_ws();
                if (pos_ >= s_.size()) return false;
                if (s_[pos_] == ']') { ++pos_; return true; }
                if (s_[pos_] != ',') return false;
                ++pos_;
            }
        }
        if (s_.compare(pos_, 4, "true") == 0) { pos_ += 4; out = Value::make_bool(true); return true; }
        if (s_.compare(pos_, 5, "false") == 0) { pos_ += 5; out = Value::make_bool(false); return true; }
        if (s_.compare(pos_, 4, "null") == 0) { pos_ += 4; out = Value::make_null(); return true; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parse_number(out);
        }
        return false;
    }
};

inline bool parse(const std::string &src, Value &out) {
    Parser p(src);
    return p.parse(out);
}

inline void escape_string(std::string &out, const std::string &s) {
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
                if (c < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

inline void dump_impl(std::string &out, const Value &v, int indent) {
    auto pad = [&](int n) { out.append(static_cast<size_t>(n), ' '); };
    switch (v.type) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool: out += (v.bval ? "true" : "false"); break;
        case Value::Type::Number: {
            if (static_cast<double>(v.ival) == v.nval) {
                out += std::to_string(v.ival);
            } else {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.6g", v.nval);
                out += buf;
            }
            break;
        }
        case Value::Type::String:
            escape_string(out, v.sval);
            break;
        case Value::Type::Array:
            if (v.arr.empty()) { out += "[]"; break; }
            out += "[\n";
            for (size_t i = 0; i < v.arr.size(); ++i) {
                pad(indent + 2);
                dump_impl(out, v.arr[i], indent + 2);
                if (i + 1 < v.arr.size()) out.push_back(',');
                out.push_back('\n');
            }
            pad(indent);
            out.push_back(']');
            break;
        case Value::Type::Object:
            if (v.obj.empty()) { out += "{}"; break; }
            out += "{\n";
            size_t i = 0;
            for (const auto &kv : v.obj) {
                pad(indent + 2);
                escape_string(out, kv.first);
                out += ": ";
                dump_impl(out, kv.second, indent + 2);
                if (++i < v.obj.size()) out.push_back(',');
                out.push_back('\n');
            }
            pad(indent);
            out.push_back('}');
            break;
    }
}

inline std::string dump(const Value &v) {
    std::string out;
    out.reserve(512);
    dump_impl(out, v, 0);
    out.push_back('\n');
    return out;
}

} // namespace pw_json
