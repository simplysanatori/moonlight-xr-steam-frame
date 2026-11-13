// Moonlight XR for Frame: a small JSON value (parse and dump). GPLv3.
#include "json.h"

#include <cstdio>
#include <cstdlib>

namespace mlxr {

namespace {

struct Parser {
    const std::string& s;
    size_t i = 0;
    int depth = 0;

    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++; }

    static void utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) { out += (char)(0xC0 | cp >> 6); out += (char)(0x80 | (cp & 63)); }
        else if (cp < 0x10000) { out += (char)(0xE0 | cp >> 12); out += (char)(0x80 | (cp >> 6 & 63)); out += (char)(0x80 | (cp & 63)); }
        else { out += (char)(0xF0 | cp >> 18); out += (char)(0x80 | (cp >> 12 & 63)); out += (char)(0x80 | (cp >> 6 & 63)); out += (char)(0x80 | (cp & 63)); }
    }

    bool hex4(unsigned& v) {
        if (i + 4 > s.size()) return false;
        v = 0;
        for (int k = 0; k < 4; k++) {
            char c = s[i + k];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return false;
        }
        i += 4;
        return true;
    }

    bool string(std::string& out) {
        if (i >= s.size() || s[i] != '"') return false;
        i++;
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if ((unsigned char)c < 0x20) return false;
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) return false;
            char e = s[i++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp;
                if (!hex4(cp)) return false;
                if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                    size_t save = i;
                    i += 2;
                    unsigned lo;
                    if (hex4(lo) && lo >= 0xDC00 && lo < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    else i = save;
                }
                utf8(out, cp);
                break;
            }
            default: return false;
            }
        }
        return false;
    }

    bool value(Json& out) {
        if (++depth > 200) return false;
        ws();
        if (i >= s.size()) return false;
        char c = s[i];
        bool ok = false;
        if (c == '{') {
            i++;
            out = Json::object();
            ws();
            if (i < s.size() && s[i] == '}') { i++; ok = true; }
            else {
                while (true) {
                    ws();
                    std::string k;
                    if (!string(k)) break;
                    ws();
                    if (i >= s.size() || s[i++] != ':') break;
                    Json v;
                    if (!value(v)) break;
                    out.set(k, std::move(v));
                    ws();
                    if (i < s.size() && s[i] == ',') { i++; continue; }
                    if (i < s.size() && s[i] == '}') { i++; ok = true; }
                    break;
                }
            }
        } else if (c == '[') {
            i++;
            out = Json::array();
            ws();
            if (i < s.size() && s[i] == ']') { i++; ok = true; }
            else {
                while (true) {
                    Json v;
                    if (!value(v)) break;
                    out.push(std::move(v));
                    ws();
                    if (i < s.size() && s[i] == ',') { i++; continue; }
                    if (i < s.size() && s[i] == ']') { i++; ok = true; }
                    break;
                }
            }
        } else if (c == '"') {
            std::string v;
            ok = string(v);
            if (ok) out = Json::str(std::move(v));
        } else if (s.compare(i, 4, "true") == 0) { i += 4; out = Json::boolean(true); ok = true; }
        else if (s.compare(i, 5, "false") == 0) { i += 5; out = Json::boolean(false); ok = true; }
        else if (s.compare(i, 4, "null") == 0) { i += 4; out = Json::null(); ok = true; }
        else if (c == '-' || (c >= '0' && c <= '9')) {
            size_t b = i;
            if (s[i] == '-') i++;
            size_t digits = 0;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') { i++; digits++; }
            if (digits && i < s.size() && s[i] == '.') {
                i++;
                size_t frac = 0;
                while (i < s.size() && s[i] >= '0' && s[i] <= '9') { i++; frac++; }
                if (!frac) digits = 0;
            }
            if (digits && i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
                i++;
                if (i < s.size() && (s[i] == '+' || s[i] == '-')) i++;
                size_t ex = 0;
                while (i < s.size() && s[i] >= '0' && s[i] <= '9') { i++; ex++; }
                if (!ex) digits = 0;
            }
            ok = digits > 0;
            if (ok) out = Json::numberText(s.substr(b, i - b));
        }
        depth--;
        return ok;
    }
};

}  // namespace

std::optional<Json> Json::parse(const std::string& text) {
    Parser p{text};
    Json v;
    if (!p.value(v)) return std::nullopt;
    p.ws();
    if (p.i != text.size()) return std::nullopt;
    return v;
}

double Json::asDouble(double fallback) const {
    if (type_ != Number) return fallback;
    return std::strtod(s_.c_str(), nullptr);
}

const Json* Json::find(const std::string& key) const {
    if (type_ != Object) return nullptr;
    for (auto& m : obj_) if (m.first == key) return &m.second;
    return nullptr;
}

Json* Json::find(const std::string& key) {
    if (type_ != Object) return nullptr;
    for (auto& m : obj_) if (m.first == key) return &m.second;
    return nullptr;
}

std::string Json::stringOr(const std::string& key, const std::string& fallback) const {
    const Json* j = find(key);
    return j && j->isString() ? j->s_ : fallback;
}

void Json::set(const std::string& key, Json value) {
    if (type_ != Object) { type_ = Object; obj_.clear(); }
    for (auto& m : obj_) if (m.first == key) { m.second = std::move(value); return; }
    obj_.emplace_back(key, std::move(value));
}

std::string jsonString(const std::string& text) {
    std::string out = "\"";
    size_t i = 0;
    auto put16 = [&](unsigned u) { char b[16]; std::snprintf(b, sizeof b, "\\u%04x", u); out += b; };
    while (i < text.size()) {
        unsigned char c = text[i];
        if (c < 0x80) {
            i++;
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) put16(c);
                else out += (char)c;
            }
            continue;
        }
        unsigned cp = 0xFFFD;
        int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (n > 0 && i + (size_t)n < text.size()) {
            unsigned v = c & (0x3F >> n);
            bool good = true;
            for (int k = 1; k <= n; k++) {
                unsigned char cc = text[i + k];
                if ((cc & 0xC0) != 0x80) { good = false; break; }
                v = v << 6 | (cc & 0x3F);
            }
            if (good) { cp = v; i += n + 1; } else i++;
        } else i++;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            put16(0xD800 + (cp >> 10));
            put16(0xDC00 + (cp & 0x3FF));
        } else put16(cp);
    }
    return out + "\"";
}

void Json::dumpTo(std::string& out, int indent, int depth) const {
    auto nl = [&](int d) { if (indent >= 0) { out += '\n'; out.append((size_t)indent * d, ' '); } };
    switch (type_) {
    case Null: out += "null"; break;
    case Bool: out += b_ ? "true" : "false"; break;
    case Number: out += s_; break;
    case String: out += jsonString(s_); break;
    case Array:
        if (arr_.empty()) { out += "[]"; break; }
        out += '[';
        for (size_t k = 0; k < arr_.size(); k++) {
            if (k) out += indent >= 0 ? "," : ", ";
            nl(depth + 1);
            arr_[k].dumpTo(out, indent, depth + 1);
        }
        nl(depth);
        out += ']';
        break;
    case Object:
        if (obj_.empty()) { out += "{}"; break; }
        out += '{';
        for (size_t k = 0; k < obj_.size(); k++) {
            if (k) out += indent >= 0 ? "," : ", ";
            nl(depth + 1);
            out += jsonString(obj_[k].first) + ": ";
            obj_[k].second.dumpTo(out, indent, depth + 1);
        }
        nl(depth);
        out += '}';
        break;
    }
}

std::string Json::dump(int indent) const {
    std::string out;
    dumpTo(out, indent, 0);
    return out;
}

}  // namespace mlxr
