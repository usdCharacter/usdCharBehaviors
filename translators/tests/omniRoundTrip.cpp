// The Omniverse translator without Kit: structural checks of the layer it
// writes, a write -> read -> write round trip that must give the same
// bytes, and nodes of a hand-made OmniGraph layer (not written by the
// translator) kept untouched through a re-export.
//
//   brainxlateOmniRoundTrip <kit_style_graph.usda> <stage> <brain> <rig table|-> ...
//
// takes the hand-made layer, then any number of (stage, brain, rig table)
// triples.

#include "brainLoader/loader.h"
#include "brainLoader/rigResolver.h"
#include "translators/core/translator.h"
#include "translators/omniverse/omniverse.h"
#include "translators/usd/contextReader.h"

#include <pxr/usd/sdf/copyUtils.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/attributeSpec.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/reference.h>
#include <pxr/usd/sdf/variantSetSpec.h>
#include <pxr/usd/sdf/variantSpec.h>
#include <pxr/usd/usd/stage.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brainXlate;

namespace {

int failures = 0;

template <class Proxy>
void
SetExplicit(Proxy list, const SdfPath &path)
{
    list.ClearEditsAndMakeExplicit();
    list.GetExplicitItems().push_back(path);
}

#define CHECK(cond, what)                                                      \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "FAIL: %s: %s\n", (what).c_str(), #cond);     \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

std::string
ReadText(const std::string &path)
{
    std::ifstream stream(path, std::ios::binary);
    std::ostringstream text;
    text << stream.rdbuf();
    return text.str();
}

/// The exported text of prim \p path of \p text, for comparing specs.
std::string
PrimText(const std::string &text, const SdfPath &path)
{
    SdfLayerRefPtr layer = SdfLayer::CreateAnonymous(".usda");
    SdfLayerRefPtr only = SdfLayer::CreateAnonymous(".usda");
    if (!layer->ImportFromString(text) || !layer->GetPrimAtPath(path))
        return std::string();
    SdfCreatePrimInLayer(only, path.GetParentPath());
    SdfCopySpec(layer, path, only, path);
    std::string out;
    only->ExportToString(&out);
    return out;
}

void
RoundTrip(const std::string &kitLayer, const std::string &stagePath,
          const std::string &brainPath, const std::string &rigTable)
{
    const std::string what = stagePath + " " + brainPath;
    const UsdStageRefPtr stage = UsdStage::Open(stagePath);
    CHECK(stage, what);
    if (!stage)
        return;
    std::string error;
    std::unique_ptr<brainLoader::TableResolver> resolver;
    if (rigTable != "-")
        resolver = brainLoader::TableResolver::Open(rigTable, &error);
    brain::BrainDesc desc;
    brainLoader::BrainPaths paths;
    std::vector<brainLoader::LoadDiagnostic> diagnostics;
    const bool loaded = brainLoader::LoadBrain(stage, SdfPath(brainPath), resolver.get(),
                                               &desc, &diagnostics, &paths);
    CHECK(loaded, what);
    if (!loaded)
        return;
    TranslateContext context;
    std::vector<std::string> warnings;
    ReadTranslateContext(stage, desc, paths, resolver.get(), {}, &context, &warnings);
    const BrainTranslator *omni = FindTranslator("omniverse");
    TranslateResult first;
    CHECK(omni->Translate(desc, context, &first), what);
    CHECK(first.assets.size() == 1, what);
    if (first.assets.size() != 1)
        return;
    const Asset &asset = first.assets[0];
    for (const std::string &problem : CheckOmniLayer(asset.bytes))
        CHECK(problem.empty(), what + ": " + problem);

    // Write, read, write: the same bytes.
    brain::BrainDesc read;
    TranslateContext readContext;
    std::vector<std::string> unknown;
    CHECK(ReadOmniLayer(asset.bytes, &read, &readContext, &unknown, &error),
          what + ": " + error);
    CHECK(unknown.empty(), what);
    TranslateResult second;
    CHECK(omni->Translate(read, readContext, &second), what);
    CHECK(second.assets.size() == 1 && second.assets[0].bytes == asset.bytes,
          what + ": write -> read -> write changed the layer");
    CHECK(second.assets.size() == 1 && second.assets[0].path == asset.path, what);
    if (second.assets.size() == 1 && second.assets[0].bytes != asset.bytes) {
        std::ofstream(asset.path + ".first.usda") << asset.bytes;
        std::ofstream(asset.path + ".second.usda") << second.assets[0].bytes;
    }

    // Graft the hand-made layer's nodes into the translated graph, re-export
    // onto it, and find them unchanged.
    SdfLayerRefPtr kit = SdfLayer::CreateAnonymous(".usda");
    SdfLayerRefPtr grafted = SdfLayer::CreateAnonymous(".usda");
    CHECK(kit->ImportFromString(kitLayer) && grafted->ImportFromString(asset.bytes), what);
    for (const std::string &problem : CheckOmniLayer(kitLayer))
        CHECK(problem.empty(), "kit_style_graph.usda: " + problem);
    const SdfPath kitGraph("/Scene/ActionGraph");
    SdfPath graph;
    for (const SdfPrimSpecHandle &root : grafted->GetRootPrims())
        graph = root->GetPath().AppendChild(TfToken("ActionGraph"));
    std::vector<SdfPath> moved;
    for (const SdfPrimSpecHandle &node : kit->GetPrimAtPath(kitGraph)->GetNameChildren()) {
        const SdfPath to = graph.AppendChild(node->GetNameToken());
        SdfCopySpec(kit, node->GetPath(), grafted, to);
        moved.push_back(to);
    }
    // The connection between the two grafted nodes now points into the
    // translated graph.
    SdfPrimSpecHandle scale = grafted->GetPrimAtPath(graph.AppendChild(TfToken("studio_scale")));
    if (scale)
        if (scale)
        SetExplicit(scale->GetAttributes().get(TfToken("inputs:a"))->GetConnectionPathList(),
                    graph.AppendChild(TfToken("studio_const")).AppendProperty(TfToken("outputs:value")));
    // What a person adds in Kit around the brain's own prims, which the
    // rewrite once dropped: a connection from an unknown node INTO a
    // brain-written node (on an input the brain does not write), metadata
    // on a brain-written attribute, and a reference and a variant set on
    // the graph prim.
    SdfPath brainNode;
    for (const SdfPrimSpecHandle &node : grafted->GetPrimAtPath(graph)->GetNameChildren())
        if (std::find(moved.begin(), moved.end(), node->GetPath()) == moved.end() &&
            node->GetAttributes().get(TfToken("node:type"))) {
            brainNode = node->GetPath();
            break;
        }
    const SdfPath studioOut =
        graph.AppendChild(TfToken("studio_scale")).AppendProperty(TfToken("outputs:result"));
    const SdfPath gainPath = brainNode.AppendProperty(TfToken("inputs:studioGain"));
    const SdfPath typePath = brainNode.AppendProperty(TfToken("node:type"));
    if (SdfPrimSpecHandle node = grafted->GetPrimAtPath(brainNode)) {
        SdfAttributeSpecHandle gain = SdfAttributeSpec::New(
            node, "inputs:studioGain", SdfValueTypeNames->Double);
        SetExplicit(gain->GetConnectionPathList(), studioOut);
        node->GetAttributes().get(TfToken("node:type"))->SetDocumentation("studio note");
    }
    CHECK(!brainNode.IsEmpty(), what + ": a brain-written node in the graph");
    if (SdfPrimSpecHandle g = grafted->GetPrimAtPath(graph)) {
        g->GetReferenceList().Prepend(SdfReference("studio_base.usda", SdfPath("/Base")));
        SdfVariantSetSpecHandle lod = SdfVariantSetSpec::New(g, "lod");
        SdfVariantSpecHandle high = SdfVariantSpec::New(lod, "high");
        SdfPrimSpec::New(high->GetPrimSpec(), "studio_extra", SdfSpecifierDef, "Scope");
        g->SetVariantSelection("lod", "high");
    }
    std::string graftedText;
    grafted->ExportToString(&graftedText);
    for (const std::string &problem : CheckOmniLayer(graftedText))
        CHECK(problem.empty(), what + " grafted: " + problem);
    TranslateContext again = context;
    again.existingAssets[asset.path] = graftedText;
    TranslateResult third;
    CHECK(omni->Translate(desc, again, &third), what);
    CHECK(third.assets.size() == 1, what);
    if (third.assets.size() != 1)
        return;
    for (const SdfPath &path : moved)
        CHECK(!PrimText(graftedText, path).empty() &&
                  PrimText(third.assets[0].bytes, path) == PrimText(graftedText, path),
              what + ": unknown node " + path.GetString() + " was not kept as it was");
    {
        SdfLayerRefPtr out = SdfLayer::CreateAnonymous(".usda");
        CHECK(out->ImportFromString(third.assets[0].bytes), what);
        SdfAttributeSpecHandle gain = out->GetAttributeAtPath(gainPath);
        CHECK(gain && gain->GetConnectionPathList().GetAddedOrExplicitItems() ==
                          SdfPathVector{studioOut},
              what + ": the connection from an unknown node into a brain node was lost");
        SdfAttributeSpecHandle type = out->GetAttributeAtPath(typePath);
        CHECK(type && type->GetDocumentation() == "studio note",
              what + ": metadata on a brain-written attribute was lost");
        SdfPrimSpecHandle g = out->GetPrimAtPath(graph);
        CHECK(g && g->GetReferenceList().GetPrependedItems().size() == 1,
              what + ": the graph prim's reference was lost");
        CHECK(g && g->GetVariantSelections().count("lod") &&
                  out->GetPrimAtPath(graph.AppendVariantSelection("lod", "high")
                                         .AppendChild(TfToken("studio_extra"))),
              what + ": the graph prim's variant set was lost");
    }
    unknown.clear();
    CHECK(ReadOmniLayer(third.assets[0].bytes, &read, &readContext, &unknown, &error), what);
    CHECK(unknown.size() == moved.size(), what + ": the reader lists the unknown nodes");
    // A second re-export onto that keeps it byte for byte.
    again.existingAssets[asset.path] = third.assets[0].bytes;
    TranslateResult fourth;
    CHECK(omni->Translate(desc, again, &fourth), what);
    CHECK(fourth.assets.size() == 1 && fourth.assets[0].bytes == third.assets[0].bytes,
          what + ": a re-export onto a re-export changed it");
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc < 2 || (argc - 2) % 3 != 0) {
        std::fprintf(stderr, "usage: brainxlateOmniRoundTrip <kit layer> "
                             "(<stage> <brain> <rig table|->)...\n");
        return 2;
    }
    std::string error;
    if (!brainLoader::RegisterSchemaPlugin({BRAINXLATE_SOURCE_PLUGIN_DIR}, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const std::string kit = ReadText(argv[1]);
    std::string notMine;
    brain::BrainDesc desc;
    TranslateContext context;
    std::vector<std::string> unknown;
    CHECK(!ReadOmniLayer(kit, &desc, &context, &unknown, &notMine),
          std::string("a layer not written by brainxlate is refused"));
    for (int i = 2; i + 2 < argc; i += 3)
        RoundTrip(kit, argv[i], argv[i + 1], argv[i + 2]);
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("ok: Omniverse layers of %d brain(s) round-trip\n", (argc - 2) / 3);
    return 0;
}
