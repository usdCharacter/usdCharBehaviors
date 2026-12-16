// Every name in schemaTokens.h exists in the schema the plugin ships
// (generatedSchema.usda), so the header cannot drift from it; and every
// concrete prim type of the schema is in the header, so the walk cannot
// miss a new type silently.
#include "testSupport.h"

#include "brainLoader/schemaTokens.h"

#include <pxr/base/vt/array.h>
#include <pxr/usd/sdf/attributeSpec.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/schema.h>

#include <set>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brainLoader;

int
main(int argc, char **argv)
{
    if (argc < 2) {
        std::printf("usage: %s <generatedSchema.usda>\n", argv[0]);
        return 2;
    }
    const SdfLayerRefPtr schema = SdfLayer::FindOrOpen(argv[1]);
    CHECK(schema);
    if (!schema)
        return loaderTest::Finish("brainLoaderSchemaTokens");

    std::set<std::string> types, properties, values;
    for (const SdfPrimSpecHandle &prim : schema->GetRootPrims()) {
        // A concrete type is a class with a type name.
        if (!prim->GetTypeName().IsEmpty())
            types.insert(prim->GetName());
        for (const SdfPropertySpecHandle &property : prim->GetProperties()) {
            properties.insert(property->GetName());
            VtTokenArray allowed;
            if (property->HasField(SdfFieldKeys->AllowedTokens, &allowed))
                for (const TfToken &token : allowed)
                    values.insert(token.GetString());
        }
    }
    CHECK(types.size() == 20); // the spec's twenty prims

    std::set<std::string> headerTypes;
    size_t checked = 0;
    for (const SchemaTokenEntry &entry : AllSchemaTokens()) {
        bool found = true;
        switch (entry.kind) {
        case SchemaTokenKind::PrimType:
            found = types.count(entry.text) != 0;
            headerTypes.insert(entry.text);
            break;
        case SchemaTokenKind::Property:
            found = properties.count(entry.text) != 0;
            break;
        case SchemaTokenKind::Value:
            found = values.count(entry.text) != 0;
            break;
        case SchemaTokenKind::Convention:
        case SchemaTokenKind::Rig:
            // Documented conventions and usdRig names: no schema of this
            // plugin declares them, by definition.
            found = properties.count(entry.text) == 0 &&
                    types.count(entry.text) == 0;
            break;
        }
        if (!found) {
            ++loaderTest::failures;
            std::printf("FAIL: schemaTokens.h %s = \"%s\" is not in %s (or, "
                        "for a convention, is in it)\n",
                        entry.identifier, entry.text, argv[1]);
        }
        ++checked;
    }
    CHECK(checked > 150);
    for (const std::string &type : types)
        if (!headerTypes.count(type)) {
            ++loaderTest::failures;
            std::printf("FAIL: concrete type %s of the schema is not in "
                        "schemaTokens.h\n", type.c_str());
        }

    // The members hold the texts the lists give.
    CHECK(Tokens().BrainRoot == TfToken("BrainRoot"));
    CHECK(Tokens().manipHeldSlot == TfToken("brain:manip:heldSlot"));
    CHECK(Tokens().override_ == TfToken("override"));
    CHECK(Tokens().slotPrefix == TfToken("slot:"));
    return loaderTest::Finish("brainLoaderSchemaTokens");
}
