// Automation tests (Session Frontend > Automation, filter "UsdBrain", or
// -ExecCmds="Automation RunTests UsdBrain"). The fixture test needs the
// files the native tests write (plugins/unreal/Native, ctest's
// unrealFixtures): point USDBRAIN_TEST_FIXTURES at that directory.
#include "BrainComponent.h"
#include "BrainProgramAsset.h"
#include "Core/BrainCoreBasis.h"
#include "Core/BrainCoreClock.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RigProgramAsset.h"
#include "UsdBrainRuntimeModule.h"

#include "brain_rig_c.h"

#if WITH_DEV_AUTOMATION_TESTS

// A macro, not a constant: EAutomationTestFlags is a namespaced enum in
// UE 5.4 and an enum class from 5.5, and the expression suits both.
#define USDBRAIN_TEST_FLAGS \
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

namespace
{

UsdBrainCore::Mat4 CoreRotation(const FVector& Axis, double Degrees, const FVector& Translation)
{
    const FQuat Q(Axis.GetSafeNormal(), FMath::DegreesToRadians(Degrees));
    UsdBrainCore::Xform X = UsdBrainCore::XformIdentity();
    X.Rotation[0] = Q.X;
    X.Rotation[1] = Q.Y;
    X.Rotation[2] = Q.Z;
    X.Rotation[3] = Q.W;
    X.Translation[0] = Translation.X;
    X.Translation[1] = Translation.Y;
    X.Translation[2] = Translation.Z;
    return UsdBrainCore::MatrixFromXform(X);
}

FMatrix ToFMatrix(const UsdBrainCore::Mat4& M)
{
    FMatrix Out;
    for (int32 Row = 0; Row < 4; ++Row)
    {
        for (int32 Col = 0; Col < 4; ++Col)
        {
            Out.M[Row][Col] = M.M[Row * 4 + Col];
        }
    }
    return Out;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUsdBrainNativeLibraryTest, "UsdBrain.Native.Library", USDBRAIN_TEST_FLAGS)
bool FUsdBrainNativeLibraryTest::RunTest(const FString& Parameters)
{
    if (!TestTrue(TEXT("the native library is loaded: ") + FUsdBrainRuntimeModule::GetNativeLibraryError(),
            FUsdBrainRuntimeModule::IsNativeLibraryLoaded()))
    {
        return false;
    }
    TestEqual(TEXT("C API version"), brain_api_version(), static_cast<uint32>(BRAIN_C_API_VERSION));
    TestEqual(TEXT("brain_rig API version"), brain_rig_api_version(), static_cast<uint32>(BRAIN_RIG_C_API_VERSION));
    char* Error = nullptr;
    const uint8 Junk[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    TestNull(TEXT("junk is not a program"), brain_load(Junk, sizeof(Junk), &Error));
    TestNotNull(TEXT("with a reason"), Error);
    brain_free_string(Error);
    return true;
}

// The core's matrix layout is FMatrix's: the same 16 numbers transform a
// point the same way in both, and the core's decomposition is FTransform's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUsdBrainBasisAgreesWithEngineTest, "UsdBrain.Core.BasisAgreesWithEngine", USDBRAIN_TEST_FLAGS)
bool FUsdBrainBasisAgreesWithEngineTest::RunTest(const FString& Parameters)
{
    const FVector Axes[] = {FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector, FVector(0.48, 0.6, 0.64)};
    const double Angles[] = {0.0, 30.0, 90.0, -135.0, 180.0};
    for (const UsdBrainCore::EUpAxis Up : {UsdBrainCore::EUpAxis::Y, UsdBrainCore::EUpAxis::Z})
    {
        UsdBrainCore::FConvention Convention;
        Convention.UpAxis = Up;
        Convention.MetersPerUnit = 0.01;
        const UsdBrainCore::FBasis Basis(Convention);
        for (const FVector& Axis : Axes)
        {
            for (const double Angle : Angles)
            {
                const UsdBrainCore::Mat4 Source = CoreRotation(Axis, Angle, FVector(1.0, 2.0, 3.0));
                const UsdBrainCore::Mat4 Converted = Basis.MatrixToUnreal(Source);
                const FMatrix EngineMatrix = ToFMatrix(Converted);
                const FTransform EngineTransform(EngineMatrix);
                const UsdBrainCore::Xform CoreTransform = UsdBrainCore::XformFromMatrix(Converted);

                const FVector Point(0.3, -1.2, 2.5);
                const double PointArray[3] = {Point.X, Point.Y, Point.Z};
                double CorePoint[3];
                UsdBrainCore::Mat4TransformPoint(Converted, PointArray, CorePoint);
                const FVector ByMatrix = EngineMatrix.TransformPosition(Point);
                const FVector ByTransform = EngineTransform.TransformPosition(Point);
                TestTrue(TEXT("FMatrix transforms like the core"), ByMatrix.Equals(FVector(CorePoint[0], CorePoint[1], CorePoint[2]), 1e-6));
                TestTrue(TEXT("FTransform transforms like the core"), ByTransform.Equals(ByMatrix, 1e-6));
                const FQuat CoreQuat(CoreTransform.Rotation[0], CoreTransform.Rotation[1], CoreTransform.Rotation[2], CoreTransform.Rotation[3]);
                TestTrue(TEXT("same rotation"), FMath::Abs(CoreQuat | EngineTransform.GetRotation()) > 1.0 - 1e-9);
                TestTrue(TEXT("same translation"), EngineTransform.GetTranslation().Equals(
                    FVector(CoreTransform.Translation[0], CoreTransform.Translation[1], CoreTransform.Translation[2]), 1e-9));
                TestTrue(TEXT("a proper rotation"), FMath::IsNearlyEqual(EngineMatrix.Determinant(), 1.0, 1e-9));
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUsdBrainClockTest, "UsdBrain.Core.FixedStepClock", USDBRAIN_TEST_FLAGS)
bool FUsdBrainClockTest::RunTest(const FString& Parameters)
{
    UsdBrainCore::FFixedStepClock Clock;
    Clock.Configure(60.0, 4);
    int32 Steps = 0;
    for (int32 Frame = 0; Frame < 600; ++Frame)
    {
        Steps += static_cast<int32>(Clock.Advance(1.0 / 60.0));
    }
    TestEqual(TEXT("one step per frame at the tick rate"), Steps, 600);
    TestEqual(TEXT("a spike is clamped"), Clock.Advance(1.0), 4u);
    return true;
}

// The whole runtime path on the native fixtures: assets, rig pin check,
// the component's fixed steps, pose publication and rollback.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUsdBrainFixtureLoopTest, "UsdBrain.Runtime.FixtureLoop", USDBRAIN_TEST_FLAGS)
bool FUsdBrainFixtureLoopTest::RunTest(const FString& Parameters)
{
    const FString Dir = FPlatformMisc::GetEnvironmentVariable(TEXT("USDBRAIN_TEST_FIXTURES"));
    if (Dir.IsEmpty())
    {
        AddWarning(TEXT("USDBRAIN_TEST_FIXTURES is not set; skipped (see the README)"));
        return true;
    }
    TArray<uint8> RigBytes, OtherRigBytes, BrainBytes;
    if (!TestTrue(TEXT("fixtures readable"), FFileHelper::LoadFileToArray(RigBytes, *FPaths::Combine(Dir, TEXT("ball.rigexec"))) &&
            FFileHelper::LoadFileToArray(OtherRigBytes, *FPaths::Combine(Dir, TEXT("ball_one.rigexec"))) &&
            FFileHelper::LoadFileToArray(BrainBytes, *FPaths::Combine(Dir, TEXT("ball.brainexec")))))
    {
        return false;
    }

    URigProgramAsset* Rig = NewObject<URigProgramAsset>();
    URigProgramAsset* OtherRig = NewObject<URigProgramAsset>();
    FString Error;
    TestTrue(TEXT("rig imports"), Rig->SetRigBytes(RigBytes, Error));
    TestTrue(TEXT("other rig imports"), OtherRig->SetRigBytes(OtherRigBytes, Error));
    TestEqual(TEXT("two published op outputs"), Rig->OpOutputs.Num(), 2);
    TestTrue(TEXT("joints"), Rig->Joints.Num() > 0);

    UBrainProgramAsset* Brain = NewObject<UBrainProgramAsset>();
    TestFalse(TEXT("refused against another rig"), Brain->SetProgramBytes(BrainBytes, OtherRig, Error));
    TestTrue(TEXT("with the C API's message"), Error.Contains(TEXT("recompile")));
    TestTrue(TEXT("accepted against its rig"), Brain->SetProgramBytes(BrainBytes, Rig, Error));
    TestEqual(TEXT("pinned to the rig"), Brain->RigHash, Rig->TableHash);
    TestEqual(TEXT("tick rate"), Brain->TickRate, 60.0);
    TestTrue(TEXT("a Move channel"), Brain->Channels.ContainsByPredicate([](const FBrainChannelInfo& C) { return C.Label == TEXT("Move"); }));

    UBrainComponent* Component = NewObject<UBrainComponent>();
    Component->Program = Brain;
    if (!TestTrue(TEXT("starts"), Component->StartBrain()))
    {
        return false;
    }
    TestTrue(TEXT("held input"), Component->SetHeldInputByName(TEXT("Move"), FBrainValue::MakeFloat2(FVector2D(1.0, 0.25)), TEXT("Player")));
    TestFalse(TEXT("wrong type refused"), Component->PushInputByName(TEXT("Move"), FBrainValue::MakeFloat(1.0f), NAME_None));
    TestFalse(TEXT("an Out channel refused"), Component->PushInputByName(TEXT("RollOut"), FBrainValue::MakeFloat(1.0f), NAME_None));
    TestEqual(TEXT("ten steps"), Component->AdvanceFixedSteps(10), 10);
    TestEqual(TEXT("tick count"), Component->GetTickCount(), static_cast<int64>(10));

    TArray<FTransform> Previous, Current;
    float Alpha = 0.0f;
    uint64 Step = 0;
    TestTrue(TEXT("a pose was published"), Component->CopyPoseForAnimation(Previous, Current, Alpha, Step));
    TestEqual(TEXT("one transform per joint"), Current.Num(), Rig->Joints.Num());
    // The Root joint sits at tx = 1 (rig metres, Y-up) -> 100 cm on X.
    const int32 Root = Rig->Joints.IndexOfByPredicate([](const FRigJointInfo& J) { return J.Path.EndsWith(TEXT("/Joints/Root")); });
    if (TestTrue(TEXT("a Root joint"), Root != INDEX_NONE))
    {
        TestTrue(TEXT("Root at x = 100 cm"), FMath::IsNearlyEqual(Current[Root].GetTranslation().X, 100.0, 1e-3));
    }

    FBrainValue Roll;
    TestTrue(TEXT("Out channel readable"), Component->GetOutChannel(TEXT("RollOut"), Roll));
    TArray<uint8> Snapshot;
    TestTrue(TEXT("snapshot"), Component->SaveSnapshot(Snapshot));
    Component->AdvanceFixedSteps(5);
    TestTrue(TEXT("restore"), Component->RestoreSnapshot(Snapshot));
    TestEqual(TEXT("back at tick 10"), Component->GetTickCount(), static_cast<int64>(10));
    Component->StopBrain();
    TestFalse(TEXT("stopped"), Component->IsRunning());
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
