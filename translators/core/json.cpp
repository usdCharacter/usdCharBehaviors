#include "translators/core/json.h"

#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace brainXlate {

Json
Json::Bool(bool value)
{
    Json json;
    json._type = Type::Bool;
    json._bool = value;
    return json;
}

Json
Json::Number(double value)
{
    Json json;
    json._type = Type::Number;
    json._number = value;
    return json;
}

Json
Json::Int(int64_t value)
{
    return Number(double(value));
}

Json
Json::String(std::string value)
{
    Json json;
    json._type = Type::String;
    json._string = std::move(value);
    return json;
}

Json
Json::Array()
{
    Json json;
    json._type = Type::Array;
    return json;
}

Json
Json::Object()
{
    Json json;
    json._type = Type::Object;
    return json;
}

Json &
Json::Push(Json value)
{
    _items.push_back(std::move(value));
    return _items.back();
}

Json &
Json::Set(const std::string &key, Json value)
{
    for (size_t i = 0; i < _keys.size(); ++i)
        if (_keys[i] == key) {
            _items[i] = std::move(value);
            return _items[i];
        }
    _keys.push_back(key);
    _items.push_back(std::move(value));
    return _items.back();
}

const Json *
Json::Find(const std::string &key) const
{
    if (_type != Type::Object)
        return nullptr;
    for (size_t i = 0; i < _keys.size(); ++i)
        if (_keys[i] == key)
            return &_items[i];
    return nullptr;
}

const Json &
Json::Get(const std::string &key) const
{
    static const Json null;
    const Json *found = Find(key);
    return found ? *found : null;
}

std::string
JsonQuote(const std::string &text)
{
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\t': out += "\\t"; break;
        case '\r': out += "\\r"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", unsigned(c));
                out += buffer;
            } else {
                out += c;
            }
        }
    }
    return out + "\"";
}

std::string
FormatNumber(double value)
{
    if (std::isnan(value) || std::isinf(value))
        return "null";
    if (value == std::floor(value) && std::fabs(value) < 9.0e15) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%lld", (long long)value);
        return buffer;
    }
    char buffer[40];
    for (int precision = 1; precision <= 17; ++precision) {
        std::snprintf(buffer, sizeof(buffer), "%.*g", precision, value);
        if (std::strtod(buffer, nullptr) == value)
            break;
    }
    // snprintf and strtod follow LC_NUMERIC: a host that set a locale
    // (a DCC's UI toolkit does) would get "0,5". The text is always C's.
    std::string text = buffer;
    const char *point = std::localeconv()->decimal_point;
    if (point && point[0] && std::string(point) != ".") {
        const size_t at = text.find(point);
        if (at != std::string::npos)
            text.replace(at, std::strlen(point), ".");
    }
    return text;
}

std::string
FormatFloat(float value)
{
    return FormatNumber(double(value));
}

void
Json::_Write(std::string *out, bool pretty, int depth) const
{
    const auto newline = [&](int level) {
        if (!pretty)
            return;
        *out += '\n';
        out->append(size_t(level) * 2, ' ');
    };
    switch (_type) {
    case Type::Null: *out += "null"; return;
    case Type::Bool: *out += _bool ? "true" : "false"; return;
    case Type::Number: *out += FormatNumber(_number); return;
    case Type::String: *out += JsonQuote(_string); return;
    case Type::Array:
        if (_items.empty()) {
            *out += "[]";
            return;
        }
        *out += '[';
        for (size_t i = 0; i < _items.size(); ++i) {
            if (i)
                *out += pretty ? "," : ", ";
            newline(depth + 1);
            _items[i]._Write(out, pretty, depth + 1);
        }
        newline(depth);
        *out += ']';
        return;
    case Type::Object:
        if (_items.empty()) {
            *out += "{}";
            return;
        }
        *out += '{';
        for (size_t i = 0; i < _items.size(); ++i) {
            if (i)
                *out += pretty ? "," : ", ";
            newline(depth + 1);
            *out += JsonQuote(_keys[i]);
            *out += ": ";
            _items[i]._Write(out, pretty, depth + 1);
        }
        newline(depth);
        *out += '}';
        return;
    }
}

std::string
Json::Write(bool pretty) const
{
    std::string out;
    _Write(&out, pretty, 0);
    if (pretty)
        out += '\n';
    return out;
}

namespace {

class Parser {
public:
    explicit Parser(const std::string &text) : _text(text) {}

    bool Parse(Json *out, std::string *error)
    {
        _Skip();
        if (!_Value(out, 0))
            return _Fail(error);
        _Skip();
        if (_at != _text.size()) {
            _why = "text after the value";
            return _Fail(error);
        }
        return true;
    }

private:
    bool _Fail(std::string *error)
    {
        if (error)
            *error = _why + " at byte " + std::to_string(_at);
        return false;
    }

    void _Skip()
    {
        while (_at < _text.size() &&
               (_text[_at] == ' ' || _text[_at] == '\n' ||
                _text[_at] == '\r' || _text[_at] == '\t'))
            ++_at;
    }

    bool _Literal(const char *word)
    {
        size_t n = 0;
        while (word[n]) {
            if (_at + n >= _text.size() || _text[_at + n] != word[n]) {
                _why = std::string("expected ") + word;
                return false;
            }
            ++n;
        }
        _at += n;
        return true;
    }

    bool _String(std::string *out)
    {
        if (_at >= _text.size() || _text[_at] != '"') {
            _why = "expected a string";
            return false;
        }
        ++_at;
        while (_at < _text.size()) {
            const char c = _text[_at++];
            if (c == '"')
                return true;
            if (static_cast<unsigned char>(c) < 0x20) {
                _why = "control character in a string";
                return false;
            }
            if (c != '\\') {
                *out += c;
                continue;
            }
            if (_at >= _text.size())
                break;
            const char e = _text[_at++];
            switch (e) {
            case '"': *out += '"'; break;
            case '\\': *out += '\\'; break;
            case '/': *out += '/'; break;
            case 'b': *out += '\b'; break;
            case 'f': *out += '\f'; break;
            case 'n': *out += '\n'; break;
            case 'r': *out += '\r'; break;
            case 't': *out += '\t'; break;
            case 'u': {
                if (_at + 4 > _text.size()) {
                    _why = "short \\u escape";
                    return false;
                }
                const unsigned code = unsigned(
                    std::strtoul(_text.substr(_at, 4).c_str(), nullptr, 16));
                _at += 4;
                // UTF-8 for the basic plane; surrogate pairs are not
                // produced by any writer here.
                if (code < 0x80) {
                    *out += char(code);
                } else if (code < 0x800) {
                    *out += char(0xc0 | (code >> 6));
                    *out += char(0x80 | (code & 0x3f));
                } else {
                    *out += char(0xe0 | (code >> 12));
                    *out += char(0x80 | ((code >> 6) & 0x3f));
                    *out += char(0x80 | (code & 0x3f));
                }
                break;
            }
            default:
                _why = "bad escape";
                return false;
            }
        }
        _why = "unterminated string";
        return false;
    }

    bool _Value(Json *out, int depth)
    {
        if (depth > 256) {
            _why = "nesting too deep";
            return false;
        }
        if (_at >= _text.size()) {
            _why = "unexpected end";
            return false;
        }
        const char c = _text[_at];
        if (c == 'n') {
            *out = Json();
            return _Literal("null");
        }
        if (c == 't') {
            *out = Json::Bool(true);
            return _Literal("true");
        }
        if (c == 'f') {
            *out = Json::Bool(false);
            return _Literal("false");
        }
        if (c == '"') {
            std::string text;
            if (!_String(&text))
                return false;
            *out = Json::String(std::move(text));
            return true;
        }
        if (c == '[') {
            ++_at;
            *out = Json::Array();
            _Skip();
            if (_at < _text.size() && _text[_at] == ']') {
                ++_at;
                return true;
            }
            while (true) {
                Json item;
                _Skip();
                if (!_Value(&item, depth + 1))
                    return false;
                out->Push(std::move(item));
                _Skip();
                if (_at < _text.size() && _text[_at] == ',') {
                    ++_at;
                    continue;
                }
                if (_at < _text.size() && _text[_at] == ']') {
                    ++_at;
                    return true;
                }
                _why = "expected , or ]";
                return false;
            }
        }
        if (c == '{') {
            ++_at;
            *out = Json::Object();
            _Skip();
            if (_at < _text.size() && _text[_at] == '}') {
                ++_at;
                return true;
            }
            while (true) {
                _Skip();
                std::string key;
                if (!_String(&key))
                    return false;
                _Skip();
                if (_at >= _text.size() || _text[_at] != ':') {
                    _why = "expected :";
                    return false;
                }
                ++_at;
                _Skip();
                Json item;
                if (!_Value(&item, depth + 1))
                    return false;
                out->Set(key, std::move(item));
                _Skip();
                if (_at < _text.size() && _text[_at] == ',') {
                    ++_at;
                    continue;
                }
                if (_at < _text.size() && _text[_at] == '}') {
                    ++_at;
                    return true;
                }
                _why = "expected , or }";
                return false;
            }
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const size_t start = _at;
            while (_at < _text.size() &&
                   (std::string("+-.eE0123456789").find(_text[_at]) !=
                    std::string::npos))
                ++_at;
            std::string number = _text.substr(start, _at - start);
            // strtod reads the locale's decimal point; JSON's is '.'.
            const char *point = std::localeconv()->decimal_point;
            if (point && point[0] && std::string(point) != ".") {
                const size_t dot = number.find('.');
                if (dot != std::string::npos)
                    number.replace(dot, 1, point);
            }
            char *end = nullptr;
            const double value = std::strtod(number.c_str(), &end);
            if (!end || *end) {
                _why = "bad number";
                return false;
            }
            *out = Json::Number(value);
            return true;
        }
        _why = "unexpected character";
        return false;
    }

    const std::string &_text;
    size_t _at = 0;
    std::string _why;
};

} // namespace

bool
ParseJson(const std::string &text, Json *out, std::string *error)
{
    Parser parser(text);
    return parser.Parse(out, error);
}

} // namespace brainXlate
