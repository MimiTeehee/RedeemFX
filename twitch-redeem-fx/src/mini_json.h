#pragma once
// Lightweight, dependency-free RFC 8259 JSON parser & serializer (C++20)

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace mini_json {

enum class Type { Null, Bool, Number, String, Array, Object };

struct Value {
    Type type = Type::Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<Value> arr;
    std::map<std::string, Value> obj;

    Value() = default;
    static Value make_null() { return Value{}; }
    static Value make_bool(bool v) { Value x; x.type = Type::Bool; x.b = v; return x; }
    static Value make_number(double v) { Value x; x.type = Type::Number; x.n = v; return x; }
    static Value make_string(std::string v) { Value x; x.type = Type::String; x.s = std::move(v); return x; }
    static Value make_array() { Value x; x.type = Type::Array; return x; }
    static Value make_object() { Value x; x.type = Type::Object; return x; }

    bool is_null() const { return type == Type::Null; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_number() const { return type == Type::Number; }
    bool is_string() const { return type == Type::String; }
    bool is_array() const { return type == Type::Array; }
    bool is_object() const { return type == Type::Object; }

    const Value *get(const std::string &key) const {
        if (type != Type::Object) return nullptr;
        auto it = obj.find(key);
        return (it != obj.end()) ? &it->second : nullptr;
    }

    std::string get_string(const std::string &key, const std::string &def = "") const {
        const Value *v = get(key);
        return (v && v->is_string()) ? v->s : def;
    }

    double get_number(const std::string &key, double def = 0.0) const {
        const Value *v = get(key);
        return (v && v->is_number()) ? v->n : def;
    }

    int64_t get_int(const std::string &key, int64_t def = 0) const {
        const Value *v = get(key);
        return (v && v->is_number()) ? static_cast<int64_t>(v->n) : def;
    }

    bool get_bool(const std::string &key, bool def = false) const {
        const Value *v = get(key);
        return (v && v->is_bool()) ? v->b : def;
    }

    void set(const std::string &key, Value v) {
        if (type != Type::Object) {
            type = Type::Object;
            obj.clear();
        }
        obj[key] = std::move(v);
    }

    void push_back(Value v) {
        if (type != Type::Array) {
            type = Type::Array;
            arr.clear();
        }
        arr.push_back(std::move(v));
    }
};

inline std::string escape_string(const std::string &in) {
    std::string out;
    out.reserve(in.size() + 8);
    out.push_back('"');
    for (unsigned char c : in) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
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

inline void dump_impl(const Value &v, std::string &out, bool pretty, int indent) {
    auto add_indent = [&](int lvl) {
        if (!pretty) return;
        out.push_back('\n');
        out.append(static_cast<size_t>(lvl) * 2, ' ');
    };
    switch (v.type) {
        case Type::Null:
            out += "null";
            break;
        case Type::Bool:
            out += v.b ? "true" : "false";
            break;
        case Type::Number: {
            if (!std::isfinite(v.n)) {
                out += "0";
            } else if (std::floor(v.n) == v.n && std::fabs(v.n) < 9e15) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v.n));
                out += buf;
            } else {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.6g", v.n);
                out += buf;
            }
            break;
        }
        case Type::String:
            out += escape_string(v.s);
            break;
        case Type::Array: {
            out.push_back('[');
            for (size_t i = 0; i < v.arr.size(); ++i) {
                if (i > 0) out.push_back(',');
                if (pretty) add_indent(indent + 1);
                dump_impl(v.arr[i], out, pretty, indent + 1);
            }
            if (!v.arr.empty() && pretty) add_indent(indent);
            out.push_back(']');
            break;
        }
        case Type::Object: {
            out.push_back('{');
            bool first = true;
            for (const auto &[k, val] : v.obj) {
                if (!first) out.push_back(',');
                first = false;
                if (pretty) add_indent(indent + 1);
                out += escape_string(k);
                out += pretty ? ": " : ":";
                dump_impl(val, out, pretty, indent + 1);
            }
            if (!v.obj.empty() && pretty) add_indent(indent);
            out.push_back('}');
            break;
        }
    }
}

inline std::string dump(const Value &v, bool pretty = false) {
    std::string out;
    dump_impl(v, out, pretty, 0);
    return out;
}

class Parser {
    const std::string &src;
    size_t pos = 0;
    int depth = 0;

    void skip_ws() {
        while (pos < src.size()) {
            char c = src[pos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos;
            else break;
        }
    }

    static void append_utf8(std::string &out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0x10FFFF) {
            out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool parse_hex4(uint32_t &out_val) {
        if (pos + 4 > src.size()) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = src[pos++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(10 + c - 'A');
            else return false;
        }
        out_val = v;
        return true;
    }

    bool parse_string(std::string &out) {
        if (pos >= src.size() || src[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < src.size()) {
            char c = src[pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos >= src.size()) return false;
                char esc = src[pos++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos + 2 <= src.size() && src[pos] == '\\' && src[pos + 1] == 'u') {
                            pos += 2;
                            uint32_t low = 0;
                            if (!parse_hex4(low)) return false;
                            if (low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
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
        size_t start = pos;
        if (pos < src.size() && src[pos] == '-') ++pos;
        if (pos >= src.size() || (src[pos] < '0' || src[pos] > '9')) return false;
        while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9') ++pos;
        if (pos < src.size() && src[pos] == '.') {
            ++pos;
            if (pos >= src.size() || src[pos] < '0' || src[pos] > '9') return false;
            while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9') ++pos;
        }
        if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E')) {
            ++pos;
            if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) ++pos;
            if (pos >= src.size() || src[pos] < '0' || src[pos] > '9') return false;
            while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9') ++pos;
        }
        std::string sub = src.substr(start, pos - start);
        char *endptr = nullptr;
        double d = std::strtod(sub.c_str(), &endptr);
        if (endptr == sub.c_str()) return false;
        out = Value::make_number(d);
        return true;
    }

    bool parse_value(Value &out) {
        if (++depth > 128) return false;
        skip_ws();
        if (pos >= src.size()) { --depth; return false; }
        char c = src[pos];
        bool ok = false;
        if (c == '"') {
            std::string s;
            ok = parse_string(s);
            if (ok) out = Value::make_string(std::move(s));
        } else if (c == '{') {
            ++pos;
            out = Value::make_object();
            skip_ws();
            if (pos < src.size() && src[pos] == '}') {
                ++pos;
                ok = true;
            } else {
                while (pos < src.size()) {
                    skip_ws();
                    std::string k;
                    if (!parse_string(k)) { ok = false; break; }
                    skip_ws();
                    if (pos >= src.size() || src[pos] != ':') { ok = false; break; }
                    ++pos;
                    Value val;
                    if (!parse_value(val)) { ok = false; break; }
                    out.obj[std::move(k)] = std::move(val);
                    skip_ws();
                    if (pos < src.size() && src[pos] == ',') { ++pos; continue; }
                    if (pos < src.size() && src[pos] == '}') { ++pos; ok = true; break; }
                    ok = false;
                    break;
                }
            }
        } else if (c == '[') {
            ++pos;
            out = Value::make_array();
            skip_ws();
            if (pos < src.size() && src[pos] == ']') {
                ++pos;
                ok = true;
            } else {
                while (pos < src.size()) {
                    Value elem;
                    if (!parse_value(elem)) { ok = false; break; }
                    out.arr.push_back(std::move(elem));
                    skip_ws();
                    if (pos < src.size() && src[pos] == ',') { ++pos; continue; }
                    if (pos < src.size() && src[pos] == ']') { ++pos; ok = true; break; }
                    ok = false;
                    break;
                }
            }
        } else if (src.compare(pos, 4, "true") == 0) {
            pos += 4;
            out = Value::make_bool(true);
            ok = true;
        } else if (src.compare(pos, 5, "false") == 0) {
            pos += 5;
            out = Value::make_bool(false);
            ok = true;
        } else if (src.compare(pos, 4, "null") == 0) {
            pos += 4;
            out = Value::make_null();
            ok = true;
        } else {
            ok = parse_number(out);
        }
        --depth;
        return ok;
    }

public:
    explicit Parser(const std::string &s) : src(s) {}

    bool parse(Value &out) {
        if (!parse_value(out)) return false;
        skip_ws();
        return pos == src.size();
    }
};

inline bool parse(const std::string &s, Value &out) {
    Parser p(s);
    return p.parse(out);
}

} // namespace mini_json
