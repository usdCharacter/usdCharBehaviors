#ifndef USDBRAIN_TESTS_RIG_SUPPORT_H
#define USDBRAIN_TESTS_RIG_SUPPORT_H

/// For the end-to-end test against a real .rigexec: file loading, and
/// publishing op outputs of a baked file. The bake of the fixture
/// publishes none, so the test adds OpGraph.outputs entries for op nodes
/// the file already runs, through the USD-free wire API
/// (RigExecFormatOpen, RigExecFormatWrite); the nodes, their inputs and
/// the schedule are untouched. Header-only.

#include "rigExec/api/registry.h"
#include "rigExecBinary/format.h"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace e2e {

inline bool
LoadFile(const std::string &path, std::vector<uint8_t> *bytes)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::printf("cannot open %s\n", path.c_str());
        return false;
    }
    bytes->assign(std::istreambuf_iterator<char>(file),
                  std::istreambuf_iterator<char>());
    return true;
}

/// An op node output to publish: the \p occurrence-th node of op \p op,
/// its output port \p port, under \p name.
struct Publish {
    const char *op;
    int occurrence;
    const char *port;
    const char *name;
};

/// Rewrites \p bytes so the file publishes \p publish, in that order
/// after any outputs it already publishes. False with the reason when
/// the file has no such node or port.
inline bool
PublishOpOutputs(std::vector<uint8_t> *bytes, const Publish *publish,
                 size_t count, std::string *error)
{
    using namespace rigExec;
    std::unique_ptr<fb::RigExecWireFile> file;
    if (!RigExecFormatOpen(bytes->data(), bytes->size(), &file, error))
        return false;
    if (!file->opGraph || !file->manifest) {
        *error = "the file has no op graph";
        return false;
    }
    const RigExecRegistry &registry = RigExecRegistry::Get();
    fb::RigExecWireOpGraph &graph = *file->opGraph;
    fb::RigExecWireManifest &manifest = *file->manifest;
    // The registered op a file's core op entry names.
    const auto registered =
        [&](const fb::RigExecWireManifestEntry &entry) -> const RigExecRegisteredOp * {
        for (size_t i = 0; i < registry.OpCount(); ++i) {
            const RigExecOpDesc &desc = *registry.OpAt(uint32_t(i)).desc;
            if (entry.name == desc.name && entry.nameSpace == desc.nameSpace)
                return &registry.OpAt(uint32_t(i));
        }
        return nullptr;
    };
    // The file's core type index of a registered type, added when the
    // file does not list it yet.
    const auto coreType = [&](uint32_t type) {
        const RigExecTypeDesc &desc = *registry.TypeAt(type).desc;
        for (size_t i = 0; i < manifest.coreTypes.size(); ++i)
            if (manifest.coreTypes[i]->name == desc.name &&
                manifest.coreTypes[i]->nameSpace == desc.nameSpace)
                return uint32_t(i);
        auto entry = std::make_unique<fb::RigExecWireManifestEntry>();
        entry->nameSpace = desc.nameSpace;
        entry->name = desc.name;
        entry->version = desc.major;
        manifest.coreTypes.push_back(std::move(entry));
        return uint32_t(manifest.coreTypes.size() - 1);
    };
    for (size_t k = 0; k < count; ++k) {
        const Publish &want = publish[k];
        bool found = false;
        int seen = 0;
        for (size_t n = 0; n < graph.nodes.size() && !found; ++n) {
            const auto &entry = *manifest.coreOps[graph.nodes[n]->op];
            if (entry.name != want.op || seen++ != want.occurrence)
                continue;
            const RigExecRegisteredOp *op = registered(entry);
            if (!op)
                break;
            for (size_t p = 0; p < op->portTypes.size(); ++p) {
                const RigExecPortDesc &port = op->desc->ports[p];
                if (!(port.flags & kRigExecPortOutput) ||
                    std::string(port.name) != want.port)
                    continue;
                auto output = std::make_unique<fb::RigExecWireOpGraphOutput>();
                output->node = uint32_t(n);
                output->port = uint32_t(p);
                output->type = coreType(op->portTypes[p]);
                output->name = want.name;
                graph.outputs.push_back(std::move(output));
                found = true;
            }
        }
        if (!found) {
            *error = std::string("the file has no ") + want.op + " node " +
                     std::to_string(want.occurrence) + " with output " +
                     want.port;
            return false;
        }
    }
    return RigExecFormatWrite(*file, bytes, error);
}

} // namespace e2e

#endif
