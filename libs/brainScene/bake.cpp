#include "brainScene/bake.h"

#include "brainScene/liveRig.h"

#include "brainBinary/binary.h"
#include "brainLoader/schemaTokens.h"
#include "brainRig/rigBinding.h"
#include "brainRuntime/runtime.h"

#include "rigExecBuiltins/builtins.h"
#include "rigExecRuntime/runtime.h"

#include <pxr/base/tf/fileUtils.h>
#include <pxr/base/tf/pathUtils.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/editContext.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/relationship.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainScene {

using brainLoader::LoadDiagnostic;
using brainLoader::Severity;

namespace {

const TfToken &
BakeOutputsToken()
{
    static const TfToken token("rigExec:bake:opOutputs", TfToken::Immortal);
    return token;
}

void
Report(std::vector<LoadDiagnostic> *diagnostics, const std::string &code,
       const SdfPath &path, const std::string &message)
{
    if (!diagnostics)
        return;
    LoadDiagnostic d;
    d.severity = Severity::Error;
    d.code = code;
    d.path = path;
    d.message = message;
    diagnostics->push_back(std::move(d));
}

std::string
FileName(const SdfPath &path)
{
    std::string name;
    for (const char c : path.GetString()) {
        const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9');
        if (keep)
            name += c;
        else if (!name.empty())
            name += '_';
    }
    return name.empty() ? std::string("brain") : name;
}

std::string
JsonString(const std::string &text)
{
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\')
            out += '\\';
        if (static_cast<unsigned char>(c) < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", unsigned(c));
            out += buffer;
        } else {
            out += c;
        }
    }
    return out + "\"";
}

std::string
Hex(uint64_t value)
{
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "0x%016llx",
                  (unsigned long long)value);
    return buffer;
}

SdfPath
RigOf(const UsdPrim &root)
{
    SdfPathVector targets;
    const UsdRelationship rel = root.GetRelationship(brainLoader::Tokens().rig);
    if (rel)
        rel.GetForwardedTargets(&targets);
    return targets.size() == 1 ? targets[0] : SdfPath();
}

/// The properties the brain's TapBindings tap.
std::vector<SdfPath>
TapTargets(const UsdPrim &root)
{
    std::vector<SdfPath> out;
    for (const UsdPrim &prim : UsdPrimRange(root)) {
        if (prim.GetTypeName() != brainLoader::Tokens().BrainTapBinding)
            continue;
        SdfPathVector targets;
        const UsdRelationship rel =
            prim.GetRelationship(brainLoader::Tokens().tap);
        if (rel)
            rel.GetForwardedTargets(&targets);
        out.insert(out.end(), targets.begin(), targets.end());
    }
    return out;
}

/// Adds entries to the rig's rigExec:bake:opOutputs in the session layer
/// and takes them out again when destroyed.
class SessionPublish {
public:
    SessionPublish(const UsdStageRefPtr &stage, const SdfPath &rig,
                   const std::vector<std::string> &entries)
        : _stage(stage), _rig(rig)
    {
        if (entries.empty())
            return;
        const UsdPrim prim = stage->GetPrimAtPath(rig);
        if (!prim)
            return;
        _session = stage->GetSessionLayer();
        _wasEmpty = _session->IsEmpty();
        const SdfPath path = rig.AppendProperty(BakeOutputsToken());
        if (SdfAttributeSpecHandle spec = _session->GetAttributeAtPath(path)) {
            _had = true;
            _old = spec->GetDefaultValue();
        }
        VtArray<std::string> value;
        if (const UsdAttribute attr = prim.GetAttribute(BakeOutputsToken()))
            attr.Get(&value);
        std::set<std::string> present(value.begin(), value.end());
        for (const std::string &entry : entries)
            if (present.insert(entry).second)
                value.push_back(entry);
        UsdEditContext context(stage, _session);
        prim.CreateAttribute(BakeOutputsToken(), SdfValueTypeNames->StringArray,
                             /* custom */ true)
            .Set(value);
        _active = true;
    }

    ~SessionPublish()
    {
        if (!_active)
            return;
        const SdfPath path = _rig.AppendProperty(BakeOutputsToken());
        if (_had) {
            if (SdfAttributeSpecHandle spec = _session->GetAttributeAtPath(path))
                spec->SetDefaultValue(_old);
            return;
        }
        if (SdfPrimSpecHandle prim = _session->GetPrimAtPath(_rig))
            if (SdfPropertySpecHandle property =
                    _session->GetPropertyAtPath(path))
                prim->RemoveProperty(property);
        if (_wasEmpty)
            _session->RemoveInertSceneDescription();
    }

    SessionPublish(const SessionPublish &) = delete;
    SessionPublish &operator=(const SessionPublish &) = delete;

private:
    UsdStageRefPtr _stage;
    SdfPath _rig;
    SdfLayerHandle _session;
    bool _active = false;
    bool _had = false;
    bool _wasEmpty = false;
    VtValue _old;
};

bool
ReadFile(const std::string &path, std::vector<uint8_t> *bytes,
         std::string *error)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        if (error)
            *error = "cannot open " + path;
        return false;
    }
    bytes->assign(std::istreambuf_iterator<char>(stream),
                  std::istreambuf_iterator<char>());
    return true;
}

bool
WriteFile(const std::string &path, const void *data, size_t size)
{
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream)
        return false;
    stream.write(static_cast<const char *>(data), std::streamsize(size));
    return bool(stream);
}

} // namespace

bool
BakeBrains(const UsdStageRefPtr &stage, const BakeOptions &options,
           BakeOutput *out, std::vector<LoadDiagnostic> *diagnostics)
{
    *out = BakeOutput();
    if (!stage) {
        Report(diagnostics, "stage", SdfPath(), "no stage");
        return false;
    }

    // The brains and the rig.
    std::vector<SdfPath> roots = options.brains;
    SdfPath rig = options.rig;
    if (roots.empty()) {
        for (const SdfPath &root :
             brainLoader::FindBrainRoots(stage, SdfPath::AbsoluteRootPath())) {
            const SdfPath bound = RigOf(stage->GetPrimAtPath(root));
            if (bound.IsEmpty())
                continue;
            if (rig.IsEmpty())
                rig = bound;
            if (bound == rig)
                roots.push_back(root);
            else if (options.rig.IsEmpty()) {
                Report(diagnostics, "rig", root,
                       "brains on this stage drive more than one rig (<" +
                           rig.GetString() + "> and <" + bound.GetString() +
                           ">); name one with --rig");
                return false;
            }
        }
    } else {
        for (const SdfPath &root : roots) {
            const UsdPrim prim = stage->GetPrimAtPath(root);
            const SdfPath bound = prim ? RigOf(prim) : SdfPath();
            if (rig.IsEmpty())
                rig = bound;
            if (bound != rig) {
                Report(diagnostics, "rig", root,
                       "this brain drives <" + bound.GetString() +
                           ">, not the rig being baked <" + rig.GetString() +
                           ">");
                return false;
            }
        }
    }
    if (rig.IsEmpty()) {
        Report(diagnostics, "rig", SdfPath(),
               "no brain on the stage names a rig; name one with --rig");
        return false;
    }
    out->rig = rig;
    out->rigexecFile = options.rigexecFile.empty()
                           ? rig.GetName() + ".rigexec"
                           : options.rigexecFile;

    // The bake.
    std::string error;
    {
        SessionPublish publish(stage, rig, options.publish);
        if (!BakeRigInMemory(stage, rig, &out->rigexec, &error)) {
            Report(diagnostics, options.publish.empty() ? "bake"
                                                        : "bake-publish",
                   rig, error);
            return false;
        }
    }
    std::unique_ptr<BakedRigResolver> table =
        BakedRigResolver::OpenBytes(out->rigexec, &error);
    if (!table) {
        Report(diagnostics, "bake", rig,
               "the bake does not open again: " + error);
        return false;
    }
    out->opOutputs = table->GetRigTable().opOutputs;
    const std::set<std::string> published(out->opOutputs.begin(),
                                          out->opOutputs.end());
    size_t publishedAsked = 0;
    for (const std::string &entry : options.publish)
        publishedAsked += published.count(entry);
    if (!options.publish.empty() && publishedAsked == 0)
        out->warnings.push_back(
            "--publish named " + std::to_string(options.publish.size()) +
            " op outputs and the bake published none of them: this rigExec "
            "does not honour rigExec:bake:opOutputs (it needs the "
            "bake-published op outputs patch, docs/dcc.md \"Taps\")");
    for (const SdfPath &root : roots)
        for (const SdfPath &tap : TapTargets(stage->GetPrimAtPath(root)))
            if (!published.count(tap.GetString()))
                out->warnings.push_back(
                    "<" + root.GetString() + "> taps <" + tap.GetString() +
                    ">, which the bake does not publish" +
                    (published.empty()
                         ? std::string(" (it publishes no op outputs at all: "
                                       "author rigExec:bake:opOutputs on the "
                                       "rig, with a rigExec that honours it)")
                         : std::string()));

    // The brains, each against the fresh bake.
    bool ok = true;
    for (const SdfPath &root : roots) {
        BakedBrain brain;
        brain.root = root;
        brain.file = FileName(root) + ".brainexec";
        brain::BrainDesc desc;
        brainLoader::BrainPaths paths;
        if (!brainLoader::LoadBrain(stage, root, table.get(), &desc,
                                    diagnostics, &paths) ||
            !brainLoader::CompileBrain(desc, paths, &brain.program,
                                       diagnostics)) {
            ok = false;
            continue;
        }
        if (!brain::WriteProgram(brain.program, &brain.bytes, &error)) {
            Report(diagnostics, "write", root,
                   "cannot serialize the program: " + error);
            ok = false;
            continue;
        }
        if (!VerifyPair(out->rigexec, brain.bytes, &error)) {
            Report(diagnostics, "verify", root,
                   "the compiled pair does not run: " + error);
            ok = false;
            continue;
        }
        out->brains.push_back(std::move(brain));
    }
    if (!ok)
        return false;

    // The manifest: brainc's, plus the rig file.
    const brain::RigPin pin = table->GetRigPin();
    std::ostringstream manifest;
    manifest << "{\n  \"rigexec\": {\n"
             << "    \"file\": " << JsonString(out->rigexecFile) << ",\n"
             << "    \"rig\": " << JsonString(rig.GetString()) << ",\n"
             << "    \"rigTableHash\": " << JsonString(Hex(pin.tableHash))
             << ",\n"
             << "    \"rigexecFormatVersion\": " << pin.rigexecFormatVersion
             << ",\n"
             << "    \"registryAbiVersion\": " << pin.registryAbiVersion
             << ",\n"
             << "    \"opOutputs\": [";
    for (size_t i = 0; i < out->opOutputs.size(); ++i)
        manifest << (i ? ", " : "") << JsonString(out->opOutputs[i]);
    manifest << "]\n  },\n  \"brains\": [";
    for (size_t i = 0; i < out->brains.size(); ++i) {
        const BakedBrain &brain = out->brains[i];
        manifest << (i ? ",\n" : "\n") << "    {\n"
                 << "      \"file\": " << JsonString(brain.file) << ",\n"
                 << "      \"prim\": " << JsonString(brain.root.GetString())
                 << ",\n"
                 << "      \"tickRate\": " << TfStringify(brain.program.tickRate)
                 << ",\n"
                 << "      \"formatVersion\": " << brain.program.formatVersion
                 << ",\n"
                 << "      \"rigTableHash\": "
                 << JsonString(Hex(brain.program.rig.tableHash)) << ",\n"
                 << "      \"rigexecFormatVersion\": "
                 << brain.program.rig.rigexecFormatVersion << ",\n"
                 << "      \"registryAbiVersion\": "
                 << brain.program.rig.registryAbiVersion << "\n    }";
    }
    manifest << (out->brains.empty() ? "]\n}\n" : "\n  ]\n}\n");
    out->manifest = manifest.str();
    return true;
}

bool
WriteBakeOutput(const BakeOutput &output, const std::string &directory,
                std::string *error)
{
    if (!TfIsDir(directory) && !TfMakeDirs(directory, -1, true)) {
        if (error)
            *error = "cannot make " + directory;
        return false;
    }
    const auto write = [&](const std::string &name, const void *data,
                           size_t size) {
        const std::string path = TfStringCatPaths(directory, name);
        if (WriteFile(path, data, size))
            return true;
        if (error)
            *error = "cannot write " + path;
        return false;
    };
    if (!write(output.rigexecFile, output.rigexec.data(),
               output.rigexec.size()))
        return false;
    for (const BakedBrain &brain : output.brains)
        if (!write(brain.file, brain.bytes.data(), brain.bytes.size()))
            return false;
    return write("brains.json", output.manifest.data(), output.manifest.size());
}

bool
VerifyPair(const std::vector<uint8_t> &rigexec,
           const std::vector<uint8_t> &brainexec, std::string *error)
{
    const auto fail = [&](const std::string &why) {
        if (error)
            *error = why;
        return false;
    };
    brain::Program program;
    std::string why;
    if (!brain::ReadProgram(brainexec.data(), brainexec.size(), &program, &why))
        return fail("the .brainexec: " + why);
    std::unique_ptr<rigExec::RigExecRuntimeReader> reader =
        rigExec::RigExecRuntimeReader::Open(
            rigexec.data(), rigexec.size(),
            rigExec::RigExecBuiltinRegistrations(), &why);
    if (!reader)
        return fail("the .rigexec: " + why);
    if (!brain::CheckRigPin(program, *reader, &why))
        return fail(why);
    brain::RigHost host(reader.get());
    auto shared = std::make_shared<const brain::Program>(std::move(program));
    std::unique_ptr<brain::Brain> brain =
        brain::Brain::Create(shared, &host, &why);
    if (!brain)
        return fail(why);
    std::unique_ptr<brain::TapReader> taps =
        brain::TapReader::Create(*shared, *reader, &why);
    if (!taps)
        return fail(why);
    brain->Tick();
    if (!reader->Execute(&why))
        return fail("the rig does not execute: " + why);
    taps->Visit([&](uint32_t tap, const brain::Value &value) {
        brain->FeedTap(tap, value);
    });
    if (host.GetFailureCount() > 0)
        return fail("the rig refused a brain write: " + host.GetLastError());
    return true;
}

bool
VerifyPairFiles(const std::string &rigexecPath,
                const std::string &brainexecPath, std::string *error)
{
    std::vector<uint8_t> rigexec, brainexec;
    if (!ReadFile(rigexecPath, &rigexec, error) ||
        !ReadFile(brainexecPath, &brainexec, error))
        return false;
    return VerifyPair(rigexec, brainexec, error);
}

} // namespace brainScene
