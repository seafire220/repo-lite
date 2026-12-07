#include "lite/json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lite::json {

namespace {
const Value& null_value() {
    static const Value none;
    return none;
}
}  // namespace

const Value* Value::find(std::string_view key) const {
    if (kind_ != Kind::Object) return nullptr;
    for (const auto& [name, value] : members_)
        if (name == key) return &value;
    return nullptr;
}

const Value& Value::operator[](std::string_view key) const {
    const Value* found = find(key);
    return found ? *found : null_value();
}

Value* Value::find(std::string_view key) {
    if (kind_ != Kind::Object) return nullptr;
    for (auto& [name, value] : members_)
        if (name == key) return &value;
    return nullptr;
}

Value& Value::set(std::string_view key, Value v) {
    if (kind_ == Kind::Null) kind_ = Kind::Object;
    for (auto& [name, value] : members_)
        if (name == key) return value = std::move(v);
    members_.emplace_back(std::string(key), std::move(v));
    return members_.back().second;
}

bool Value::erase(std::string_view key) {
    for (auto it = members_.begin(); it != members_.end(); ++it) {
        if (it->first == key) {
            members_.erase(it);
            return true;
        }
    }
    return false;
}

void Value::push(Value v) {
    if (kind_ == Kind::Null) kind_ = Kind::Array;
    items_.push_back(std::move(v));
}

const Value& Value::operator[](size_t index) const {
    if (kind_ != Kind::Array || index >= items_.size()) return null_value();
    return items_[index];
}

class Parser {
public:
    Parser(std::string_view text, int max_depth) : text_(text), max_depth_(max_depth) {}

    bool run(Value& out, std::string* error) {
        skip_space();
        bool ok = value(out, 0);
        if (ok) {
            skip_space();
            if (pos_ != text_.size()) ok = fail("unexpected text after the value");
        }
        if (!ok && error) {
            char where[48];
            std::snprintf(where, sizeof where, " (at byte %zu)", pos_);
            *error = message_ + where;
        }
        return ok;
    }

private:
    std::string_view text_;
    size_t pos_ = 0;
    int max_depth_;
    std::string message_;

    bool fail(const char* what) {
        if (message_.empty()) message_ = what;
        return false;
    }
    bool at_end() const { return pos_ >= text_.size(); }
    char peek() const { return at_end() ? '\0' : text_[pos_]; }
    void skip_space() {
        while (!at_end()) {
            char c = text_[pos_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
            ++pos_;
        }
    }
    bool literal(const char* word) {
        size_t n = std::strlen(word);
        if (text_.substr(pos_, n) != word) return fail("unknown word");
        pos_ += n;
        return true;
    }

    bool value(Value& out, int depth) {
        if (depth > max_depth_) return fail("nested too deeply");
        switch (peek()) {
            case '{': return object(out, depth);
            case '[': return array(out, depth);
            case '"':
                out.kind_ = Value::Kind::String;
                return string(out.string_);
            case 't':
                out.kind_ = Value::Kind::Bool;
                out.bool_ = true;
                return literal("true");
            case 'f':
                out.kind_ = Value::Kind::Bool;
                out.bool_ = false;
                return literal("false");
            case 'n':
                out.kind_ = Value::Kind::Null;
                return literal("null");
            default: return number(out);
        }
    }

    bool object(Value& out, int depth) {
        out.kind_ = Value::Kind::Object;
        ++pos_;
        skip_space();
        if (peek() == '}') {
            ++pos_;
            return true;
        }
        for (;;) {
            skip_space();
            if (peek() != '"') return fail("expected a member name");
            std::string key;
            if (!string(key)) return false;
            skip_space();
            if (peek() != ':') return fail("expected ':'");
            ++pos_;
            skip_space();
            out.members_.emplace_back(std::move(key), Value());
            if (!value(out.members_.back().second, depth + 1)) return false;
            skip_space();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == '}') {
                ++pos_;
                return true;
            }
            return fail("expected ',' or '}'");
        }
    }

    bool array(Value& out, int depth) {
        out.kind_ = Value::Kind::Array;
        ++pos_;
        skip_space();
        if (peek() == ']') {
            ++pos_;
            return true;
        }
        for (;;) {
            skip_space();
            out.items_.emplace_back();
            if (!value(out.items_.back(), depth + 1)) return false;
            skip_space();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == ']') {
                ++pos_;
                return true;
            }
            return fail("expected ',' or ']'");
        }
    }

    static void put_utf8(std::string& s, uint32_t c) {
        if (c < 0x80) {
            s += static_cast<char>(c);
        } else if (c < 0x800) {
            s += static_cast<char>(0xC0 | (c >> 6));
            s += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            s += static_cast<char>(0xE0 | (c >> 12));
            s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            s += static_cast<char>(0xF0 | (c >> 18));
            s += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (c & 0x3F));
        }
    }

    bool hex4(uint32_t& out) {
        if (pos_ + 4 > text_.size()) return fail("a \\u escape is cut short");
        out = 0;
        for (int i = 0; i < 4; ++i) {
            char c = text_[pos_++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= c - '0';
            else if (c >= 'a' && c <= 'f') out |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') out |= c - 'A' + 10;
            else return fail("a \\u escape is not hexadecimal");
        }
        return true;
    }

    bool string(std::string& out) {
        ++pos_;  // the opening quote
        for (;;) {
            if (at_end()) return fail("a string is not closed");
            char c = text_[pos_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return fail("a control character in a string");
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at_end()) return fail("a string is not closed");
            char e = text_[pos_++];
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
                    uint32_t code = 0;
                    if (!hex4(code)) return false;
                    if (code >= 0xD800 && code <= 0xDBFF) {  // a surrogate pair
                        uint32_t low = 0;
                        if (text_.substr(pos_, 2) != "\\u") return fail("a lone surrogate");
                        pos_ += 2;
                        if (!hex4(low)) return false;
                        if (low < 0xDC00 || low > 0xDFFF) return fail("a lone surrogate");
                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                    } else if (code >= 0xDC00 && code <= 0xDFFF) {
                        return fail("a lone surrogate");
                    }
                    put_utf8(out, code);
                    break;
                }
                default: return fail("an unknown escape in a string");
            }
        }
    }

    bool number(Value& out) {
        size_t start = pos_;
        if (peek() == '-') ++pos_;
        if (peek() == '0') {
            ++pos_;
        } else if (peek() >= '1' && peek() <= '9') {
            while (peek() >= '0' && peek() <= '9') ++pos_;
        } else {
            return fail("expected a value");
        }
        if (peek() == '.') {
            ++pos_;
            if (!(peek() >= '0' && peek() <= '9')) return fail("a number has no digits after its point");
            while (peek() >= '0' && peek() <= '9') ++pos_;
        }
        if (peek() == 'e' || peek() == 'E') {
            ++pos_;
            if (peek() == '+' || peek() == '-') ++pos_;
            if (!(peek() >= '0' && peek() <= '9')) return fail("a number has no digits in its exponent");
            while (peek() >= '0' && peek() <= '9') ++pos_;
        }
        std::string digits(text_.substr(start, pos_ - start));
        out.kind_ = Value::Kind::Number;
        out.number_ = std::strtod(digits.c_str(), nullptr);
        if (!std::isfinite(out.number_)) return fail("a number is too large");
        return true;
    }
};

bool parse(std::string_view text, Value& out, std::string* error, int max_depth) {
    out = Value();
    Parser parser(text, max_depth);
    return parser.run(out, error);
}

std::string quote(std::string_view text) {
    std::string out = "\"";
    for (char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out + "\"";
}

}  // namespace lite::json

namespace lite::json {

std::string number_text(double v) {
    if (!std::isfinite(v)) return "null";
    char text[40];
    if (v == std::floor(v) && std::fabs(v) < 9007199254740992.0) {
        std::snprintf(text, sizeof text, "%.0f", v);
        return std::strcmp(text, "-0") == 0 ? "0" : text;
    }
    for (int digits = 1; digits <= 17; ++digits) {
        std::snprintf(text, sizeof text, "%.*g", digits, v);
        if (std::strtod(text, nullptr) == v) break;
    }
    return text;
}

namespace {

void write(const Value& v, std::string& out) {
    switch (v.kind()) {
        case Value::Kind::Null: out += "null"; break;
        case Value::Kind::Bool: out += v.boolean() ? "true" : "false"; break;
        case Value::Kind::Number: out += number_text(v.number()); break;
        case Value::Kind::String: out += quote(v.string()); break;
        case Value::Kind::Array:
            out += '[';
            for (size_t i = 0; i < v.items().size(); ++i) {
                if (i) out += ", ";
                write(v.items()[i], out);
            }
            out += ']';
            break;
        case Value::Kind::Object:
            out += '{';
            for (size_t i = 0; i < v.members().size(); ++i) {
                if (i) out += ", ";
                out += quote(v.members()[i].first);
                out += ": ";
                write(v.members()[i].second, out);
            }
            out += '}';
            break;
    }
}

}  // namespace

std::string dump(const Value& value) {
    std::string out;
    write(value, out);
    return out;
}

}  // namespace lite::json
