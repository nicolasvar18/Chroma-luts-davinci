#include "MiniJson.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <cmath>
#include <algorithm>

namespace Chroma {

static const Json kNullJson;

double Json::asNumber(double def) const {
    if (isNumber()) return m_number;
    if (isBool()) return m_bool ? 1.0 : 0.0;
    if (isString()) {
        char* end = nullptr;
        double v = std::strtod(m_string.c_str(), &end);
        if (end && end != m_string.c_str()) return v;
    }
    return def;
}

const Json& Json::at(size_t i) const {
    if (!isArray() || i >= m_array.size()) return kNullJson;
    return m_array[i];
}

const Json& Json::operator[](const std::string& key) const {
    if (!isObject()) return kNullJson;
    auto it = m_object.find(key);
    return (it == m_object.end()) ? kNullJson : it->second;
}

static std::string NormKey(const std::string& k) {
    std::string out;
    for (char c : k) {
        if (c == '_' || c == '-' || c == ' ') continue;
        out += (char)std::tolower((unsigned char)c);
    }
    return out;
}

const Json& Json::find(const std::string& key) const {
    if (!isObject()) return kNullJson;
    auto it = m_object.find(key);
    if (it != m_object.end()) return it->second;
    std::string want = NormKey(key);
    for (const auto& kv : m_object) {
        if (NormKey(kv.first) == want) return kv.second;
    }
    return kNullJson;
}

std::string Json::Escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) { char buf[8]; std::snprintf(buf, sizeof(buf), "\\u%04x", c); out += buf; }
                else out += (char)c;
        }
    }
    return out;
}

std::string Json::dump() const {
    switch (m_type) {
        case Type::Null: return "null";
        case Type::Bool: return m_bool ? "true" : "false";
        case Type::Number: {
            char buf[64];
            if (std::fabs(m_number - std::round(m_number)) < 1e-9 && std::fabs(m_number) < 1e15) std::snprintf(buf, sizeof(buf), "%.0f", m_number);
            else std::snprintf(buf, sizeof(buf), "%.6g", m_number);
            return buf;
        }
        case Type::String: return "\"" + Escape(m_string) + "\"";
        case Type::Array: {
            std::string out = "[";
            for (size_t i = 0; i < m_array.size(); ++i) { if (i) out += ","; out += m_array[i].dump(); }
            return out + "]";
        }
        case Type::Object: {
            std::string out = "{";
            bool first = true;
            for (const auto& kv : m_object) {
                if (!first) out += ",";
                first = false;
                out += "\"" + Escape(kv.first) + "\":" + kv.second.dump();
            }
            return out + "}";
        }
    }
    return "null";
}

// ---------------------------------------------------------------------
// Parser
// ---------------------------------------------------------------------
namespace {
struct Parser {
    const std::string& s;
    size_t i = 0;
    std::string err;
    explicit Parser(const std::string& text) : s(text) {}

    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }
    bool fail(const char* m) { if (err.empty()) { char buf[128]; std::snprintf(buf, sizeof(buf), "%s at offset %zu", m, i); err = buf; } return false; }

    static void AppendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
        else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
    }

    bool parseString(std::string& out) {
        if (i >= s.size() || s[i] != '\"') return fail("expected string");
        ++i;
        while (i < s.size()) {
            char c = s[i++];
            if (c == '\"') return true;
            if (c == '\\') {
                if (i >= s.size()) return fail("bad escape");
                char e = s[i++];
                switch (e) {
                    case '\"': out += '\"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        if (i + 4 > s.size()) return fail("bad unicode escape");
                        unsigned cp = (unsigned)std::strtoul(s.substr(i, 4).c_str(), nullptr, 16);
                        i += 4;
                        if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                            unsigned lo = (unsigned)std::strtoul(s.substr(i + 2, 4).c_str(), nullptr, 16);
                            if (lo >= 0xDC00 && lo <= 0xDFFF) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); i += 6; }
                        }
                        AppendUtf8(out, cp);
                        break;
                    }
                    default: return fail("bad escape");
                }
            } else {
                out += c;
            }
        }
        return fail("unterminated string");
    }

    bool parseValue(Json& out) {
        ws();
        if (i >= s.size()) return fail("unexpected end");
        char c = s[i];
        if (c == '{') {
            ++i;
            out = Json::Object();
            ws();
            if (i < s.size() && s[i] == '}') { ++i; return true; }
            while (true) {
                ws();
                std::string key;
                if (!parseString(key)) return false;
                ws();
                if (i >= s.size() || s[i] != ':') return fail("expected ':'");
                ++i;
                Json v;
                if (!parseValue(v)) return false;
                out.set(key, v);
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; return true; }
                return fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            ++i;
            out = Json::Array();
            ws();
            if (i < s.size() && s[i] == ']') { ++i; return true; }
            while (true) {
                Json v;
                if (!parseValue(v)) return false;
                out.push(v);
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; return true; }
                return fail("expected ',' or ']'");
            }
        }
        if (c == '\"') {
            std::string str;
            if (!parseString(str)) return false;
            out = Json::String(str);
            return true;
        }
        if (s.compare(i, 4, "true") == 0) { i += 4; out = Json::Bool(true); return true; }
        if (s.compare(i, 5, "false") == 0) { i += 5; out = Json::Bool(false); return true; }
        if (s.compare(i, 4, "null") == 0) { i += 4; out = Json::Null(); return true; }
        if (c == '-' || c == '+' || std::isdigit((unsigned char)c)) {
            char* end = nullptr;
            double v = std::strtod(s.c_str() + i, &end);
            if (!end || end == s.c_str() + i) return fail("bad number");
            i = (size_t)(end - s.c_str());
            out = Json::Number(v);
            return true;
        }
        return fail("unexpected character");
    }
};
} // namespace

bool Json::Parse(const std::string& text, Json& out, std::string* error) {
    Parser p(text);
    bool ok = p.parseValue(out);
    if (ok) { p.ws(); }
    if (!ok && error) *error = p.err;
    return ok;
}

} // namespace Chroma
