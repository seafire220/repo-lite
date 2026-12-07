// A small JSON reader (and writer): the puppet file's index, the animation library, settings and the core's
// messages and files. Parsed into a tree once; objects keep their members in order. Input is never trusted: nesting is limited and
// every error is reported, never thrown.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lite::json {

class Value {
public:
    enum class Kind : uint8_t { Null, Bool, Number, String, Array, Object };

    Kind kind() const { return kind_; }
    bool is_null() const { return kind_ == Kind::Null; }
    bool is_bool() const { return kind_ == Kind::Bool; }
    bool is_number() const { return kind_ == Kind::Number; }
    bool is_string() const { return kind_ == Kind::String; }
    bool is_array() const { return kind_ == Kind::Array; }
    bool is_object() const { return kind_ == Kind::Object; }

    double number(double fallback = 0.0) const { return kind_ == Kind::Number ? number_ : fallback; }
    bool boolean(bool fallback = false) const { return kind_ == Kind::Bool ? bool_ : fallback; }
    const std::string& string() const { return string_; }
    const std::vector<Value>& items() const { return items_; }
    const std::vector<std::pair<std::string, Value>>& members() const { return members_; }

    // An object's member, or nullptr.
    const Value* find(std::string_view key) const;
    // An object's member or an array's item; a null value when there is none.
    const Value& operator[](std::string_view key) const;
    const Value& operator[](size_t index) const;
    size_t size() const { return kind_ == Kind::Array ? items_.size() : members_.size(); }

    static Value make_number(double v) {
        Value out;
        out.kind_ = Kind::Number;
        out.number_ = v;
        return out;
    }
    static Value make_string(std::string v) {
        Value out;
        out.kind_ = Kind::String;
        out.string_ = std::move(v);
        return out;
    }
    static Value make_bool(bool v) {
        Value out;
        out.kind_ = Kind::Bool;
        out.bool_ = v;
        return out;
    }
    static Value make_array(std::vector<Value> items = {}) {
        Value out;
        out.kind_ = Kind::Array;
        out.items_ = std::move(items);
        return out;
    }
    static Value make_object() {
        Value out;
        out.kind_ = Kind::Object;
        return out;
    }

    // Changing a value (for the files the core keeps: settings, memories, conversations).
    // An object's member, added at the end or replaced where it is; a null value becomes an object first.
    Value& set(std::string_view key, Value v);
    // An object's member taken away; false if it had none.
    bool erase(std::string_view key);
    // An item added to an array; a null value becomes an array first.
    void push(Value v);
    Value* find(std::string_view key);
    std::vector<Value>& items() { return items_; }
    std::vector<std::pair<std::string, Value>>& members() { return members_; }

private:
    friend class Parser;
    Kind kind_ = Kind::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    std::vector<Value> items_;
    std::vector<std::pair<std::string, Value>> members_;
};

// Parse text into out. On malformed input returns false, with what and where in *error.
bool parse(std::string_view text, Value& out, std::string* error = nullptr, int max_depth = 64);

// A JSON string literal, quotes included (for writing messages).
std::string quote(std::string_view text);

// A value as JSON text, on one line. Whole numbers are written without a decimal point (as Python writes its
// integers); others in the shortest form that reads back the same.
std::string dump(const Value& value);
std::string number_text(double v);

}  // namespace lite::json
