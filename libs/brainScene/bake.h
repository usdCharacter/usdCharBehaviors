#ifndef BRAIN_SCENE_BAKE_H
#define BRAIN_SCENE_BAKE_H

/// The one-step engine build (spec "Packaging", "Format churn": "brainc
/// does both in one step from the stage"): bake a rig with rigExec's bake
/// API, compile every brain bound to it against that fresh bake, and check
/// the pair in the USD-free path. tools/brainbake is the command line over
/// these functions.

#include "brainBinary/program.h"
#include "brainLoader/loader.h"

#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>

#include <cstdint>
#include <string>
#include <vector>

namespace brainScene {

struct BakeOptions {
    /// The RigExecRoot to bake; empty: the one rig every chosen brain's
    /// brain:rig names.
    pxr::SdfPath rig;
    /// The BrainRoots to compile; empty: every BrainRoot on the stage whose
    /// brain:rig is the rig.
    std::vector<pxr::SdfPath> brains;
    /// Op outputs to publish in the bake, "<prim path>.<port>", added to the
    /// rig's authored rigExec:bake:opOutputs for this bake only (through
    /// the stage's session layer, restored before returning). Honoured only
    /// by a rigExec with the bake-published op outputs patch; a bake that
    /// publishes none of them is reported as a warning. Note that a live
    /// binding sees only what the stage authors, so an output published
    /// here alone gives the .rigexec a table the DCC does not have.
    std::vector<std::string> publish;
    /// The .rigexec file name; empty: "<rig prim name>.rigexec".
    std::string rigexecFile;
};

struct BakedBrain {
    pxr::SdfPath root;
    /// The file name, as brainc names it: the prim path with every other
    /// character than a letter or a digit made '_', leading ones dropped.
    std::string file;
    brain::Program program;
    std::vector<uint8_t> bytes;
};

struct BakeOutput {
    pxr::SdfPath rig;
    std::string rigexecFile;
    std::vector<uint8_t> rigexec;
    /// The bake's published op outputs, in file order.
    std::vector<std::string> opOutputs;
    std::vector<BakedBrain> brains;
    /// brains.json: brainc's manifest, plus the .rigexec file and the bake's
    /// table hash.
    std::string manifest;
    /// What did not stop the build but should be read: taps a brain names
    /// that the bake did not publish, outputs asked for and not published.
    std::vector<std::string> warnings;
};

/// Bakes and compiles. False with diagnostics (load, compile, bake
/// failures, a "bake-publish" error for a --publish entry rigExec refused)
/// otherwise. Every compiled brain is also verified with VerifyPair.
bool BakeBrains(const pxr::UsdStageRefPtr &stage, const BakeOptions &options,
                BakeOutput *out,
                std::vector<brainLoader::LoadDiagnostic> *diagnostics);

/// Writes the .rigexec, every .brainexec and brains.json into \p directory,
/// which is made when missing. False with the reason.
bool WriteBakeOutput(const BakeOutput &output, const std::string &directory,
                     std::string *error);

/// The engine path, without OpenUSD: opens \p rigexec with rigExec's
/// built-in op libraries and \p brainexec, checks the pin, binds the rig
/// host and the taps, and runs one tick, one rig execute and one tap feed.
/// False with the reason; a .brainexec compiled against another bake is
/// refused with brainBinary's message to recompile.
bool VerifyPair(const std::vector<uint8_t> &rigexec,
                const std::vector<uint8_t> &brainexec, std::string *error);

/// VerifyPair on two files.
bool VerifyPairFiles(const std::string &rigexecPath,
                     const std::string &brainexecPath, std::string *error);

} // namespace brainScene

#endif
