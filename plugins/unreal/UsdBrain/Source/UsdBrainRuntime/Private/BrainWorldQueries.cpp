// The world query bridge: UBrainComponent::AnswerSensor_Implementation.
//
// Runs inside brain_tick on the game thread, synchronously, so the answer
// is a function of the world as it stands at the step; it lands in the
// sensor's slot on the next step, by the brain's design. By sensor kind:
//
//   Raycast    a line trace from the origin along the character's forward
//              axis, Range metres long, on the tag's trace channel
//   Sight      actors of the tag's object types within Range and inside
//              the Fov cone, each with an unblocked line of sight
//   Hearing    actors of the tag's object types within Range, any direction
//   Proximity  the same as Hearing
//   NavQuery   the nearest Hearing-style find, then a synchronous navmesh
//              path to it (UNavigationSystemV1::FindPathToLocationSynchronously)
//
// A found actor must carry the filter tag in AActor::Tags unless the
// tag's FBrainSensorTagMapping says otherwise; a sensor without tags
// accepts any actor. What the answer holds is decided by the sensor's
// result type (Core/BrainCoreSensors.h).
#include "BrainComponent.h"

#include "BrainComponentState.h"
#include "BrainSensorMapping.h"
#include "BrainValueConversion.h"
#include "CollisionQueryParams.h"
#include "Components/SceneComponent.h"
#include "Core/BrainCoreSensors.h"
#include "DrawDebugHelpers.h"
#include "Engine/OverlapResult.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

namespace
{
using namespace UsdBrainCore;

struct FTagQuery
{
    ECollisionChannel TraceChannel = ECC_Visibility;
    FCollisionObjectQueryParams ObjectParams;
    FName RequiredTag;
};

/** The engine queries a sensor runs: one per filter tag, or one untagged. */
TArray<FTagQuery> MakeTagQueries(const FBrainSensorBinding& Sensor, const UBrainSensorMapping* Mapping,
    ECollisionChannel DefaultChannel)
{
    TArray<FTagQuery> Queries;
    const auto DefaultObjects = []() {
        FCollisionObjectQueryParams Params;
        Params.AddObjectTypesToQuery(ECC_Pawn);
        Params.AddObjectTypesToQuery(ECC_WorldDynamic);
        return Params;
    };
    if (Sensor.Tags.Num() == 0)
    {
        FTagQuery& Query = Queries.AddDefaulted_GetRef();
        Query.TraceChannel = DefaultChannel;
        Query.ObjectParams = DefaultObjects();
        return Queries;
    }
    for (const FName Tag : Sensor.Tags)
    {
        FTagQuery& Query = Queries.AddDefaulted_GetRef();
        const FBrainSensorTagMapping* Found = Mapping ? Mapping->Find(Tag) : nullptr;
        Query.TraceChannel = Found ? Found->TraceChannel.GetValue() : DefaultChannel;
        if (Found && Found->ObjectTypes.Num() > 0)
        {
            Query.ObjectParams = FCollisionObjectQueryParams(Found->ObjectTypes);
        }
        else
        {
            Query.ObjectParams = DefaultObjects();
        }
        Query.RequiredTag = (!Found || Found->bRequireActorTag) ? Tag : NAME_None;
    }
    return Queries;
}
} // namespace

bool UBrainComponent::AnswerSensor_Implementation(int32 Sensor, FBrainValue& Result, float& Confidence)
{
    UWorld* World = GetWorld();
    AActor* Owner = GetOwner();
    if (!State || !World || !Owner || !State->Sensors.IsValidIndex(Sensor))
    {
        return false;
    }
    const FBrainSensorBinding& Binding = State->Sensors[Sensor];
    const double RangeCm = static_cast<double>(Binding.RangeMeters) * 100.0;
    const USceneComponent* CharacterSpace = GetCharacterSpaceComponent();

    // Origin: the rig input the brain last wrote for it, else the eyes.
    FVector Origin;
    FRotator EyesRotation;
    Owner->GetActorEyesViewPoint(Origin, EyesRotation);
    FVector Forward = Binding.Kind == static_cast<uint8>(ESensorKind::Sight) ? EyesRotation.Vector() : Owner->GetActorForwardVector();
    uint8 OriginKind = 0;
    double OriginValues[16];
    if (Binding.OriginInput != BRAIN_NONE && State->Driver &&
        brain_rig_driver_last_input(State->Driver, Binding.OriginInput, &OriginKind, OriginValues))
    {
        const double* Point = nullptr;
        if (OriginKind == 4) // matrix4d: the translation row
        {
            Point = OriginValues + 12;
        }
        else if (OriginKind == 6 || OriginKind == 7) // double3, float3
        {
            Point = OriginValues;
        }
        if (Point)
        {
            double Local[3];
            State->RigBasis.PointToUnreal(Point, Local);
            const FVector ComponentPoint(Local[0], Local[1], Local[2]);
            Origin = CharacterSpace ? CharacterSpace->GetComponentTransform().TransformPosition(ComponentPoint) : ComponentPoint;
        }
    }

    FCollisionQueryParams Params(SCENE_QUERY_STAT(UsdBrainSensor), false, Owner);
    FSensorObservation Observation;
    FVector NearestPoint = FVector::ZeroVector;
    double NearestDistance = TNumericLimits<double>::Max();
    const auto Consider = [&](const FVector& Point) {
        const double Distance = FVector::Distance(Origin, Point);
        ++Observation.Count;
        if (Distance < NearestDistance)
        {
            NearestDistance = Distance;
            NearestPoint = Point;
        }
    };

    const TArray<FTagQuery> Queries = MakeTagQueries(Binding, SensorMapping, DefaultTraceChannel.GetValue());
    const ESensorKind Kind = static_cast<ESensorKind>(Binding.Kind);
    if (Kind == ESensorKind::Raycast)
    {
        for (const FTagQuery& Query : Queries)
        {
            FHitResult Hit;
            if (World->LineTraceSingleByChannel(Hit, Origin, Origin + Forward.GetSafeNormal() * RangeCm, Query.TraceChannel, Params))
            {
                const AActor* HitActor = Hit.GetActor();
                if (Query.RequiredTag.IsNone() || (HitActor && HitActor->ActorHasTag(Query.RequiredTag)))
                {
                    Consider(Hit.ImpactPoint);
                }
            }
        }
    }
    else
    {
        TSet<const AActor*> Seen;
        for (const FTagQuery& Query : Queries)
        {
            TArray<FOverlapResult> Overlaps;
            World->OverlapMultiByObjectType(Overlaps, Origin, FQuat::Identity, Query.ObjectParams,
                FCollisionShape::MakeSphere(static_cast<float>(RangeCm)), Params);
            for (const FOverlapResult& Overlap : Overlaps)
            {
                const AActor* Found = Overlap.GetActor();
                if (!Found || Found == Owner || Seen.Contains(Found))
                {
                    continue;
                }
                if (!Query.RequiredTag.IsNone() && !Found->ActorHasTag(Query.RequiredTag))
                {
                    continue;
                }
                const FVector Target = Found->GetActorLocation();
                const double OriginArray[3] = {Origin.X, Origin.Y, Origin.Z};
                const double ForwardArray[3] = {Forward.X, Forward.Y, Forward.Z};
                const double TargetArray[3] = {Target.X, Target.Y, Target.Z};
                if (Kind == ESensorKind::Sight)
                {
                    if (!WithinSensorCone(OriginArray, ForwardArray, TargetArray, RangeCm, Binding.FovDegrees))
                    {
                        continue;
                    }
                    FHitResult Blocker;
                    FCollisionQueryParams SightParams = Params;
                    SightParams.AddIgnoredActor(Found);
                    if (World->LineTraceSingleByChannel(Blocker, Origin, Target, Query.TraceChannel, SightParams))
                    {
                        continue; // something stands in between
                    }
                }
                else if (!WithinSensorCone(OriginArray, ForwardArray, TargetArray, RangeCm, 360.0))
                {
                    continue;
                }
                Seen.Add(Found);
                Consider(Target);
            }
        }
        if (Kind == ESensorKind::NavQuery && Observation.Count > 0)
        {
            const FVector Target = NearestPoint;
            Observation.Count = 0;
            NearestDistance = TNumericLimits<double>::Max();
            const UNavigationPath* Path =
                UNavigationSystemV1::FindPathToLocationSynchronously(World, Owner->GetActorLocation(), Target, Owner);
            if (Path && Path->IsValid() && !Path->IsPartial() && Path->PathPoints.Num() > 0)
            {
                Observation.Count = 1;
                NearestDistance = Path->GetPathLength();
                NearestPoint = Path->PathPoints.Num() > 1 ? Path->PathPoints[1] : Path->PathPoints[0];
            }
        }
    }

    Observation.bFound = Observation.Count > 0;
    if (Observation.bFound)
    {
        Observation.DistanceMeters = NearestDistance / 100.0;
        const FVector WorldOffset = NearestPoint - Origin;
        const FVector BrainOffset = DirectionToBrain(WorldOffset) / 100.0;
        Observation.Offset[0] = BrainOffset.X;
        Observation.Offset[1] = BrainOffset.Y;
        Observation.Offset[2] = BrainOffset.Z;
    }

#if ENABLE_DRAW_DEBUG
    if (bDrawSensorDebug)
    {
        const FColor Color = Observation.bFound ? FColor::Green : FColor::Red;
        if (Kind == ESensorKind::Raycast)
        {
            DrawDebugLine(World, Origin, Origin + Forward.GetSafeNormal() * RangeCm, Color, false, 0.1f);
        }
        else
        {
            DrawDebugSphere(World, Origin, static_cast<float>(RangeCm), 16, Color, false, 0.1f);
        }
        if (Observation.bFound)
        {
            DrawDebugLine(World, Origin, NearestPoint, FColor::Yellow, false, 0.1f);
        }
    }
#endif

    brain_value Native = UsdBrain::ToNative(Result);
    float NativeConfidence = Confidence;
    if (!ShapeSensorAnswer(Binding.ResultType, Observation, State->bUpIsZ, &Native, &NativeConfidence))
    {
        return false;
    }
    Result = UsdBrain::FromNative(Native);
    Confidence = NativeConfidence;
    return true;
}
