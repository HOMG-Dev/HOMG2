#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Simulation/UnitModel.h"
#include "GameFramework/WorldSettings.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2UnitMarker.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2DefaultForcesTest, "HOMG2.M2.DefaultForces",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2DefaultForcesTest::RunTest(const FString&)
{
    auto BeginM2World = [this](FTestWorldWrapper& Wrapper, UWorld*& OutWorld) -> bool
    {
        UWorld* World = Wrapper.GetTestWorld();
        if (!TestNotNull(TEXT("M2 test world"), World))
        {
            return false;
        }

        FURL Url;
        Url.AddOption(TEXT("M2SingleRound"));
        World->SetGameMode(Url);
        if (!TestNotNull(TEXT("M2 GameMode created from URL options"), World->GetAuthGameMode<AFieldGameMode>()))
        {
            return false;
        }

        World->InitializeActorsForPlay(Url);
        World->BeginPlay();
        if (!TestTrue(TEXT("M2 test world began play"), World->HasBegunPlay()))
        {
            return false;
        }

        OutWorld = World;
        return true;
    };

    FTestWorldWrapper FirstWorld;
    if (!TestTrue(TEXT("Create first M2 world"), FirstWorld.CreateTestWorld(EWorldType::Game))) return false;
    UWorld* FirstGameWorld = FirstWorld.GetTestWorld();
    FirstGameWorld->GetWorldSettings()->DefaultGameMode = AFieldGameMode::StaticClass();

    UUnitModel* FirstModel = FirstGameWorld->GetSubsystem<UUnitModel>();
    if (!TestNotNull(TEXT("Unit model exists before M2 match startup"), FirstModel)) return false;
    FUnitSpawnDefinition Sentinel;
    Sentinel.MemberId = FGuid::NewGuid();
    Sentinel.BattalionId = FGuid::NewGuid();
    Sentinel.Team = EUnitTeam::Vanguard;
    Sentinel.Location = FVector(0.f, 0.f, -400.f);
    Sentinel.MaximumHealth = 55.f;
    Sentinel.Equipment.Kind = EUnitEquipmentKind::DirectFire;
    Sentinel.Equipment.Damage = 7.f;
    Sentinel.Equipment.Range = 300.f;
    Sentinel.Equipment.Radius = 0.f;
    const FGuid SentinelId = FirstModel->CreateUnit(Sentinel);
    if (!TestTrue(TEXT("Create a pre-existing non-M2 framework entity"), SentinelId.IsValid()))
    {
        return false;
    }

    if (!BeginM2World(FirstWorld, FirstGameWorld)) return false;
    AFieldGameMode* FirstGameMode = FirstGameWorld->GetAuthGameMode<AFieldGameMode>();
    UFieldMatchSession* FirstSession = FirstGameMode ? FirstGameMode->GetMatchSession() : nullptr;
    UM2FixedStepSimulation* FirstSimulation = FirstGameMode ? FirstGameMode->GetM2FixedStepSimulation() : nullptr;
    if (!TestNotNull(TEXT("First M2 GameMode"), FirstGameMode) ||
        !TestNotNull(TEXT("First M2 session"), FirstSession) ||
        !TestNotNull(TEXT("First M2 fixed-step simulation"), FirstSimulation) ||
        !TestTrue(TEXT("M2 mode is active"), FirstGameMode->IsSingleRoundMode()) ||
        !TestTrue(TEXT("Session uses the one-round lifecycle"), FirstSession->IsSingleRound()) ||
        !TestFalse(TEXT("Deployment phase keeps fixed-step simulation stopped"), FirstSimulation->IsRunning()) ||
        !TestEqual(TEXT("Unstarted simulation has zero render alpha"), FirstSimulation->GetRenderAlpha(), 0.f) ||
        !TestEqual(TEXT("New simulation has no terminal reason"), FirstSimulation->GetEndReason(), EM2SimulationEndReason::None))
    {
        return false;
    }
    FirstSession->StopClock();
    TestTrue(TEXT("Keep first match phase clock outside the accelerated test window"),
        FirstSession->ConfigureAndStartClock(FirstGameWorld, 50.f, 60.f, 10.f, true));

    const FFieldMatchSnapshot FirstSnapshot = FirstSession->GetSnapshot();
    TestTrue(TEXT("Deployment projects live Mass control rather than fixture lines"),
        !FirstSnapshot.bSampleMap && FirstSnapshot.Frontline.IsEmpty() && !FirstSnapshot.OwnFrontEdges.IsEmpty());
    TestEqual(TEXT("M2 begins in Deployment"), FirstSnapshot.Phase, EFieldMatchPhase::Deployment);
    if (!TestEqual(TEXT("M2 has two battalions"), FirstSnapshot.Battalions.Num(), 2) ||
        !TestEqual(TEXT("Vanguard has six members"), FirstSnapshot.Battalions[0].Members.Num(), 6) ||
        !TestEqual(TEXT("Opposition has six members"), FirstSnapshot.Battalions[1].Members.Num(), 6) ||
        !TestEqual(TEXT("GameMode owns twelve M2 member GUIDs"), FirstGameMode->GetM2MemberIds().Num(), 12) ||
        !TestEqual(TEXT("World contains twelve M2 entities plus the unrelated sentinel"), FirstModel->GetUnitCount(), 13) ||
        !TestTrue(TEXT("The unrelated entity survives M2 initialization"), FirstModel->HasUnit(SentinelId)))
    {
        return false;
    }

    int32 UnitMarkerActors = 0;
    for (TActorIterator<AM2UnitMarker> It(FirstGameWorld); It; ++It)
    {
        ++UnitMarkerActors;
    }
    if (!TestEqual(TEXT("Scene has twelve movable unit cylinders"), UnitMarkerActors, 12) ||
        !TestEqual(TEXT("GameMode tracks twelve unit markers"), FirstGameMode->GetM2UnitMarkers().Num(), 12))
    {
        return false;
    }

    TArray<FGuid> FirstMemberIds;
    TArray<FVector> FirstPositions;
    TMap<FGuid, const AM2UnitMarker*> MarkersByMember;
    for (const TObjectPtr<AM2UnitMarker>& MarkerPtr : FirstGameMode->GetM2UnitMarkers())
    {
        const AM2UnitMarker* Marker = MarkerPtr.Get();
        if (!TestNotNull(TEXT("M2 unit marker"), Marker) ||
            !TestTrue(TEXT("M2 unit marker owns a visible movable root"), Marker->GetRootComponent() &&
                Marker->GetRootComponent()->Mobility == EComponentMobility::Movable) ||
            !TestFalse(TEXT("Unit marker member IDs are unique"), MarkersByMember.Contains(Marker->GetMemberId())))
        {
            return false;
        }
        MarkersByMember.Add(Marker->GetMemberId(), Marker);
    }

    for (int32 SideIndex = 0; SideIndex < FirstSnapshot.Battalions.Num(); ++SideIndex)
    {
        const EUnitTeam ExpectedTeam = SideIndex == 0 ? EUnitTeam::Vanguard : EUnitTeam::Opposition;
        const FUnitEquipmentProfile& ExpectedEquipment = SideIndex == 0
            ? FirstGameMode->GetM2DefaultForceConfiguration().VanguardEquipment
            : FirstGameMode->GetM2DefaultForceConfiguration().OppositionEquipment;
        const FFieldBattalionSnapshot& Battalion = FirstSnapshot.Battalions[SideIndex];
        for (const FFieldMemberSnapshot& Member : Battalion.Members)
        {
            FUnitSimulationSnapshot Unit;
            if (!TestTrue(TEXT("Every session member has one Mass entity"), FirstModel->ReadSimulationUnit(Member.Id, Unit)))
            {
                return false;
            }
            TestEqual(TEXT("Mass member GUID matches the session"), Unit.MemberId, Member.Id);
            TestEqual(TEXT("Mass battalion GUID matches the session"), Unit.BattalionId, Battalion.Id);
            TestEqual(TEXT("Mass faction matches the owning battalion"), Unit.Team, ExpectedTeam);
            TestEqual(TEXT("Mass health uses the editable default"), Unit.MaximumHealth, FirstGameMode->GetM2DefaultForceConfiguration().MaximumHealth);
            TestEqual(TEXT("Mass equipment matches the side default"), Unit.Equipment.Kind, ExpectedEquipment.Kind);
            TestEqual(TEXT("Mass damage matches the side default"), Unit.Equipment.Damage, ExpectedEquipment.Damage);
            TestEqual(TEXT("Mass range matches the side default"), Unit.Equipment.Range, ExpectedEquipment.Range);
            TestEqual(TEXT("Mass radius matches the side default"), Unit.Equipment.Radius, ExpectedEquipment.Radius);
            TestEqual(TEXT("Mass hit probability matches the side default"),
                Unit.Equipment.HitProbability, ExpectedEquipment.HitProbability);
            TestEqual(TEXT("Mass area dispersion matches the side default"),
                Unit.Equipment.DispersionRadius, ExpectedEquipment.DispersionRadius);

            const AM2UnitMarker* Marker = MarkersByMember.FindRef(Member.Id);
            if (!TestNotNull(TEXT("Each Mass entity has one scene marker"), Marker))
            {
                return false;
            }
            TestEqual(TEXT("Marker exposes the member's faction"), Marker->GetTeam(), ExpectedTeam);
            TestEqual(TEXT("Marker exposes the member's battalion"), Marker->GetBattalionId(), Battalion.Id);
            TestEqual(TEXT("Marker starts at the Mass-owned position"), Marker->GetActorLocation(), Unit.Location);

            for (const FVector& ExistingPosition : FirstPositions)
            {
                TestFalse(TEXT("Formation positions are unique"), ExistingPosition.Equals(Unit.Location, 1.f));
            }
            FirstPositions.Add(Unit.Location);
            FirstMemberIds.Add(Member.Id);
        }
    }
    if (!TestEqual(TEXT("Every scene marker maps to a session member"), MarkersByMember.Num(), 12) ||
        !TestEqual(TEXT("GameMode-owned IDs cover the complete session"), FirstGameMode->GetM2MemberIds().Num(), FirstMemberIds.Num()))
    {
        return false;
    }
    for (const FGuid& MemberId : FirstMemberIds)
    {
        TestTrue(TEXT("GameMode tracks every session member it created"), FirstGameMode->GetM2MemberIds().Contains(MemberId));
    }
    TestNotEqual(TEXT("The two default equipment profiles expose different damage"),
        FirstGameMode->GetM2DefaultForceConfiguration().VanguardEquipment.Damage,
        FirstGameMode->GetM2DefaultForceConfiguration().OppositionEquipment.Damage);
    TestEqual(TEXT("Vanguard default uses direct fire"),
        FirstGameMode->GetM2DefaultForceConfiguration().VanguardEquipment.Kind, EUnitEquipmentKind::DirectFire);
    TestEqual(TEXT("Opposition default uses area effect"),
        FirstGameMode->GetM2DefaultForceConfiguration().OppositionEquipment.Kind, EUnitEquipmentKind::AreaEffect);

    const FGuid MovedMemberId = FirstSnapshot.Battalions[0].Members[0].Id;
    FUnitSimulationSnapshot BeforeMove;
    TestTrue(TEXT("Read before moving"), FirstModel->ReadSimulationUnit(MovedMemberId, BeforeMove));
    const FVector MovedLocation = BeforeMove.Location + FVector(125.f, -40.f, 0.f);
    TestTrue(TEXT("Move a Mass entity"), FirstModel->SetUnitLocation(MovedMemberId, MovedLocation));
    FUnitSimulationSnapshot AfterMove;
    TestTrue(TEXT("Read after moving"), FirstModel->ReadSimulationUnit(MovedMemberId, AfterMove));
    TestEqual(TEXT("Mass stores the moved position"), AfterMove.Location, MovedLocation);
    const AM2UnitMarker* MovedMarker = MarkersByMember.FindRef(MovedMemberId);
    if (!TestNotNull(TEXT("Moved marker"), MovedMarker)) return false;
    TestEqual(TEXT("Scene marker follows the Mass-owned position"), MovedMarker->GetActorLocation(), MovedLocation);

    FUnitEquipmentProfile Replacement;
    Replacement.Kind = EUnitEquipmentKind::AreaEffect;
    Replacement.Damage = 77.f;
    Replacement.Range = 2100.f;
    Replacement.Radius = 425.f;
    TestTrue(TEXT("Replace an entity's default equipment"), FirstModel->SetUnitEquipment(MovedMemberId, Replacement));
    FUnitSimulationSnapshot Reequipped;
    TestTrue(TEXT("Read replaced equipment"), FirstModel->ReadSimulationUnit(MovedMemberId, Reequipped));
    TestEqual(TEXT("Replacement equipment kind reaches Mass"), Reequipped.Equipment.Kind, EUnitEquipmentKind::AreaEffect);
    TestEqual(TEXT("Replacement damage reaches Mass"), Reequipped.Equipment.Damage, Replacement.Damage);
    TestEqual(TEXT("Replacement range reaches Mass"), Reequipped.Equipment.Range, Replacement.Range);
    TestEqual(TEXT("Replacement radius reaches Mass"), Reequipped.Equipment.Radius, Replacement.Radius);
    TestEqual(TEXT("Replacement hit probability reaches Mass"),
        Reequipped.Equipment.HitProbability, Replacement.HitProbability);
    TestEqual(TEXT("Replacement dispersion radius reaches Mass"),
        Reequipped.Equipment.DispersionRadius, Replacement.DispersionRadius);
    TestNotEqual(TEXT("Replacement changes simulation-visible attributes"), Reequipped.Equipment.Damage, BeforeMove.Equipment.Damage);

    FUnitSpawnDefinition Duplicate;
    Duplicate.MemberId = MovedMemberId;
    Duplicate.BattalionId = BeforeMove.BattalionId;
    Duplicate.Team = BeforeMove.Team;
    Duplicate.Location = BeforeMove.Location;
    Duplicate.MaximumHealth = BeforeMove.MaximumHealth;
    Duplicate.Equipment = BeforeMove.Equipment;
    TestFalse(TEXT("Duplicate member GUID creation is rejected"), FirstModel->CreateUnit(Duplicate).IsValid());
    TestEqual(TEXT("Rejected duplicate leaves the full world count unchanged"), FirstModel->GetUnitCount(), 13);

    TestTrue(TEXT("Deployment can enter Spectating"), FirstSession->Ready());
    TestEqual(TEXT("Fixed-step simulation starts on Spectating entry"), FirstSession->GetSnapshot().Phase, EFieldMatchPhase::Spectating);
    TestTrue(TEXT("Spectating starts fixed-step simulation"), FirstSimulation->IsRunning());
    TestEqual(TEXT("Spectating simulation owns all M2 members"), FirstSimulation->GetParticipantIds().Num(), 12);
    FirstSimulation->SetTestAutomaticTickEnabled(false);

    FUnitSimulationSnapshot HoldBefore;
    FUnitSimulationSnapshot HoldAfter;
    TestTrue(TEXT("Read hold-policy state before step"), FirstModel->ReadSimulationUnit(MovedMemberId, HoldBefore));
    FirstSimulation->AdvanceRenderTime(0.05);
    TestTrue(TEXT("Read hold-policy state after step"), FirstModel->ReadSimulationUnit(MovedMemberId, HoldAfter));
    TestTrue(TEXT("Production has no tactical policy and holds position"), HoldBefore.Location.Equals(HoldAfter.Location, 1e-5));
    if (!TestTrue(TEXT("Spectating emits diagnostics"), FirstSimulation->GetDiagnostics().Num() > 0))
    {
        return false;
    }
    const FM2FixedStepDiagnostic& HoldDiagnostic = FirstSimulation->GetDiagnostics().Last();
    TestTrue(TEXT("Every default intent is an explicit hold/no-policy intent"),
        HoldDiagnostic.Intents.Num() == 12 && HoldDiagnostic.Intents.ContainsByPredicate(
            [](const FM2UnitDecisionIntent& Intent)
            {
                return Intent.Kind != EM2DecisionKind::Hold || Intent.Reason != TEXT("m2_no_policy_hold");
            }) == false);

    const int32 FrozenStepCount = FirstSimulation->GetStepIndex();
    const uint64 FrozenTerminal = FirstSimulation->GetTerminalStateChecksum();
    TestTrue(TEXT("Settlement phase can be entered"), FirstSession->SetTestMatchPhase(EFieldMatchPhase::Settlement));
    TestFalse(TEXT("Settlement immediately freezes fixed-step simulation"), FirstSimulation->IsRunning());
    TestEqual(TEXT("Settlement freeze records the lifecycle reason"), FirstSimulation->GetEndReason(),
        EM2SimulationEndReason::MatchSettlementPhase);
    TestTrue(TEXT("Settlement freeze retains terminal checksum"),
        FirstSimulation->GetTerminalStateChecksum() == FrozenTerminal);
    TestTrue(TEXT("Settlement freeze retains replay diagnostics"), FirstSimulation->GetDiagnostics().Num() > 0);
    FirstSimulation->AdvanceRenderTime(0.5);
    TestEqual(TEXT("Frozen simulation ignores later render time"), FirstSimulation->GetStepIndex(), FrozenStepCount);
    TestTrue(TEXT("Frozen terminal checksum remains readable after extra render time"),
        FirstSimulation->GetTerminalStateChecksum() == FrozenTerminal);

    const TArray<FGuid> OwnedMemberIds = FirstGameMode->GetM2MemberIds();
    FirstGameMode->EndPlay(EEndPlayReason::Quit);
    TestFalse(TEXT("M2 GameMode EndPlay keeps fixed-step simulation stopped"), FirstSimulation->IsRunning());
    TestEqual(TEXT("EndPlay preserves the earlier Settlement freeze reason"), FirstSimulation->GetEndReason(),
        EM2SimulationEndReason::MatchSettlementPhase);
    for (const FGuid& MemberId : OwnedMemberIds)
    {
        TestFalse(TEXT("GameMode EndPlay removes each M2-owned entity"), FirstModel->HasUnit(MemberId));
    }
    TestTrue(TEXT("GameMode EndPlay preserves unrelated UnitModel entities"), FirstModel->HasUnit(SentinelId));
    TestEqual(TEXT("Only the unrelated sentinel remains after M2 cleanup"), FirstModel->GetUnitCount(), 1);
    TestTrue(TEXT("GameMode clears its owned member IDs after cleanup"), FirstGameMode->GetM2MemberIds().IsEmpty());
    TestTrue(TEXT("GameMode clears its marker ownership after cleanup"), FirstGameMode->GetM2UnitMarkers().IsEmpty());

    if (!TestTrue(TEXT("Tear down first M2 world"), FirstWorld.DestroyTestWorld(false))) return false;

    FTestWorldWrapper RestartedWorld;
    if (!TestTrue(TEXT("Create restarted M2 world"), RestartedWorld.CreateTestWorld(EWorldType::Game))) return false;
    UWorld* RestartedGameWorld = RestartedWorld.GetTestWorld();
    RestartedGameWorld->GetWorldSettings()->DefaultGameMode = AFieldGameMode::StaticClass();
    if (!BeginM2World(RestartedWorld, RestartedGameWorld)) return false;

    AFieldGameMode* RestartedGameMode = RestartedGameWorld->GetAuthGameMode<AFieldGameMode>();
    UUnitModel* RestartedModel = RestartedGameMode ? RestartedGameMode->GetUnitModel() : nullptr;
    UFieldMatchSession* RestartedSession = RestartedGameMode ? RestartedGameMode->GetMatchSession() : nullptr;
    UM2FixedStepSimulation* RestartedSimulation = RestartedGameMode ? RestartedGameMode->GetM2FixedStepSimulation() : nullptr;
    if (!TestNotNull(TEXT("Restarted M2 GameMode"), RestartedGameMode) ||
        !TestNotNull(TEXT("Restarted M2 session"), RestartedSession) ||
        !TestNotNull(TEXT("Restarted M2 unit model"), RestartedModel) ||
        !TestNotNull(TEXT("Restarted M2 fixed-step simulation"), RestartedSimulation) ||
        !TestFalse(TEXT("Restart starts stopped in Deployment"), RestartedSimulation->IsRunning()) ||
        !TestEqual(TEXT("Restart recreates twelve Mass entities"), RestartedModel->GetUnitCount(), 12) ||
        !TestEqual(TEXT("Restart recreates twelve unit markers"), RestartedGameMode->GetM2UnitMarkers().Num(), 12) ||
        !TestEqual(TEXT("Restart recreates twelve tracked member IDs"), RestartedGameMode->GetM2MemberIds().Num(), 12))
    {
        return false;
    }
    RestartedSession->StopClock();
    TestTrue(TEXT("Keep restarted match clock outside the accelerated test window"),
        RestartedSession->ConfigureAndStartClock(RestartedGameWorld, 50.f, 60.f, 10.f, true));
    FUnitSimulationSnapshot StaleUnit;
    TestFalse(TEXT("Previous match member GUID is removed from the restarted Mass world"),
        RestartedModel->ReadSimulationUnit(MovedMemberId, StaleUnit));
    int32 RestartedUnitMarkers = 0;
    for (TActorIterator<AM2UnitMarker> It(RestartedGameWorld); It; ++It)
    {
        ++RestartedUnitMarkers;
    }
    TestEqual(TEXT("Restart does not duplicate unit-marker actors"), RestartedUnitMarkers, 12);
    TestTrue(TEXT("Restarted Deployment can enter Spectating"), RestartedSession->Ready());
    TestTrue(TEXT("Restarted Spectating starts a fresh fixed-step simulation"), RestartedSimulation->IsRunning());
    RestartedSimulation->SetTestAutomaticTickEnabled(false);
    TestEqual(TEXT("Restarted simulation uses a fresh run"),
        RestartedSimulation->GetEndReason(), EM2SimulationEndReason::None);
    return true;
}

#endif
