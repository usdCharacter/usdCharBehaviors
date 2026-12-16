#ifndef USDBRAIN_TRANSLATORS_CORE_JSON_H
#define USDBRAIN_TRANSLATORS_CORE_JSON_H

/// A small JSON value with a deterministic writer and a strict parser, for
/// the translators' reports, sidecar manifests and JSON assets. Objects
/// keep insertion order, so a writer decides the key order and the output
/// is byte-stable. Numbers are doubles; integers up to 2^53 round-trip.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace brainXlate {

class Json {
public:
    enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };

    Json() = default;
    static Json Bool(bool value);
    static Json Number(double value);
    static Json Int(int64_t value);
    static Json String(std::string value);
    static Json Array();
    static Json Object();

    Type GetType() const { return _type; }
    bool IsNull() const { return _type == Type::Null; }
    bool IsBool() const { return _type == Type::Bool; }
    bool IsNumber() const { return _type == Type::Number; }
    bool IsString() const { return _type == Type::String; }
    bool IsArray() const { return _type == Type::Array; }
    bool IsObject() const { return _type == Type::Object; }

    bool AsBool() const { return _bool; }
    double AsNumber() const { return _number; }
    const std::string &AsString() const { return _string; }

    /// Array elements, or object values in key order.
    const std::vector<Json> &Items() const { return _items; }
    const std::vector<std::string> &Keys() const { return _keys; }
    size_t Size() const { return _items.size(); }
    const Json &operator[](size_t index) const { return _items[index]; }

    /// Appends to an array; returns the element added.
    Json &Push(Json value);
    /// Sets a key of an object: replaces the value of an existing key in
    /// place, else appends. Returns the stored value.
    Json &Set(const std::string &key, Json value);
    /// The value of \p key, or null when the object has no such key (or
    /// this is not an object).
    const Json *Find(const std::string &key) const;
    /// The value of \p key, or a shared null value.
    const Json &Get(const std::string &key) const;

    /// Text with two-space indentation and a final newline when \p pretty,
    /// else on one line. Numbers print with up to 17 significant digits,
    /// integers without a fraction.
    std::string Write(bool pretty = true) const;

private:
    void _Write(std::string *out, bool pretty, int depth) const;

    Type _type = Type::Null;
    bool _bool = false;
    double _number = 0;
    std::string _string;
    std::vector<std::string> _keys;
    std::vector<Json> _items;
};

/// Parses \p text (RFC 8259; no comments, no trailing commas). False with
/// the reason and the byte offset in \p error.
bool ParseJson(const std::string &text, Json *out, std::string *error);

/// \p text as a JSON string literal, quotes included.
std::string JsonQuote(const std::string &text);

/// The shortest decimal text that reads back as the same double, with
/// at most 17 significant digits; integers print without a fraction.
std::string FormatNumber(double value);

/// The shortest decimal text that reads back as the same float when
/// parsed as a float, and as the double that float widens to when parsed
/// as a double, so engines that keep doubles see the brain's float.
std::string FormatFloat(float value);

} // namespace brainXlate

#endif
