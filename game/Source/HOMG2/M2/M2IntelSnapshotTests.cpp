#if WITH_DEV_AUTOMATION_TESTS

#include "M1/FieldMatchSession.h"
#include "Tests/AutomationCommon.h"
#include "UObject/StrongObjectPtr.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2IntelSnapshotTest,
    "HOMG2.M2.IntelSnapshot.OnlyKnownObserverContacts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2IntelSnapshotTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create M2 intel snapshot test world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }
    UWorld* World = Wrapper.GetTestWorld();
    TStrongObjectPtr<UFieldMatchSession> Session(NewObject<UFieldMatchSession>(World));
    Session->InitializeFixture(true);
    if (!TestEqual(TEXT("M2 starts with no fixed sample contact"), Session->GetSnapshot().VisibleIntel.Num(), 0) ||
        !TestTrue(TEXT("Begin M2 test world"), Wrapper.BeginPlayInTestWorld()) ||
        !TestTrue(TEXT("Start M2 single-round intel clock"),
            Session->ConfigureAndStartClock(World, 0.1f, 0.1f, 0.1f, true)) ||
        !TestTrue(TEXT("Enter M2 spectating"), Session->Ready()))
    {
        return false;
    }

    const FFieldMatchSnapshot Setup = Session->GetSnapshot();
    if (!TestTrue(TEXT("M2 fixture has Vanguard and Opposition"), Setup.Battalions.Num() == 2 &&
            !Setup.Battalions[0].Members.IsEmpty() && !Setup.Battalions[1].Members.IsEmpty()))
    {
        return false;
    }

    FFieldIntelSnapshot Visible;
    Visible.SubjectId = Setup.Battalions[1].Members[0].Id;
    Visible.Location = FVector(1250.f, 450.f, 80.f);
    Visible.Label = FText::FromString(TEXT("CONTACT O 1234"));
    TArray<FFieldIntelSnapshot> Projection{Visible};
    if (!TestTrue(TEXT("Accept a valid observer-projected opposition contact"),
            Session->SetM2VisibleIntel(Projection)))
    {
        return false;
    }

    const FFieldIntelSnapshot LastKnown = [&Visible]
    {
        FFieldIntelSnapshot Contact = Visible;
        Contact.bLastKnown = true;
        Contact.Label = FText::FromString(TEXT("LAST KNOWN O 1234"));
        return Contact;
    }();
    Projection[0] = LastKnown;
    if (!TestTrue(TEXT("Keep a stale contact only at its last known location"),
            Session->SetM2VisibleIntel(Projection)))
    {
        return false;
    }

    const FFieldIntelSnapshot BeforeRejectedData = Session->GetSnapshot().VisibleIntel[0];
    FFieldIntelSnapshot Unauthorized = Visible;
    Unauthorized.SubjectId = Setup.Battalions[0].Members[0].Id;
    TestFalse(TEXT("Reject an own-team member as enemy intel"),
        Session->SetM2VisibleIntel({Unauthorized}));
    Unauthorized.SubjectId = FGuid(0xD4810001u, 0xD4810002u, 0xD4810003u, 0xD4810004u);
    TestFalse(TEXT("Reject an unknown member id"), Session->SetM2VisibleIntel({Unauthorized}));
    TestEqual(TEXT("Rejected contacts leave the known snapshot unchanged"),
        Session->GetSnapshot().VisibleIntel[0].SubjectId, BeforeRejectedData.SubjectId);

    FFieldIntelSnapshot InvalidLocation = Visible;
    InvalidLocation.Location.X = std::numeric_limits<float>::quiet_NaN();
    TestFalse(TEXT("Reject a non-finite contact location"), Session->SetM2VisibleIntel({InvalidLocation}));
    TestFalse(TEXT("Reject duplicate contact ids"), Session->SetM2VisibleIntel({Visible, Visible}));

    for (int32 Frame = 0; Frame < 10 && Session->GetSnapshot().Phase != EFieldMatchPhase::Settlement; ++Frame)
    {
        Wrapper.TickTestWorld(0.1f);
    }
    const FFieldMatchSnapshot Settlement = Session->GetSnapshot();
    TestEqual(TEXT("M2 reaches settlement"), Settlement.Phase, EFieldMatchPhase::Settlement);
    TestEqual(TEXT("Historical intel copies only the known contact"), Settlement.HistoricalIntel.Num(), 1);
    if (Settlement.HistoricalIntel.Num() == 1)
    {
        TestEqual(TEXT("Settlement preserves the authorized enemy id"),
            Settlement.HistoricalIntel[0].SubjectId, Visible.SubjectId);
        TestEqual(TEXT("Settlement preserves the last known location"),
            Settlement.HistoricalIntel[0].Location, Visible.Location);
        TestTrue(TEXT("Settlement marks the contact as last known"), Settlement.HistoricalIntel[0].bLastKnown);
    }
    TestFalse(TEXT("M2 intel cannot be rewritten after settlement"), Session->SetM2VisibleIntel(Projection));
    Session->StopClock();
    return true;
}

#endif
