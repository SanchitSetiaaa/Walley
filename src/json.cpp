#include "json.h"

#include <cstdio>
#include <cstdlib>

namespace walley {

static const Json kNullJson;

class JsonParser {
public:
    explicit JsonParser(const std::string& t) : t_(t) {}

    bool ParseValue(Json& out, int depth = 0) {
        if (depth > 64) return false;
        Ws();
        if (p_ >= t_.size()) return false;
        char c = t_[p_];
        if (c == '{') return ParseObject(out, depth);
        if (c == '[') return ParseArray(out, depth);
        if (c == '"') { out.type_ = Json::String; return ParseString(out.s_); }
        if (c == 't' && t_.compare(p_, 4, "true") == 0) { p_ += 4; out.type_ = Json::Bool; out.b_ = true; return true; }
        if (c == 'f' && t_.compare(p_, 5, "false") == 0) { p_ += 5; out.type_ = Json::Bool; out.b_ = false; return true; }
        if (c == 'n' && t_.compare(p_, 4, "null") == 0) { p_ += 4; out.type_ = Json::Null; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const char* start = t_.c_str() + p_;
            char* end = nullptr;
            out.n_ = strtod(start, &end);
            if (end == start) return false;
            p_ += (size_t)(end - start);
            out.type_ = Json::Number;
            return true;
        }
        return false;
    }

    void Ws() {
        while (p_ < t_.size()) {
            char c = t_[p_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { ++p_; continue; }
            // Tolerate // and /* */ comments, some hand-edited project.json files contain them.
            if (c == '/' && p_ + 1 < t_.size() && t_[p_ + 1] == '/') {
                while (p_ < t_.size() && t_[p_] != '\n') ++p_;
                continue;
            }
            if (c == '/' && p_ + 1 < t_.size() && t_[p_ + 1] == '*') {
                size_t e = t_.find("*/", p_ + 2);
                p_ = e == std::string::npos ? t_.size() : e + 2;
                continue;
            }
            break;
        }
    }

    size_t pos() const { return p_; }

private:
    bool ParseObject(Json& out, int depth) {
        out.type_ = Json::Object;
        ++p_;
        Ws();
        if (p_ < t_.size() && t_[p_] == '}') { ++p_; return true; }
        while (p_ < t_.size()) {
            Ws();
            std::string key;
            if (p_ >= t_.size() || t_[p_] != '"' || !ParseString(key)) return false;
            Ws();
            if (p_ >= t_.size() || t_[p_] != ':') return false;
            ++p_;
            Json v;
            if (!ParseValue(v, depth + 1)) return false;
            out.obj_.emplace_back(std::move(key), std::move(v));
            Ws();
            if (p_ < t_.size() && t_[p_] == ',') { ++p_; Ws(); if (p_ < t_.size() && t_[p_] == '}') { ++p_; return true; } continue; }
            if (p_ < t_.size() && t_[p_] == '}') { ++p_; return true; }
            return false;
        }
        return false;
    }

    bool ParseArray(Json& out, int depth) {
        out.type_ = Json::Array;
        ++p_;
        Ws();
        if (p_ < t_.size() && t_[p_] == ']') { ++p_; return true; }
        while (p_ < t_.size()) {
            Json v;
            if (!ParseValue(v, depth + 1)) return false;
            out.arr_.push_back(std::move(v));
            Ws();
            if (p_ < t_.size() && t_[p_] == ',') { ++p_; Ws(); if (p_ < t_.size() && t_[p_] == ']') { ++p_; return true; } continue; }
            if (p_ < t_.size() && t_[p_] == ']') { ++p_; return true; }
            return false;
        }
        return false;
    }

    static void AppendUtf8(std::string& s, unsigned cp) {
        if (cp < 0x80) s += (char)cp;
        else if (cp < 0x800) { s += (char)(0xC0 | (cp >> 6)); s += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { s += (char)(0xE0 | (cp >> 12)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
        else { s += (char)(0xF0 | (cp >> 18)); s += (char)(0x80 | ((cp >> 12) & 0x3F)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
    }

    bool Hex4(unsigned& v) {
        if (p_ + 4 > t_.size()) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = t_[p_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    bool ParseString(std::string& out) {
        ++p_;  // opening quote
        while (p_ < t_.size()) {
            char c = t_[p_++];
            if (c == '"') return true;
            if (c != '\\') { out += c; continue; }
            if (p_ >= t_.size()) return false;
            char e = t_[p_++];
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
                    if (!Hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && p_ + 6 <= t_.size() && t_[p_] == '\\' && t_[p_ + 1] == 'u') {
                        p_ += 2;
                        unsigned lo;
                        if (!Hex4(lo)) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }

    const std::string& t_;
    size_t p_ = 0;
};

Json Json::Parse(const std::string& text, bool* ok) {
    Json j;
    JsonParser p(text);
    bool good = p.ParseValue(j);
    if (ok) *ok = good;
    if (!good) return Json();
    return j;
}

const Json& Json::operator[](const std::string& key) const {
    if (type_ != Object) return kNullJson;
    for (auto& kv : obj_)
        if (kv.first == key) return kv.second;
    return kNullJson;
}

const Json& Json::operator[](size_t index) const {
    if (type_ != Array || index >= arr_.size()) return kNullJson;
    return arr_[index];
}

size_t Json::size() const {
    if (type_ == Array) return arr_.size();
    if (type_ == Object) return obj_.size();
    return 0;
}

void Json::Set(const std::string& key, Json value) {
    if (type_ != Object) { *this = MakeObject(); }
    for (auto& kv : obj_)
        if (kv.first == key) { kv.second = std::move(value); return; }
    obj_.emplace_back(key, std::move(value));
}

std::string JsonEscape(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
                else o += (char)c;
        }
    }
    return o + "\"";
}

std::string Json::Dump() const {
    switch (type_) {
        case Null: return "null";
        case Bool: return b_ ? "true" : "false";
        case Number: {
            char b[64];
            if (n_ == (double)(long long)n_ && n_ < 1e15 && n_ > -1e15) snprintf(b, sizeof b, "%lld", (long long)n_);
            else snprintf(b, sizeof b, "%.10g", n_);
            return b;
        }
        case String: return JsonEscape(s_);
        case Array: {
            std::string o = "[";
            for (size_t i = 0; i < arr_.size(); ++i) { if (i) o += ","; o += arr_[i].Dump(); }
            return o + "]";
        }
        case Object: {
            std::string o = "{";
            for (size_t i = 0; i < obj_.size(); ++i) {
                if (i) o += ",";
                o += JsonEscape(obj_[i].first) + ":" + obj_[i].second.Dump();
            }
            return o + "}";
        }
    }
    return "null";
}

}  // namespace walley
