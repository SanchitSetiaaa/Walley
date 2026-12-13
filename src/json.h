// Minimal JSON reader/writer, enough for Wallpaper Engine project.json files.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace walley {

class Json {
public:
    enum Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    static Json Parse(const std::string& text, bool* ok = nullptr);

    Type type() const { return type_; }
    bool isNull() const { return type_ == Null; }
    bool isObject() const { return type_ == Object; }
    bool isString() const { return type_ == String; }

    const Json& operator[](const std::string& key) const;
    const Json& operator[](size_t index) const;
    size_t size() const;
    const std::vector<std::pair<std::string, Json>>& items() const { return obj_; }

    std::string str(const std::string& def = "") const { return type_ == String ? s_ : def; }
    double num(double def = 0) const { return type_ == Number ? n_ : def; }
    bool boolean(bool def = false) const { return type_ == Bool ? b_ : def; }

    std::string Dump() const;

    // Builders.
    static Json MakeObject() { Json j; j.type_ = Object; return j; }
    static Json MakeString(const std::string& s) { Json j; j.type_ = String; j.s_ = s; return j; }
    void Set(const std::string& key, Json value);

private:
    friend class JsonParser;
    Type type_ = Null;
    bool b_ = false;
    double n_ = 0;
    std::string s_;
    std::vector<Json> arr_;
    std::vector<std::pair<std::string, Json>> obj_;
};

std::string JsonEscape(const std::string& s);

}  // namespace walley
