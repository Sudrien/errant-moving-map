/*
 * mini_json.cpp -- see mini_json.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "mini_json.h"

#include <cstdlib>
#include <cstring>

namespace errant::json {
namespace {

/* src: chosen. GeoJSON nests four arrays deep; this is far past it, and
 * keeps a hostile file from using up the stack. */
constexpr int kMaxDepth = 64;

struct Parser {
    const std::string& s;
    size_t i{0};
    std::string err;

    void ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }

    bool fail(const char* what) {
        if (err.empty()) err = std::string(what) + " at byte " + std::to_string(i);
        return false;
    }

    static void utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xc0 | cp >> 6);
            out += static_cast<char>(0x80 | (cp & 0x3f));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xe0 | cp >> 12);
            out += static_cast<char>(0x80 | (cp >> 6 & 0x3f));
            out += static_cast<char>(0x80 | (cp & 0x3f));
        } else {
            out += static_cast<char>(0xf0 | cp >> 18);
            out += static_cast<char>(0x80 | (cp >> 12 & 0x3f));
            out += static_cast<char>(0x80 | (cp >> 6 & 0x3f));
            out += static_cast<char>(0x80 | (cp & 0x3f));
        }
    }

    bool hex4(unsigned& v) {
        if (i + 4 > s.size()) return false;
        v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    bool string(std::string& out) {
        ++i;    // the opening quote
        while (i < s.size() && s[i] != '"') {
            const char c = s[i++];
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i >= s.size()) return fail("a string ends inside an escape");
            const char e = s[i++];
            switch (e) {
                case '"': case '\\': case '/': out += e; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp;
                    if (!hex4(cp)) return fail("a bad \\u escape");
                    if (cp >= 0xd800 && cp < 0xdc00 && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                        i += 2;
                        unsigned lo;
                        if (!hex4(lo)) return fail("a bad \\u escape");
                        cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
                    }
                    utf8(out, cp);
                    break;
                }
                default: return fail("an unknown escape");
            }
        }
        if (i >= s.size()) return fail("a string with no end");
        ++i;
        return true;
    }

    bool value(Value& v, int depth) {
        if (depth > kMaxDepth) return fail("nested too deep");
        ws();
        if (i >= s.size()) return fail("nothing where a value was expected");
        const char c = s[i];
        if (c == '{') {
            v.type = Value::Type::Object;
            ++i;
            ws();
            if (i < s.size() && s[i] == '}') { ++i; return true; }
            for (;;) {
                ws();
                if (i >= s.size() || s[i] != '"') return fail("an object key was expected");
                std::pair<std::string, Value> m;
                if (!string(m.first)) return false;
                ws();
                if (i >= s.size() || s[i] != ':') return fail("':' was expected");
                ++i;
                if (!value(m.second, depth + 1)) return false;
                v.object.push_back(std::move(m));
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; return true; }
                return fail("',' or '}' was expected");
            }
        }
        if (c == '[') {
            v.type = Value::Type::Array;
            ++i;
            ws();
            if (i < s.size() && s[i] == ']') { ++i; return true; }
            for (;;) {
                v.array.emplace_back();
                if (!value(v.array.back(), depth + 1)) return false;
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; return true; }
                return fail("',' or ']' was expected");
            }
        }
        if (c == '"') {
            v.type = Value::Type::String;
            return string(v.string);
        }
        if (s.compare(i, 4, "true") == 0) { v.type = Value::Type::Bool; v.boolean = true; i += 4; return true; }
        if (s.compare(i, 5, "false") == 0) { v.type = Value::Type::Bool; i += 5; return true; }
        if (s.compare(i, 4, "null") == 0) { i += 4; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const char* start = s.c_str() + i;
            char* end = nullptr;
            v.type = Value::Type::Number;
            v.number = std::strtod(start, &end);
            if (end == start) return fail("a bad number");
            i += static_cast<size_t>(end - start);
            return true;
        }
        return fail("an unexpected character");
    }
};

} // namespace

const Value* Value::get(const char* key) const {
    for (const auto& m : object)
        if (m.first == key) return &m.second;
    return nullptr;
}

std::string Value::str(const char* key) const {
    const Value* v = get(key);
    return v && v->type == Type::String ? v->string : std::string();
}

bool parse(const std::string& text, Value& out, std::string& err) {
    Parser p{text};
    out = Value{};
    if (!p.value(out, 0)) {
        err = p.err;
        return false;
    }
    p.ws();
    if (p.i != text.size()) {
        err = "more after the value at byte " + std::to_string(p.i);
        return false;
    }
    return true;
}

} // namespace errant::json
