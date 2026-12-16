// The value type to rig host kind table. The table lives in
// brainBinary/hostKinds.h; this test reaches it through the forwarding
// header at its former path, which must keep working.

#include "testUtil.h"

#include "brainCompile/hostKinds.h"

#include <cstring>

using namespace braintest;

int
main()
{
    // The numbers are rigExec's RigExecHostValueKind.
    CHECK_EQ(kHostKindDouble, 0);
    CHECK_EQ(kHostKindFloat, 1);
    CHECK_EQ(kHostKindBool, 2);
    CHECK_EQ(kHostKindInt, 3);
    CHECK_EQ(kHostKindMatrix4d, 4);
    CHECK_EQ(kHostKindToken, 5);
    CHECK_EQ(kHostKindVec3d, 6);
    CHECK_EQ(kHostKindVec3f, 7);
    CHECK_EQ(kHostKindIntArray, 8);
    CHECK_EQ(kHostKindBoolArray, 16);
    CHECK_EQ(kHostKindVec3i, 17);
    CHECK_EQ(kHostKindCount, 18);

    // allowed[type][kind], kinds 0..17, then two unknown kinds.
    const int kinds = 20;
    bool allowed[kValueTypeCount][20] = {};
    allowed[int(ValueType::Float)][kHostKindDouble] = true;
    allowed[int(ValueType::Float)][kHostKindFloat] = true;
    allowed[int(ValueType::Bool)][kHostKindBool] = true;
    allowed[int(ValueType::Int)][kHostKindInt] = true;
    allowed[int(ValueType::Float3)][kHostKindVec3d] = true;
    allowed[int(ValueType::Float3)][kHostKindVec3f] = true;
    allowed[int(ValueType::Float3)][kHostKindMatrix4d] = true;
    allowed[int(ValueType::Quatf)][kHostKindMatrix4d] = true;
    for (int t = 0; t < kValueTypeCount; ++t)
        for (int k = 0; k < kinds; ++k) {
            const bool got = CanWriteHostKind(ValueType(t), uint8_t(k));
            if (got != allowed[t][k]) {
                std::printf("CanWriteHostKind(%s, %s) = %d\n",
                            ValueTypeName(ValueType(t)), HostKindName(uint8_t(k)),
                            int(got));
                ++gFailures;
            }
        }
    CHECK(!CanWriteHostKind(ValueType::Float, 255));
    CHECK(!CanWriteHostKind(ValueType(99), kHostKindDouble));

    CHECK(IsScalarFloatHostKind(kHostKindDouble));
    CHECK(IsScalarFloatHostKind(kHostKindFloat));
    for (int k = 2; k < kinds; ++k)
        CHECK(!IsScalarFloatHostKind(uint8_t(k)));

    CHECK(std::strcmp(HostKindName(kHostKindVec3d), "vec3d") == 0);
    CHECK(std::strcmp(HostKindName(kHostKindVec3i), "vec3i") == 0);
    CHECK(std::strcmp(HostKindName(200), "unknown") == 0);

    // The compiler applies the table to every RigBinding and LayerDrive.
    const ValueType types[] = {ValueType::Bool, ValueType::Int, ValueType::Float,
                               ValueType::Float2, ValueType::Float3,
                               ValueType::Quatf, ValueType::Event};
    for (ValueType t : types)
        for (int k = 0; k < kHostKindCount; ++k) {
            Builder b;
            b.d.rigInputCount = 1;
            const uint32_t s = b.Slot("value", t);
            b.RigBinding("Bind", DescRef::Slot(s), 0, uint8_t(k));
            std::vector<Diagnostic> diags;
            Program p;
            const bool ok = Compile(b.d, &p, &diags);
            CHECK_EQ(ok, CanWriteHostKind(t, uint8_t(k)));
            if (!ok)
                CHECK(Has(diags, Diagnostic::Severity::Error, "type-mismatch",
                          {"Bind", ValueTypeName(t), HostKindName(uint8_t(k))}));
        }
    for (int k = 0; k < kHostKindCount; ++k) {
        Builder b;
        b.d.rigInputCount = 1;
        b.LayerDrive("Layer", 0, uint8_t(k), 1.0);
        std::vector<Diagnostic> diags;
        Program p;
        const bool ok = Compile(b.d, &p, &diags);
        CHECK_EQ(ok, k == kHostKindDouble || k == kHostKindFloat);
        if (!ok)
            CHECK(Has(diags, Diagnostic::Severity::Error, "type-mismatch",
                      {"Layer", HostKindName(uint8_t(k))}));
    }

    return Finish("brainCompileHostKinds");
}
