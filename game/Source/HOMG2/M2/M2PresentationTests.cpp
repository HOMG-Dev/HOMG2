#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2PresentationCue.h"
#include "M2/M2SuppressionSimulation.h"
#include "M2/M2UnitMarker.h"
#include "Tests/AutomationCommon.h"

namespace
{
FUnitSpawnDefinition MakeD3MarkerDefinition()
{
    FUnitSpawnDefinition Definition;
    Definition.MemberId = FGuid(0xD3000001u, 0xD3000002u, 0xD3000003u, 0xD3000004u);
    Definition.BattalionId = FGuid(0xD3000011u, 0xD3000012u, 0xD3000013u, 0xD3000014u);
    Definition.Team = EUnitTeam::Vanguard;
    Definition.Location = FVector(100.f, 200.f, 60.f);
    Definition.MaximumHealth = 100.f;
    Definition.MaximumOrganization = 100.f;
    Definition.Equipment.Kind = EUnitEquipmentKind::DirectFire;
    Definition.Equipment.Damage = 32.f;
    Definition.Equipment.Range = 1400.f;
    return Definition;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2PresentationContractTest,
    "HOMG2.M2.Presentation.CueAndMarkerContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2PresentationContractTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create D3 presentation world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }
    UWorld* World = Wrapper.GetTestWorld();
    UUnitModel* UnitModel = World ? World->GetSubsystem<UUnitModel>() : nullptr;
    UM2FixedStepSimulation* Simulation = World ? World->GetSubsystem<UM2FixedStepSimulation>() : nullptr;
    if (!TestNotNull(TEXT("D3 UnitModel"), UnitModel) ||
        !TestNotNull(TEXT("D3 fixed-step simulation"), Simulation))
    {
        return false;
    }

    const FUnitSpawnDefinition Definition = MakeD3MarkerDefinition();
    if (!TestTrue(TEXT("Create D3 marker unit"), UnitModel->CreateUnits({Definition})))
    {
        return false;
    }

    AM2UnitMarker* Marker = World->SpawnActor<AM2UnitMarker>();
    if (!TestNotNull(TEXT("Spawn D3 unit marker"), Marker) ||
        !TestTrue(TEXT("Initialize D3 unit marker"),
            Marker->Initialize(UnitModel, Definition.MemberId, Definition.BattalionId,
                Definition.Team, FText::FromString(TEXT("VANGUARD D3")))))
    {
        return false;
    }
    Marker->BindFixedStepSimulation(Simulation);
    TestFalse(TEXT("Healthy marker is upright"), Marker->IsPresentationIncapacitated());
    TestTrue(TEXT("Healthy marker has no persistent warning indicator"),
        !Marker->IsPresentationIndicatorVisible() || Marker->GetPresentationStatusText().IsEmpty());

    UM2SuppressionSimulationSubsystem* Suppression = World->GetSubsystem<UM2SuppressionSimulationSubsystem>();
    FM2SuppressionConfiguration SuppressionConfiguration;
    SuppressionConfiguration.PressureWarningThreshold = 0.02f;
    SuppressionConfiguration.RetreatBaseThreshold = 0.05f;
    SuppressionConfiguration.RetreatThresholdJitter = 0.f;
    if (!TestNotNull(TEXT("D3 suppression subsystem exists"), Suppression) ||
        !TestTrue(TEXT("Configure visual retreat state"),
            Suppression->Configure(SuppressionConfiguration)))
    {
        return false;
    }
    Simulation->SetSuppressionSimulationSubsystem(Suppression);
    FUnitSimulationSnapshot PressuredUnit;
    TestTrue(TEXT("Read marker unit for pressure fixture"), UnitModel->ReadSimulationUnit(Definition.MemberId, PressuredUnit));
    PressuredUnit.CurrentHealth = 60.f;
    PressuredUnit.CurrentOrganization = 50.f;
    FUnitSimulationSnapshot VisibleThreat = PressuredUnit;
    VisibleThreat.MemberId = FGuid(0xD3000021u, 0xD3000022u, 0xD3000023u, 0xD3000024u);
    VisibleThreat.BattalionId = FGuid(0xD3000031u, 0xD3000032u, 0xD3000033u, 0xD3000034u);
    VisibleThreat.Team = EUnitTeam::Opposition;
    VisibleThreat.Location = PressuredUnit.Location + FVector(500.f, 0.f, 0.f);
    FM2LocalUnitObservation PressuredObservation;
    PressuredObservation.ObserverId = Definition.MemberId;
    PressuredObservation.BattalionId = Definition.BattalionId;
    PressuredObservation.Team = Definition.Team;
    PressuredObservation.ObserverLocation = PressuredUnit.Location;
    PressuredObservation.VisibleEnemies.Add({VisibleThreat.MemberId, VisibleThreat.BattalionId,
        VisibleThreat.Team, VisibleThreat.Location, 500.f});
    TArray<FUnitSimulationSnapshot> PressureSamples{PressuredUnit, VisibleThreat};
    TMap<FGuid, FM2LocalUnitObservation> PressureObservations;
    PressureObservations.Add(Definition.MemberId, PressuredObservation);
    Suppression->UpdateState(0, 0xD3000051u, PressureSamples, PressureObservations, nullptr, nullptr);
    Marker->BindFixedStepSimulation(Simulation);
    TestEqual(TEXT("Pressure-state directive is visible as a withdrawal cue"),
        Marker->GetPresentationStatusText(), FString(TEXT("WITHDRAWING")));
    Suppression->ResetRun();
    Marker->BindFixedStepSimulation(Simulation);

    FUnitDamageApplication Lethal;
    Lethal.DamageEventId = FGuid(0xD3000101u, 0xD3000102u, 0xD3000103u, 0xD3000104u);
    Lethal.TargetId = Definition.MemberId;
    Lethal.HealthDamage = 100.f;
    Lethal.OrganizationDamage = 50.f;
    if (!TestTrue(TEXT("Apply canonical lethal D2 damage"), UnitModel->ApplyAuthoritativeDamage(Lethal)))
    {
        return false;
    }
    Marker->BindFixedStepSimulation(Simulation);
    TestTrue(TEXT("Marker exposes persistent incap posture"), Marker->IsPresentationIncapacitated());
    TestTrue(TEXT("Marker status identifies incap"), Marker->GetPresentationStatusText() == TEXT("INCAPACITATED"));
    TestTrue(TEXT("Marker warning indicator is visible"), Marker->IsPresentationIndicatorVisible());
    TestTrue(TEXT("Incap posture is fallen, not upright"),
        !Marker->GetPresentationMarkerRotation().Equals(FRotator::ZeroRotator, 1.f));

    Marker->SetPresentationEnabled(false);
    TestFalse(TEXT("Disabled presentation hides incap posture"), Marker->IsPresentationIncapacitated());
    TestTrue(TEXT("Disabled presentation restores upright baseline"),
        Marker->GetPresentationMarkerRotation().Equals(FRotator::ZeroRotator, 1.f));
    TestFalse(TEXT("Disabled presentation hides status indicator"), Marker->IsPresentationIndicatorVisible());

    FUnitSimulationSnapshot AfterDisable;
    TestTrue(TEXT("Disabled presentation leaves authoritative state readable"),
        UnitModel->ReadSimulationUnit(Definition.MemberId, AfterDisable));
    TestTrue(TEXT("Disabled presentation does not restore health"), FMath::IsNearlyZero(AfterDisable.CurrentHealth));

    Marker->SetPresentationEnabled(true);
    TestTrue(TEXT("Re-enabling restores persistent incaps"), Marker->IsPresentationIncapacitated());
    TestTrue(TEXT("Re-enabling restores status"), Marker->GetPresentationStatusText() == TEXT("INCAPACITATED"));

    AM2PresentationCue* Trace = World->SpawnActor<AM2PresentationCue>();
    if (!TestNotNull(TEXT("Spawn D3 direct trace cue"), Trace))
    {
        return false;
    }
    Trace->InitializeCue(FGuid(0xD3000201u, 0xD3000202u, 0xD3000203u, 0xD3000204u),
        EM2PresentationCueKind::DirectTrace, FVector(0.f, 0.f, 60.f), FVector(1000.f, 0.f, 60.f),
        FLinearColor::Yellow, TEXT("DIRECT TRACE"), 0.2f);
    TestTrue(TEXT("Cue disables collision"), Trace->HasInteractionVolumesDisabled());
    TestTrue(TEXT("Cue carries an explanatory label"), Trace->GetLabelText() == TEXT("DIRECT TRACE"));
    Trace->Tick(0.05f);
    TestFalse(TEXT("Bounded cue remains alive inside its lifetime"), Trace->IsExpired());
    Trace->Tick(0.2f);
    TestFalse(TEXT("Expired cue destroys itself without lingering"), IsValid(Trace));

    AM2PresentationCue* Area = World->SpawnActor<AM2PresentationCue>();
    if (!TestNotNull(TEXT("Spawn D3 area projectile cue"), Area))
    {
        return false;
    }
    Area->InitializeCue(FGuid(0xD3000301u, 0xD3000302u, 0xD3000303u, 0xD3000304u),
        EM2PresentationCueKind::AreaProjectile, FVector::ZeroVector, FVector(500.f, 0.f, 60.f),
        FLinearColor::Red, TEXT("AREA PROJECTILE"), 0.5f);
    const FVector InitialAreaLocation = Area->GetActorLocation();
    Area->Tick(0.25f);
    TestFalse(TEXT("Area projectile animates between canonical endpoints"),
        Area->GetActorLocation().Equals(InitialAreaLocation, 1.f));
    TestTrue(TEXT("Animated area projectile remains collision free"), Area->HasInteractionVolumesDisabled());
    return true;
}

#endif
