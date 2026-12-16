#include "brainLoader/rigResolver.h"

#include "brainBinary/hostKinds.h"
#include "brainLoader/schemaTokens.h"

#include <pxr/base/js/json.h>
#include <pxr/base/js/value.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainLoader {

namespace {

size_t
EditDistance(const std::string &a, const std::string &b)
{
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j)
        row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t diagonal = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t above = row[j];
            const size_t cost = a[i - 1] == b[j - 1] ? 0 : 1;
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + cost});
            diagonal = above;
        }
    }
    return row[b.size()];
}

std::string
Quoted(const std::vector<std::string> &names)
{
    std::string text;
    for (const std::string &name : names)
        text += (text.empty() ? "'" : ", '") + name + "'";
    return text;
}

bool
ValueTypeFromName(const std::string &name, brain::ValueType *type)
{
    // Event is a channel type, never the type of a rig value.
    for (uint8_t t = 0; t < uint8_t(brain::ValueType::Event); ++t)
        if (name == brain::ValueTypeName(brain::ValueType(t))) {
            *type = brain::ValueType(t);
            return true;
        }
    return false;
}

std::string
JsonString(const std::string &text)
{
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", unsigned(c));
            out += buffer;
        } else {
            out += c;
        }
    }
    return out + "\"";
}

} // namespace

const char *
RigTargetHintName(RigTargetHint hint)
{
    switch (hint) {
    case RigTargetHint::Control: return "control";
    case RigTargetHint::IkGoal: return "ikGoal";
    case RigTargetHint::MoverInput: return "moverInput";
    case RigTargetHint::HostInput: return "hostInput";
    case RigTargetHint::LayerInfluence: return "layer influence";
    case RigTargetHint::LocomotionRoot: return "locomotion root";
    case RigTargetHint::SensorOrigin: return "sensor origin";
    }
    return "unknown";
}

RigResolver::~RigResolver() = default;

std::vector<std::string>
NearestNames(const std::string &name, const std::vector<std::string> &candidates,
             size_t count)
{
    std::vector<std::string> out;
    // A property or a child of the same prim first.
    for (const std::string &candidate : candidates) {
        if (out.size() == count)
            return out;
        if (candidate.size() > name.size() &&
            candidate.compare(0, name.size(), name) == 0 &&
            (candidate[name.size()] == '.' || candidate[name.size()] == '/' ||
             candidate[name.size()] == ':'))
            out.push_back(candidate);
    }
    if (!out.empty())
        return out;
    std::vector<std::pair<size_t, size_t>> ranked; // distance, index
    for (size_t i = 0; i < candidates.size(); ++i) {
        const size_t distance = EditDistance(name, candidates[i]);
        if (distance <= std::max<size_t>(3, name.size() / 3))
            ranked.emplace_back(distance, i);
    }
    std::stable_sort(ranked.begin(), ranked.end());
    for (size_t i = 0; i < ranked.size() && out.size() < count; ++i)
        out.push_back(candidates[ranked[i].second]);
    return out;
}

void
NamedRigResolver::MapPrefix(const SdfPath &stagePrefix, const SdfPath &rigPrefix)
{
    _prefixes.emplace_back(stagePrefix, rigPrefix);
}

std::string
NamedRigResolver::GetName(const SdfPath &path) const
{
    const std::pair<SdfPath, SdfPath> *best = nullptr;
    for (const auto &entry : _prefixes)
        if (path.HasPrefix(entry.first) &&
            (!best ||
             entry.first.GetPathElementCount() > best->first.GetPathElementCount()))
            best = &entry;
    return (best ? path.ReplacePrefix(best->first, best->second) : path)
        .GetString();
}

void
NamedRigResolver::_SetTable(brain::RigTable table)
{
    _table = std::move(table);
    _inputs.clear();
    _opOutputs.clear();
    // The first of two equal names wins, as a reader's own lookup does.
    for (size_t i = 0; i < _table.inputs.size(); ++i)
        _inputs.emplace(_table.inputs[i].name, uint32_t(i));
    for (size_t i = 0; i < _table.opOutputs.size(); ++i)
        _opOutputs.emplace(_table.opOutputs[i], uint32_t(i));
}

bool
NamedRigResolver::FindHostInput(const SdfPath &primOrProperty,
                                RigTargetHint hint, uint32_t *index,
                                uint8_t *hostKind, std::string *why)
{
    const std::string name = GetName(primOrProperty);
    std::string tried = name;
    auto found = _inputs.end();
    if (primOrProperty.IsPrimPath() && hint == RigTargetHint::LayerInfluence) {
        tried = name + "." + Tokens().rigInfluence.GetString();
        found = _inputs.find(tried);
    } else {
        found = _inputs.find(name);
    }
    if (found != _inputs.end()) {
        *index = found->second;
        *hostKind = _table.inputs[found->second].hostKind;
        return true;
    }
    if (!why)
        return false;
    *why = "the rig has no host input named '" + tried + "'";
    std::vector<std::string> names;
    names.reserve(_table.inputs.size());
    for (const brain::RigTable::Input &input : _table.inputs)
        names.push_back(input.name);
    const std::vector<std::string> near = NearestNames(name, names, 6);
    if (primOrProperty.IsPrimPath() && hint != RigTargetHint::LayerInfluence) {
        *why += ": a prim target needs a transform host input named by the "
                "prim path";
        if (!near.empty())
            *why += "; this prim's host inputs are per property (" +
                    Quoted(near) +
                    (near.size() == 6 ? ", ..." : "") +
                    "), so target one of them";
    } else if (!near.empty()) {
        *why += "; nearest: " + Quoted(near);
    }
    if (_table.inputs.empty())
        *why += "; the rig table has no host inputs at all";
    return false;
}

bool
NamedRigResolver::FindOpOutput(const SdfPath &property, brain::ValueType wanted,
                               uint32_t *index, brain::ValueType *type,
                               std::string *why)
{
    const std::string name = GetName(property);
    *index = brain::kNone;
    const auto found = _opOutputs.find(name);
    if (found == _opOutputs.end()) {
        if (!why)
            return false;
        if (_table.opOutputs.empty()) {
            *why = "the rig publishes no op outputs, so nothing named '" +
                   name + "' can be tapped";
        } else {
            *why = "the rig publishes no op output named '" + name + "'";
            const std::vector<std::string> near =
                NearestNames(name, _table.opOutputs, 4);
            if (!near.empty())
                *why += "; nearest: " + Quoted(near);
        }
        *why += _MissingOpOutputAdvice();
        return false;
    }
    *index = found->second;
    std::string reason;
    if (!_CanRead(found->second, wanted, &reason)) {
        if (why)
            *why = "op output '" + name + "' cannot be read as " +
                   brain::ValueTypeName(wanted) + ": " + reason;
        return false;
    }
    *type = wanted;
    return true;
}

std::string
NamedRigResolver::_MissingOpOutputAdvice() const
{
    return std::string();
}

// --- the rig table file ------------------------------------------------------

bool
ParseRigTable(const std::string &json, RigTableFile *out, std::string *error)
{
    const auto fail = [error](const std::string &why) {
        if (error)
            *error = why;
        return false;
    };
    JsParseError parseError;
    const JsValue root = JsParseString(json, &parseError);
    if (!root.IsObject())
        return fail(parseError.reason.empty()
                        ? std::string("the rig table is not a JSON object")
                        : "line " + std::to_string(parseError.line) + ": " +
                              parseError.reason);
    const JsObject &object = root.GetJsObject();
    const auto version = object.find("rigTable");
    if (version == object.end() || !version->second.IsInt() ||
        version->second.GetInt() != 1)
        return fail("\"rigTable\": 1 is missing: not a rig table file of a "
                    "version this build reads");
    RigTableFile file;
    for (const auto &entry : object) {
        const std::string &key = entry.first;
        const JsValue &value = entry.second;
        if (key == "rigTable" || key == "comment") {
            continue;
        } else if (key == "rigexecFormatVersion" || key == "registryAbiVersion") {
            if (!value.IsInt() || value.GetInt64() < 0 ||
                value.GetInt64() > int64_t(0xffffffffu))
                return fail("\"" + key + "\" is not an unsigned integer");
            (key == "rigexecFormatVersion" ? file.rigexecFormatVersion
                                           : file.registryAbiVersion) =
                uint32_t(value.GetInt64());
        } else if (key == "inputs") {
            if (!value.IsArray())
                return fail("\"inputs\" is not an array");
            for (const JsValue &item : value.GetJsArray()) {
                const std::string at =
                    "inputs[" + std::to_string(file.table.inputs.size()) + "]";
                if (!item.IsObject())
                    return fail(at + " is not an object");
                const JsObject &input = item.GetJsObject();
                const auto name = input.find("name");
                const auto kind = input.find("kind");
                if (name == input.end() || !name->second.IsString() ||
                    name->second.GetString().empty())
                    return fail(at + " has no \"name\"");
                if (kind == input.end() || !kind->second.IsString())
                    return fail(at + " has no \"kind\"");
                brain::RigTable::Input row;
                row.name = name->second.GetString();
                row.hostKind = brain::kHostKindCount;
                for (uint8_t k = 0; k < brain::kHostKindCount; ++k)
                    if (kind->second.GetString() == brain::HostKindName(k))
                        row.hostKind = k;
                if (row.hostKind == brain::kHostKindCount)
                    return fail(at + " has kind \"" + kind->second.GetString() +
                                "\", which is not a host kind (double, float, "
                                "bool, int, matrix4d, vec3d, vec3f, ...)");
                file.table.inputs.push_back(std::move(row));
            }
        } else if (key == "opOutputs") {
            if (!value.IsArray())
                return fail("\"opOutputs\" is not an array");
            for (const JsValue &item : value.GetJsArray()) {
                const std::string at =
                    "opOutputs[" + std::to_string(file.table.opOutputs.size()) +
                    "]";
                if (!item.IsObject())
                    return fail(at + " is not an object");
                const JsObject &output = item.GetJsObject();
                const auto name = output.find("name");
                if (name == output.end() || !name->second.IsString() ||
                    name->second.GetString().empty())
                    return fail(at + " has no \"name\"");
                std::vector<std::string> typeNames;
                const auto type = output.find("type");
                const auto types = output.find("types");
                if (type != output.end() && type->second.IsString())
                    typeNames.push_back(type->second.GetString());
                if (types != output.end()) {
                    if (!types->second.IsArray())
                        return fail(at + " \"types\" is not an array");
                    for (const JsValue &t : types->second.GetJsArray()) {
                        if (!t.IsString())
                            return fail(at + " \"types\" holds a non-string");
                        typeNames.push_back(t.GetString());
                    }
                }
                if (typeNames.empty())
                    return fail(at + " has no \"type\" or \"types\"");
                std::vector<brain::ValueType> accepted;
                for (const std::string &typeName : typeNames) {
                    brain::ValueType valueType;
                    if (!ValueTypeFromName(typeName, &valueType))
                        return fail(at + " has type \"" + typeName +
                                    "\", which is not one of bool, int, float, "
                                    "float2, float3, quatf");
                    accepted.push_back(valueType);
                }
                file.table.opOutputs.push_back(name->second.GetString());
                file.opOutputTypes.push_back(std::move(accepted));
            }
        } else {
            return fail("unknown key \"" + key + "\"");
        }
    }
    *out = std::move(file);
    return true;
}

std::string
WriteRigTable(const RigTableFile &file)
{
    std::ostringstream out;
    out << "{\n  \"rigTable\": 1,\n"
        << "  \"rigexecFormatVersion\": " << file.rigexecFormatVersion << ",\n"
        << "  \"registryAbiVersion\": " << file.registryAbiVersion << ",\n"
        << "  \"inputs\": [";
    for (size_t i = 0; i < file.table.inputs.size(); ++i)
        out << (i ? ",\n    " : "\n    ") << "{ \"name\": "
            << JsonString(file.table.inputs[i].name) << ", \"kind\": "
            << JsonString(brain::HostKindName(file.table.inputs[i].hostKind))
            << " }";
    out << (file.table.inputs.empty() ? "],\n" : "\n  ],\n")
        << "  \"opOutputs\": [";
    for (size_t i = 0; i < file.table.opOutputs.size(); ++i) {
        out << (i ? ",\n    " : "\n    ") << "{ \"name\": "
            << JsonString(file.table.opOutputs[i]) << ", \"types\": [";
        const std::vector<brain::ValueType> none;
        const std::vector<brain::ValueType> &types =
            i < file.opOutputTypes.size() ? file.opOutputTypes[i] : none;
        for (size_t t = 0; t < types.size(); ++t)
            out << (t ? ", " : "") << JsonString(brain::ValueTypeName(types[t]));
        out << "] }";
    }
    out << (file.table.opOutputs.empty() ? "]\n" : "\n  ]\n") << "}\n";
    return out.str();
}

TableResolver::TableResolver(RigTableFile file) : _file(std::move(file))
{
    _file.opOutputTypes.resize(_file.table.opOutputs.size());
    _SetTable(_file.table);
}

std::unique_ptr<TableResolver>
TableResolver::Open(const std::string &path, std::string *error)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        if (error)
            *error = "cannot open " + path;
        return nullptr;
    }
    const std::string text((std::istreambuf_iterator<char>(stream)),
                           std::istreambuf_iterator<char>());
    RigTableFile file;
    std::string why;
    if (!ParseRigTable(text, &file, &why)) {
        if (error)
            *error = path + ": " + why;
        return nullptr;
    }
    return std::make_unique<TableResolver>(std::move(file));
}

brain::RigPin
TableResolver::GetRigPin() const
{
    brain::RigPin pin;
    pin.rigexecFormatVersion = _file.rigexecFormatVersion;
    pin.registryAbiVersion = _file.registryAbiVersion;
    pin.tableHash = brain::HashRigTable(_file.table);
    return pin;
}

bool
TableResolver::_CanRead(uint32_t index, brain::ValueType wanted,
                        std::string *why) const
{
    const std::vector<brain::ValueType> &types = _file.opOutputTypes[index];
    if (std::find(types.begin(), types.end(), wanted) != types.end())
        return true;
    if (why) {
        std::string list;
        for (const brain::ValueType type : types)
            list += (list.empty() ? "" : ", ") +
                    std::string(brain::ValueTypeName(type));
        *why = "the rig table gives it as " + (list.empty() ? "nothing" : list);
    }
    return false;
}

} // namespace brainLoader
