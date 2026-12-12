#include "M1/FieldTransport.h"
#include "Framework/Simulation/UnitModel.h"
#include "M1/FieldMatchSession.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "UObject/ConstructorHelpers.h"

AFieldTransport::AFieldTransport()
{
    UStaticMeshComponent* Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Transport"));
    SetRootComponent(Body);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    Body->SetStaticMesh(Cube.Object);
    Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Body->SetCanEverAffectNavigation(false);
    Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Status"));
    Label->SetupAttachment(Body);
    Label->SetAbsolute(false, true, true);
    Label->SetWorldRotation(FRotator(90, 0, 0));
    Label->SetRelativeLocation(FVector(0,0,90));
    Label->SetHorizontalAlignment(EHTA_Center);
    Label->SetWorldSize(56);
}

void AFieldTransport::Initialize(FGuid Id, bool bToHospital)
{
    MemberId = Id;
    bMedical = bToHospital;
    SetActorScale3D(bMedical ? FVector(1.3, .6, .3) : FVector(.45, .45, .95));
    Label->SetTextRenderColor(bMedical ? FColor::Red : FColor::Cyan);
    Label->SetText(FText::FromString(bMedical ? TEXT("+ HOSPITAL") : TEXT("REINFORCEMENT")));
}

bool AFieldTransport::StepTowards(FVector Destination)
{
    const FVector Start = GetActorLocation();
    Destination.Z = Start.Z;
    const bool bWasBlocked = bBlocked;
    bBlocked = false;
    if (Start.Equals(Destination, 0.1)) return true;
    UWorld* World = GetWorld();
    FVector Next = Destination;
    // Flat M1 maps without nav data use only swept straight segments.
    UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    if (Nav && Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate) && FVector::Dist2D(Start, Destination) > 50)
    {
        UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(World, Start, Destination, this);
        if (!Path || !Path->IsValid() || Path->IsPartial() || Path->PathPoints.Num() < 2)
        {
            if (!bWasBlocked) UE_LOG(LogTemp, Display, TEXT("Roster route unavailable: %s -> %s"), *Start.ToString(), *Destination.ToString());
            bBlocked = true;
            return false;
        }
        if (Path->PathPoints.Num() > 2) Next = Path->PathPoints[1];
        Next.Z = Start.Z;
    }
    const FVector End = Start + (Next - Start).GetClampedToMaxSize(bMedical ? 36.0 : 48.0);
    FCollisionQueryParams Params(SCENE_QUERY_STAT(FieldTransport), false, this);
    FHitResult Hit;
    bBlocked = World->SweepSingleByChannel(Hit, Start, End, FQuat::Identity, ECC_Pawn,
        FCollisionShape::MakeSphere(30.f), Params);
    if (bBlocked && !bWasBlocked) UE_LOG(LogTemp, Display, TEXT("Roster blocked: %s at %s"), *GetNameSafe(Hit.GetActor()), *Start.ToString());
    if (bBlocked || !SetActorLocation(End)) return false;
    return GetActorLocation().Equals(Destination, 0.1);
}

const AFieldTransport* UFieldMatchSession::FindTransport(FGuid MemberId) const
{
    return Transports.FindRef(MemberId).Get();
}

void UFieldMatchSession::ClearTransports()
{
    for (auto& Pair : Transports) if (Pair.Value.IsValid()) Pair.Value->Destroy();
    Transports.Reset();
}

void UFieldMatchSession::AdvanceTransports()
{
    UWorld* World = ClockWorld.Get();
    if (!World || World->GetNetMode() == NM_Client || !State.bSampleMap) return;
    const FVector Hospital = AFieldTransport::Rear();
    UUnitModel* Model = World->GetSubsystem<UUnitModel>();
    bool bChanged = false;
    auto GetCarrier = [&](FGuid Id, FVector Origin, bool bMedical) -> AFieldTransport*
    {
        auto& Weak = Transports.FindOrAdd(Id);
        if (Weak.IsStale()) return nullptr; // Never restart a lost carrier at its destination.
        if (!Weak.IsValid())
        {
            Origin.Z = Hospital.Z;
            Weak = World->SpawnActor<AFieldTransport>(Origin, FRotator::ZeroRotator);
            if (!Weak.IsValid()) return nullptr;
            Weak->Initialize(Id, bMedical);
        }
        Weak->SetActorHiddenInGame(!State.bDetailsAuthorized);
        return Weak.Get();
    };
    for (auto& Battalion : State.Battalions)
    {
        auto Collect = [&](TArray<FFieldMemberSnapshot>& Members, FVector DefaultPickup)
        {
            for (int32 I = Members.Num()-1; I >= 0; --I)
            {
                const auto& Patient = Members[I];
                if (Patient.Condition != EFieldUnitCondition::Incapacitated) continue;
                FUnitSimulationSnapshot Unit;
                const FVector Pickup = Model && Model->ReadSimulationUnit(Patient.Id, Unit) ? Unit.Location : DefaultPickup;
                auto* Carrier = GetCarrier(Patient.Id, Pickup, true);
                if (!Carrier) continue;
                Carrier->Initialize(Patient.Id, true);
                State.EvacuatingMembers.Add(Patient);
                Members.RemoveAt(I);
                bChanged = true;
            }
        };
        Collect(Battalion.Members, Battalion.Location);
        Collect(Battalion.EnRouteMembers, Hospital);
        if (Battalion.Condition == EFieldUnitCondition::Incapacitated)
        {
            Battalion.Condition = EFieldUnitCondition::Healthy;
            for (const auto& Member : Battalion.Members)
                Battalion.Condition = FMath::Max(Battalion.Condition, Member.Condition);
        }
        for (int32 I = Battalion.EnRouteMembers.Num()-1; I >= 0; --I)
        {
            const auto& Member = Battalion.EnRouteMembers[I];
            if (Member.Condition == EFieldUnitCondition::Incapacitated) continue;
            const int32 Lane = Member.TransitLane;
            const FVector Offset(0, Lane * 110, 0);
            auto* Carrier = GetCarrier(Member.Id, Hospital + Offset, false);
            if (!Carrier) continue;
            const bool bAtGoal = Carrier->StepTowards(Battalion.Location + Offset);
            if (Model && Model->HasUnit(Member.Id) && !Model->SetUnitLocation(Member.Id, Carrier->GetActorLocation())) continue;
            if (!bAtGoal) continue;
            Transports.Remove(Member.Id);
            Carrier->Destroy();
            Battalion.Members.Add(Member);
            Battalion.EnRouteMembers.RemoveAt(I);
            bChanged = true;
        }
    }
    for (int32 I = State.EvacuatingMembers.Num()-1; I >= 0; --I)
    {
        auto& Member = State.EvacuatingMembers[I];
        auto* Carrier = Transports.FindRef(Member.Id).Get();
        if (!Carrier) continue;
        Carrier->SetActorHiddenInGame(!State.bDetailsAuthorized);
        if (!Carrier->StepTowards(Hospital)) continue;
        Transports.Remove(Member.Id);
        Carrier->Destroy();
        Member.Condition = EFieldUnitCondition::Healthy;
        State.AvailableMembers.Add(Member);
        State.EvacuatingMembers.RemoveAt(I);
        bChanged = true;
    }
    if (bChanged) Changed.Broadcast();
}
