// Moonlight XR for Frame: a small JSON value (parse and dump) for the native helpers. GPLv3.
// Numbers keep their source text, so a file read and written back is not reformatted; objects keep
// the order of their keys (as Python's json does). dump() writes what Python's json.dumps writes
// with ensure_ascii: non-ASCII as \uXXXX, ", " and ": " separators (or newline and indent).
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mlxr {

class Json {
public:
    enum Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    static Json null() { return Json(); }
    static Json boolean(bool b) { Json j; j.type_ = Bool; j.b_ = b; return j; }
    static Json number(long long v) { Json j; j.type_ = Number; j.s_ = std::to_string(v); return j; }
    static Json numberText(std::string t) { Json j; j.type_ = Number; j.s_ = std::move(t); return j; }
    static Json str(std::string s) { Json j; j.type_ = String; j.s_ = std::move(s); return j; }
    static Json array() { Json j; j.type_ = Array; return j; }
    static Json object() { Json j; j.type_ = Object; return j; }

    // Parses a whole document; nullopt on any error (trailing text included).
    static std::optional<Json> parse(const std::string& text);

    Type type() const { return type_; }
    bool isObject() const { return type_ == Object; }
    bool isArray() const { return type_ == Array; }
    bool isString() const { return type_ == String; }
    bool isNumber() const { return type_ == Number; }
    bool isBool() const { return type_ == Bool; }
    bool isNull() const { return type_ == Null; }

    const std::string& text() const { return s_; }            // String value, or a number's text
    double asDouble(double fallback = 0) const;
    bool asBool() const { return b_; }
    const std::vector<Json>& items() const { return arr_; }
    std::vector<Json>& items() { return arr_; }
    const std::vector<std::pair<std::string, Json>>& members() const { return obj_; }

    // Object access: nullptr when absent or not an object.
    const Json* find(const std::string& key) const;
    Json* find(const std::string& key);
    std::string stringOr(const std::string& key, const std::string& fallback) const;
    // Sets (or appends) a member, keeping the position of an existing key.
    void set(const std::string& key, Json value);
    void push(Json value) { arr_.push_back(std::move(value)); }

    // indent < 0: one line with ", " and ": " (Python's default); otherwise newlines and `indent` spaces.
    std::string dump(int indent = -1) const;

private:
    void dumpTo(std::string& out, int indent, int depth) const;
    Type type_ = Null;
    bool b_ = false;
    std::string s_;
    std::vector<Json> arr_;
    std::vector<std::pair<std::string, Json>> obj_;
};

// A JSON string literal: "..." with \uXXXX for everything outside printable ASCII (safe to paste into JavaScript).
std::string jsonString(const std::string& text);

}  // namespace mlxr
