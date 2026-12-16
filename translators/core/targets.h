#ifndef USDBRAIN_TRANSLATORS_CORE_TARGETS_H
#define USDBRAIN_TRANSLATORS_CORE_TARGETS_H

/// The built-in translators and what every Translate shares at its end.

#include "translators/core/portable.h"
#include "translators/core/translator.h"

#include <memory>
#include <string>
#include <vector>

namespace brainXlate {

std::unique_ptr<BrainTranslator> MakeOmniverseTranslator();
std::unique_ptr<BrainTranslator> MakeGodotTranslator();
std::unique_ptr<BrainTranslator> MakeUnityTranslator();
std::unique_ptr<BrainTranslator> MakeUnrealTranslator();

/// Where a brain's files go: "<dir>/<stem>" relative to the output
/// directory. The BrainRoot's brain:<engine>:assetPath hint decides when it
/// is authored (its scheme or root, "res://", "Assets/" or "/Game/", is
/// stripped, and so is its extension); else the options' base name; else
/// the brain's label as an identifier.
std::string AssetStem(const brain::BrainDesc &desc,
                      const TranslateContext &context, const char *engine);

/// The manifest entries of the shared model: one per stable id the model
/// names, with \p asset as the asset that holds it.
void ModelManifestEntries(const PortableBrain &brain, const std::string &asset,
                          std::vector<ManifestEntry> *entries);

/// The end of every Translate: sorts the assets, fills the manifest from
/// \p entries, compares it with the previous export (added, updated,
/// renamed, removed), and applies strict. Returns false when the export
/// fails; the assets are then cleared.
bool FinishTranslate(const TranslateContext &context, const char *target,
                     std::vector<ManifestEntry> entries,
                     TranslateResult *result);

/// The brain-rule data a target's runtime glue follows, in the camelCase
/// shape translators/tests/glue_model.py reads: states (name, label, chain
/// of BrainDesc state labels), initial, transitions (name, label,
/// blendTicks, curve, interruptible), parameters (name, label, type, feed),
/// actions (name, label, parameter, type, default, range), layers, events
/// (with their trigger in disjunctive normal form: terms of literals),
/// locomotion, and the engine's axis map.
Json GlueDataJson(const brain::BrainDesc &desc, const PortableBrain &brain,
                  const std::string &engine);

/// \p expr as a JSON tree: {"op": "and" | "or" | "xor" | "not", "args":
/// [...]}, {"op": "<" ..., "param": name, "value": number | "other": name},
/// {"param": name} for a bool parameter, {"op": "always" | "never"}.
Json ExprJson(const Expr &expr, const PortableBrain &brain);

/// Text helpers for writers.
std::string Indent(int depth);

} // namespace brainXlate

#endif
