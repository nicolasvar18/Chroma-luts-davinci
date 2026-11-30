#ifndef _CHROMA_MINI_JSON_H_
#define _CHROMA_MINI_JSON_H_

// Tiny JSON value / parser / writer (enough for chat-completion requests and replies).
#include <string>
#include <vector>
#include <map>
#include <memory>

namespace Chroma {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() : m_type(Type::Null) {}
    static Json Null() { return Json(); }
    static Json Bool(bool b) { Json j; j.m_type = Type::Bool; j.m_bool = b; return j; }
    static Json Number(double d) { Json j; j.m_type = Type::Number; j.m_number = d; return j; }
    static Json String(const std::string& s) { Json j; j.m_type = Type::String; j.m_string = s; return j; }
    static Json Array() { Json j; j.m_type = Type::Array; return j; }
    static Json Object() { Json j; j.m_type = Type::Object; return j; }

    Type type() const { return m_type; }
    bool isNull() const { return m_type == Type::Null; }
    bool isBool() const { return m_type == Type::Bool; }
    bool isNumber() const { return m_type == Type::Number; }
    bool isString() const { return m_type == Type::String; }
    bool isArray() const { return m_type == Type::Array; }
    bool isObject() const { return m_type == Type::Object; }

    bool asBool(bool def = false) const { return isBool() ? m_bool : (isNumber() ? m_number != 0.0 : def); }
    double asNumber(double def = 0.0) const;
    const std::string& asString() const { static const std::string empty; return isString() ? m_string : empty; }
    size_t size() const { return isArray() ? m_array.size() : (isObject() ? m_object.size() : 0); }

    // Array access
    const Json& at(size_t i) const;
    Json& push(const Json& v) { m_type = Type::Array; m_array.push_back(v); return *this; }
    // Object access
    bool has(const std::string& key) const { return isObject() && m_object.count(key) > 0; }
    const Json& operator[](const std::string& key) const;
    Json& set(const std::string& key, const Json& v) { m_type = Type::Object; m_object[key] = v; return *this; }
    const std::map<std::string, Json>& items() const { return m_object; }
    const std::vector<Json>& elements() const { return m_array; }

    // Case-insensitive object lookup that also tolerates snake_case / camelCase differences
    const Json& find(const std::string& key) const;

    std::string dump() const;
    static bool Parse(const std::string& text, Json& out, std::string* error = nullptr);
    static std::string Escape(const std::string& s);

private:
    Type m_type;
    bool m_bool = false;
    double m_number = 0.0;
    std::string m_string;
    std::vector<Json> m_array;
    std::map<std::string, Json> m_object;
};

} // namespace Chroma

#endif
