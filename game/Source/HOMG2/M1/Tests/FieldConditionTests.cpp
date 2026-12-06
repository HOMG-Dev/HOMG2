#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/AutomationCommon.h"
#include "M1/FieldMatchSession.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFieldConditionTest, "HOMG2.M1.ConditionSnapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFieldConditionTest::RunTest(const FString&)
{
	FTestWorldWrapper TestWorld;
	if (!TestTrue(TEXT("Create world"), TestWorld.CreateTestWorld(EWorldType::Game))) return false;
	UFieldMatchSession* Session = NewObject<UFieldMatchSession>(TestWorld.GetTestWorld());
	Session->InitializeFixture();
	TestTrue(TEXT("Test wound updates shared snapshot"), Session->SetTestWound());
	const FFieldMatchSnapshot Snapshot = Session->GetSnapshot();
	TestEqual(TEXT("Battalion exposes condition state"), Snapshot.Battalions[0].Condition, EFieldUnitCondition::Critical);
	TestEqual(TEXT("Member exposes condition state"), Snapshot.Battalions[0].Members[0].Condition, EFieldUnitCondition::Critical);

	TArray<FFieldMemberConditionUpdate> ConditionUpdates;
	FFieldMemberConditionUpdate& IncapacitatedUpdate = ConditionUpdates.AddDefaulted_GetRef();
	IncapacitatedUpdate.MemberId = Snapshot.Battalions[0].Members[0].Id;
	IncapacitatedUpdate.Condition = EFieldUnitCondition::Incapacitated;
	TestTrue(TEXT("Authoritative condition-only update is accepted"),
		Session->ApplyAuthoritativeMemberConditions(ConditionUpdates));
	const FFieldMatchSnapshot Authoritative = Session->GetSnapshot();
	TestEqual(TEXT("Authoritative member snapshot exposes Incapacitated"),
		Authoritative.Battalions[0].Members[0].Condition, EFieldUnitCondition::Incapacitated);
	TestEqual(TEXT("Aggregate battalion snapshot uses worst condition"),
		Authoritative.Battalions[0].Condition, EFieldUnitCondition::Incapacitated);

	TestTrue(TEXT("UI maps Wounded without numbers"),
		FieldUnitConditionDisplayName(EFieldUnitCondition::Wounded).ToString() == TEXT("Wounded"));
	TestTrue(TEXT("UI maps Critical without numbers"),
		FieldUnitConditionDisplayName(EFieldUnitCondition::Critical).ToString() == TEXT("Critical"));
	TestTrue(TEXT("UI maps Incapacitated without numbers"),
		FieldUnitConditionDisplayName(EFieldUnitCondition::Incapacitated).ToString() == TEXT("Incapacitated"));
	TestNull(TEXT("Field member snapshot exposes no CurrentHealth"),
		FFieldMemberSnapshot::StaticStruct()->FindPropertyByName(FName(TEXT("CurrentHealth"))));
	TestNull(TEXT("Field member snapshot exposes no MaximumHealth"),
		FFieldMemberSnapshot::StaticStruct()->FindPropertyByName(FName(TEXT("MaximumHealth"))));
	TestNull(TEXT("Field member snapshot exposes no CurrentOrganization"),
		FFieldMemberSnapshot::StaticStruct()->FindPropertyByName(FName(TEXT("CurrentOrganization"))));
	TestNull(TEXT("Field member snapshot exposes no MaximumOrganization"),
		FFieldMemberSnapshot::StaticStruct()->FindPropertyByName(FName(TEXT("MaximumOrganization"))));
	TestTrue(TEXT("Revoke details authorization"), Session->SetTestDetailsAuthorization(false));
	TestFalse(TEXT("Details are no longer authorized"), Session->GetSnapshot().bDetailsAuthorized);
	return true;
}
#endif
