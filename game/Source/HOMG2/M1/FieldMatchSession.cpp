#include "M1/FieldMatchSession.h"
#include "Engine/World.h"
#include "M1/FieldTransport.h"

namespace
{
uint32 DeterministicReplayFixtureGeneration = 0;

int32 ConditionSeverity(const EFieldUnitCondition Condition)
{
	switch (Condition)
	{
	case EFieldUnitCondition::Incapacitated: return 3;
	case EFieldUnitCondition::Critical: return 2;
	case EFieldUnitCondition::Wounded: return 1;
	default: return 0;
	}
}


void AssignStableReplayIds(FFieldMatchSnapshot& Snapshot, const uint32 GenerationSalt)
{
    uint32 NextStableId = 0xB2001000u + GenerationSalt * 0x100u;
    for (FFieldBattalionSnapshot& Battalion : Snapshot.Battalions)
    {
        Battalion.Id = FGuid(NextStableId++, 0xB2002000u, 0xB2002001u, 0xB2002002u);
        for (FFieldMemberSnapshot& Member : Battalion.Members)
        {
            Member.Id = FGuid(NextStableId++, 0xB2003000u, 0xB2003001u, 0xB2003002u);
        }
        for (FFieldMemberSnapshot& Member : Battalion.EnRouteMembers)
        {
            Member.Id = FGuid(NextStableId++, 0xB2004000u, 0xB2004001u, 0xB2004002u);
        }
    }
    for (FFieldMemberSnapshot& Member : Snapshot.AvailableMembers)
    {
        Member.Id = FGuid(NextStableId++, 0xB2005000u, 0xB2005001u, 0xB2005002u);
    }

}


}

FText FieldUnitConditionDisplayName(const EFieldUnitCondition Condition)
{
	switch (Condition)
	{
	case EFieldUnitCondition::Incapacitated:
		return NSLOCTEXT("FieldMatch", "ConditionIncapacitated", "Incapacitated");
	case EFieldUnitCondition::Critical:
		return NSLOCTEXT("FieldMatch", "ConditionCritical", "Critical");
	case EFieldUnitCondition::Wounded:
		return NSLOCTEXT("FieldMatch", "ConditionWounded", "Wounded");
	default:
		return NSLOCTEXT("FieldMatch", "ConditionHealthy", "Healthy");
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void UFieldMatchSession::ResetFixtureForTest(const bool bIncludeOpposingBattalion,
    TOptional<uint32> ReplayGeneration)
{
	StopClock();
	ClearTransports();
	State = FFieldMatchSnapshot{};
	bSingleRoundMode = false;
	InitializeFixture(bIncludeOpposingBattalion);

	// A fixed identity set makes isolated replays independent of prior PIE sessions.
	AssignStableReplayIds(State, ReplayGeneration.IsSet() ? ReplayGeneration.GetValue() :
        ++DeterministicReplayFixtureGeneration);
	Changed.Broadcast();
}
#endif

void UFieldMatchSession::InitializeFixture(const bool bIncludeOpposingBattalion)
{
	if (State.SessionId.IsValid())
	{
		return;
	}
	State = FFieldMatchSnapshot{};
	State.SessionId = FGuid::NewGuid();
	Economy = {};
	if (!bIncludeOpposingBattalion && Economy.Load(State.SessionId.A))
	{
		State.Gold = Economy.StartingGold;
		State.RefreshCost = Economy.RefreshCost;
		Economy.Deal(State);
	}
	else if (!bIncludeOpposingBattalion)
	{
		Economy = {};
		UE_LOG(LogTemp, Error, TEXT("Invalid HOMG2.Economy configuration; economy disabled"));
	}
	auto CreateBattalion = [](const FText& Name, const FVector& Location, const int32 MemberCount)
	{
		FFieldBattalionSnapshot Battalion;
		Battalion.Id = FGuid::NewGuid();
		Battalion.Name = Name;
		Battalion.Location = Location;
		for (int32 Index = 0; Index < MemberCount; ++Index)
		{
			FFieldMemberSnapshot Member;
			Member.Id = FGuid::NewGuid();
			Battalion.Members.Add(Member);
		}
		return Battalion;
	};

	FFieldBattalionSnapshot Battalion = CreateBattalion(
		NSLOCTEXT("FieldMatch", "Vanguard", "Vanguard"), FVector(-2800.0f, 0.0f, 0.0f), bIncludeOpposingBattalion ? 6 : 3);
	if (!bIncludeOpposingBattalion)
	{
		FFieldMemberSnapshot Courier;
		Courier.Id = FGuid::NewGuid();
		Battalion.EnRouteMembers.Add(Courier);
		for (int32 Index = 0; Index < 6; ++Index)
		{
			FFieldMemberSnapshot Member;
			Member.Id = FGuid::NewGuid();
			State.AvailableMembers.Add(Member);
		}
	}
	if (!Economy.BattalionCosts.IsEmpty()) Battalion.UpgradeCost = Economy.BattalionCosts[0];
	State.Battalions.Add(Battalion);
	if (bIncludeOpposingBattalion)
	{
		State.Battalions.Add(CreateBattalion(
			NSLOCTEXT("FieldMatch", "Opposition", "Opposition"), FVector(2800.0f, 0.0f, 0.0f), 6));
		bSingleRoundMode = true;
	}
	FFieldEquipmentSnapshot Equipment;
	Equipment.Id = FGuid::NewGuid();
	Equipment.Kind = TEXT("TestEquipment");
	Equipment.Specialization = TEXT("General");
	State.Inventory.Add(Equipment);
	if (!Economy.EquipmentCosts.IsEmpty()) State.Inventory.Last().UpgradeCost = Economy.EquipmentCosts[0];
	if (!bIncludeOpposingBattalion)
	{
		// Preserve the legacy M1 fixture contact. M2 single-round intel starts empty and
		// must be populated from observer-authorized simulation data.
		State.VisibleIntel.Add({FVector(900.0f, 450.0f, 30.0f), NSLOCTEXT("FieldMatch", "Contact", "Contact")});
	}
	State.HistoricalIntel.Reset();
	Control = {};
	State.bSampleMap = !bIncludeOpposingBattalion;
	if (State.bSampleMap)
	{
		for (int32 I = 0; I < FFieldControlGrid::Rows * FFieldControlGrid::Columns; ++I)
			Control.Scores[I] = I % FFieldControlGrid::Columns < FFieldControlGrid::Columns / 2 ? FIntPoint(3,0) : FIntPoint(0,3);
	}
	if (State.bSampleMap) State.Frontline = {
		FVector(-4200.0f, -850.0f, 35.0f), FVector(-1800.0f, -250.0f, 35.0f),
		FVector(400.0f, -500.0f, 35.0f), FVector(2900.0f, 250.0f, 35.0f)
	};
	if (bIncludeOpposingBattalion)
	{
		AssignStableReplayIds(State, ++DeterministicReplayFixtureGeneration);
	}
}

bool UFieldMatchSession::SetTestWound()
{
	if (State.Battalions.IsEmpty() || State.Battalions[0].Members.IsEmpty())
	{
		return false;
	}
	State.Battalions[0].Condition = EFieldUnitCondition::Critical;
	State.Battalions[0].Members[0].Condition = EFieldUnitCondition::Critical;
	Changed.Broadcast();
	return true;
}

bool UFieldMatchSession::ApplyAuthoritativeMemberConditions(
	const TConstArrayView<FFieldMemberConditionUpdate> Updates)
{
	TSet<FGuid> SeenIds;
	for (const FFieldMemberConditionUpdate& Update : Updates)
	{
		if (!Update.MemberId.IsValid() || SeenIds.Contains(Update.MemberId) ||
			static_cast<uint8>(Update.Condition) > 3)
		{
			return false;
		}
		SeenIds.Add(Update.MemberId);

		bool bFound = false;
		for (const FFieldBattalionSnapshot& Battalion : State.Battalions)
		{
			bFound = bFound || Battalion.Members.ContainsByPredicate(
				[&Update](const FFieldMemberSnapshot& Member) { return Member.Id == Update.MemberId; });
			bFound = bFound || Battalion.EnRouteMembers.ContainsByPredicate(
				[&Update](const FFieldMemberSnapshot& Member) { return Member.Id == Update.MemberId; });
		}
		if (!bFound) return false;
	}

	bool bChanged = false;
	for (const FFieldMemberConditionUpdate& Update : Updates)
	{
		for (FFieldBattalionSnapshot& Battalion : State.Battalions)
		{
			auto Apply = [&Update, &bChanged](FFieldMemberSnapshot& Member)
			{
				if (Member.Id == Update.MemberId && Member.Condition != Update.Condition)
				{
					Member.Condition = Update.Condition;
					bChanged = true;
				}
			};
			for (FFieldMemberSnapshot& Member : Battalion.Members) Apply(Member);
			for (FFieldMemberSnapshot& Member : Battalion.EnRouteMembers) Apply(Member);

			EFieldUnitCondition Aggregate = EFieldUnitCondition::Healthy;
			for (const FFieldMemberSnapshot& Member : Battalion.Members)
			{
				if (ConditionSeverity(Member.Condition) > ConditionSeverity(Aggregate)) Aggregate = Member.Condition;
			}
			if (Battalion.Condition != Aggregate)
			{
				Battalion.Condition = Aggregate;
				bChanged = true;
			}
		}
	}
	if (bChanged) Changed.Broadcast();
	return true;
}

bool UFieldMatchSession::SetM2VisibleIntel(const TArray<FFieldIntelSnapshot>& InIntel)
{
	if (!bSingleRoundMode || State.Phase != EFieldMatchPhase::Spectating || State.Battalions.Num() < 2)
	{
		return false;
	}

	TArray<FFieldIntelSnapshot> SortedIntel = InIntel;
	SortedIntel.Sort([](const FFieldIntelSnapshot& Left, const FFieldIntelSnapshot& Right)
	{
		return Left.SubjectId.ToString(EGuidFormats::DigitsWithHyphens) < Right.SubjectId.ToString(EGuidFormats::DigitsWithHyphens);
	});

	TSet<FGuid> SeenIds;
	const FFieldBattalionSnapshot& Opposition = State.Battalions[1];
	for (const FFieldIntelSnapshot& Intel : SortedIntel)
	{
		const bool bFiniteLocation = FMath::IsFinite(Intel.Location.X) &&
			FMath::IsFinite(Intel.Location.Y) && FMath::IsFinite(Intel.Location.Z);
		const bool bKnownOppositionMember = Opposition.Members.ContainsByPredicate(
			[&Intel](const FFieldMemberSnapshot& Member) { return Member.Id == Intel.SubjectId; });
		if (!Intel.SubjectId.IsValid() || SeenIds.Contains(Intel.SubjectId) || !bFiniteLocation ||
			!bKnownOppositionMember || Intel.Label.IsEmpty())
		{
			return false;
		}
		SeenIds.Add(Intel.SubjectId);
	}

	bool bDataChanged = State.VisibleIntel.Num() != SortedIntel.Num();

	for (int32 Index = 0; !bDataChanged && Index < SortedIntel.Num(); ++Index)
	{
		const FFieldIntelSnapshot& Before = State.VisibleIntel[Index];
		const FFieldIntelSnapshot& After = SortedIntel[Index];
		if (Before.SubjectId != After.SubjectId || Before.Label.ToString() != After.Label.ToString() ||
			Before.bLastKnown != After.bLastKnown)
		{
			bDataChanged = true;
			break;
		}
		if (FVector::DistSquared(Before.Location, After.Location) > 1.f)
		{
			bDataChanged = true;
		}
	}
	if (!bDataChanged)
	{
		return false;
	}

	// The HUD reads intel during DrawHUD. Do not raise the match-state delegate
	// from a render projection, since gameplay also reacts to that delegate.
	State.VisibleIntel = MoveTemp(SortedIntel);
	return true;
}

bool UFieldMatchSession::SetTestDetailsAuthorization(const bool bAuthorized)
{
	if (State.bDetailsAuthorized == bAuthorized)
	{
		return false;
	}
	State.bDetailsAuthorized = bAuthorized;
    if (!State.bSampleMap) State.OwnFrontEdges = bAuthorized ? Control.ProjectEdges(false) : TArray<FVector>{};
	if (!bAuthorized)
	{
		State.TargetSelectionBattalionId.Invalidate();
	}
	Changed.Broadcast();
	return true;
}

FFieldCommandResult UFieldMatchSession::BeginSkillSelection(const EFieldSkillType Type)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	if (IsBattalionTargetSelectionActive())
	{
		Result.Code = EFieldCommandCode::InvalidTarget;
		Result.Reason = NSLOCTEXT("FieldMatch", "BattalionTargetSelectionActive", "请先完成或取消当前营目标选点。");
		return Result;
	}
	if (!State.bDetailsAuthorized || Type == EFieldSkillType::None || Type > EFieldSkillType::AirSupport)
	{
		Result.Code = EFieldCommandCode::InvalidTarget;
		Result.Reason = NSLOCTEXT("FieldMatch", "InvalidSkill", "技能类型无效。");
		return Result;
	}
	PendingSkill = Type;
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::CancelSkillSelection()
{
	FFieldCommandResult Result;
	if (!IsSkillSelectionActive())
	{
		Result.Code = EFieldCommandCode::NoSkillSelection;
		Result.Reason = NSLOCTEXT("FieldMatch", "NoSkillSelection", "当前没有待选技能。");
		return Result;
	}
	PendingSkill = EFieldSkillType::None;
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::CommitSkillSelection(const FVector Location)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	if (!IsSkillSelectionActive())
	{
		Result.Code = EFieldCommandCode::NoSkillSelection;
		Result.Reason = NSLOCTEXT("FieldMatch", "NoSkillSelection", "当前没有待选技能。");
		return Result;
	}
	if (!FMath::IsFinite(Location.X) || !FMath::IsFinite(Location.Y) || Location.X < -5000.0f || Location.X > 5000.0f ||
		Location.Y < -3000.0f || Location.Y > 3000.0f)
	{
		Result.Code = EFieldCommandCode::InvalidTarget;
		Result.Reason = NSLOCTEXT("FieldMatch", "InvalidSkillTarget", "技能目标超出战场范围。");
		return Result;
	}
	const bool bAir = PendingSkill == EFieldSkillType::AirSupport;
	const bool bDuplicate = State.SkillPreviews.ContainsByPredicate([&](const FFieldSkillPreview& Existing)
	{
		return !Existing.bRemoved && Existing.Type == PendingSkill && (bAir || FVector::DistSquared2D(Existing.Location, Location) < 10000.);
	});
	if (!State.bDetailsAuthorized || Location.ContainsNaN() || FMath::Abs(Location.Z) > 3000 || bDuplicate ||
		(!bAir && !CanManageSite(Location, false)))
	{
		Result.Code = EFieldCommandCode::InvalidTarget;
		Result.Reason = NSLOCTEXT("FieldMatch", "SiteDenied", "Check territory, overlap and round allowance.");
		return Result;
	}
	if (bAir)
	{
		for (auto& Existing : State.SkillPreviews)
		{
			if (Existing.Type != EFieldSkillType::AirSupport && FVector::DistSquared2D(Existing.Location, Location) <= 250. * 250.) Existing.bRemoved = true;
		}
	}
	const int32 PreviewOrdinal = State.SkillPreviews.Num();
	const uint32 RoundSalt = static_cast<uint32>(State.Round * 2654435761u);
	const uint32 LocationX = static_cast<uint32>(FMath::RoundToInt(Location.X * 10.0f));
	const uint32 LocationY = static_cast<uint32>(FMath::RoundToInt(Location.Y * 10.0f));
	const FGuid StableId(
		State.SessionId.A ^ RoundSalt ^ static_cast<uint32>(PendingSkill) ^ static_cast<uint32>(PreviewOrdinal + 1),
		State.SessionId.B ^ LocationX ^ 0xB4002001u,
		State.SessionId.C ^ LocationY ^ 0xB4002002u,
		State.SessionId.D ^ static_cast<uint32>(FMath::RoundToInt(Location.Z * 10.0f)) ^ 0xB4002003u);
	State.SkillPreviews.Add({PendingSkill, Location, StableId});
	PendingSkill = EFieldSkillType::None;
	Changed.Broadcast();
	return Result;
}

bool UFieldMatchSession::CanManageSite(const FVector& Location, bool bEast) const
{
	const int32 Cell = Control.Cell(Location);
	if (!State.bDetailsAuthorized || Cell == INDEX_NONE) return false;
	return Control.Owns(Cell, bEast);
}

bool UFieldMatchSession::DismantleSite(FGuid Id, bool bEast)
{
	if (!ValidateDeploymentCommand().Succeeded() || !Id.IsValid()) return false;
	auto* Site = State.SkillPreviews.FindByPredicate([Id](const auto& Entry){ return Entry.StableId == Id; });
	if (!Site || Site->bRemoved || Site->Type == EFieldSkillType::AirSupport || !CanManageSite(Site->Location, bEast)) return false;
	Site->bRemoved = true;
	Changed.Broadcast();
	return true;
}

EFieldBattalionOrderType UFieldMatchSession::ClassifyBattalionOrderTarget(const FVector& Location) const
{
    if (!State.bSampleMap)
    {
        const bool bEast = State.Battalions.IsValidIndex(1) && State.TargetSelectionBattalionId == State.Battalions[1].Id;
        return State.bDetailsAuthorized && Control.Owns(Control.Cell(Location), bEast) ? EFieldBattalionOrderType::Defend : EFieldBattalionOrderType::Attack;
    }
	// The fixture battalion starts west of the center line; east-side cells are the enemy test area.
	return Location.X < 0.0f ? EFieldBattalionOrderType::Defend : EFieldBattalionOrderType::Attack;
}

FFieldCommandResult UFieldMatchSession::BeginBattalionTargetSelection(const FGuid& BattalionId)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	if (IsSkillSelectionActive())
	{
		Result.Code = EFieldCommandCode::InvalidTarget;
		Result.Reason = NSLOCTEXT("FieldMatch", "SkillSelectionActive", "请先完成或取消当前技能选点。");
		return Result;
	}
	if (!State.bDetailsAuthorized || !State.Battalions.ContainsByPredicate(
		[&BattalionId](const FFieldBattalionSnapshot& Battalion) { return Battalion.Id == BattalionId; }))
	{
		Result.Code = EFieldCommandCode::InvalidBattalion;
		Result.Reason = NSLOCTEXT("FieldMatch", "TargetSelectionInvalidBattalion", "无法为该营选择目标。");
		return Result;
	}
	State.TargetSelectionBattalionId = BattalionId;
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::CancelBattalionTargetSelection()
{
	FFieldCommandResult Result;
	if (!IsBattalionTargetSelectionActive())
	{
		Result.Code = EFieldCommandCode::NoTargetSelection;
		Result.Reason = NSLOCTEXT("FieldMatch", "NoTargetSelection", "当前没有进行中的目标选点。");
		return Result;
	}
	State.TargetSelectionBattalionId.Invalidate();
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::SetBattalionOrderDraftTarget(const FVector& Location)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	if (!IsBattalionTargetSelectionActive())
	{
		Result.Code = EFieldCommandCode::NoTargetSelection;
		Result.Reason = NSLOCTEXT("FieldMatch", "NoTargetSelectionForDraft", "请先进入目标选点状态。");
		return Result;
	}
	if (!FMath::IsFinite(Location.X) || !FMath::IsFinite(Location.Y) || !FMath::IsFinite(Location.Z) ||
		Location.X < -5000.0f || Location.X > 5000.0f || Location.Y < -3000.0f || Location.Y > 3000.0f)
	{
		Result.Code = EFieldCommandCode::InvalidTarget;
		Result.Reason = NSLOCTEXT("FieldMatch", "BattalionOrderTargetOutOfBounds", "指令目标超出战场范围。");
		return Result;
	}
	const FGuid BattalionId = State.TargetSelectionBattalionId;
	if (!State.bDetailsAuthorized || !State.Battalions.ContainsByPredicate(
		[&BattalionId](const FFieldBattalionSnapshot& Battalion) { return Battalion.Id == BattalionId; }))
	{
		Result.Code = EFieldCommandCode::InvalidBattalion;
		Result.Reason = NSLOCTEXT("FieldMatch", "DraftTargetInvalidBattalion", "目标营已不可用。");
		return Result;
	}
	FFieldBattalionOrderSnapshot Draft;
	Draft.BattalionId = BattalionId;
	Draft.TargetLocation = Location;
	Draft.Type = ClassifyBattalionOrderTarget(Location);
	const FFieldBattalionOrderSnapshot* ExistingDraft = State.DraftBattalionOrders.FindByPredicate(
		[&BattalionId](const FFieldBattalionOrderSnapshot& Order) { return Order.BattalionId == BattalionId; });
	const FFieldBattalionOrderSnapshot* ExistingOrder = State.CommittedBattalionOrders.FindByPredicate(
		[&BattalionId](const FFieldBattalionOrderSnapshot& Order) { return Order.BattalionId == BattalionId; });
	Draft.Tactic = ExistingDraft ? ExistingDraft->Tactic : ExistingOrder ? ExistingOrder->Tactic : EFieldBattalionTactic::Conservative;
	const int32 ExistingIndex = State.DraftBattalionOrders.IndexOfByPredicate(
		[&BattalionId](const FFieldBattalionOrderSnapshot& Order) { return Order.BattalionId == BattalionId; });
	if (ExistingIndex == INDEX_NONE)
	{
		State.DraftBattalionOrders.Add(Draft);
	}
	else
	{
		State.DraftBattalionOrders[ExistingIndex] = Draft;
	}
	State.TargetSelectionBattalionId.Invalidate();
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::SetBattalionOrderDraftTactic(const FGuid& BattalionId,
	const EFieldBattalionTactic Tactic)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	if (Tactic != EFieldBattalionTactic::Aggressive && Tactic != EFieldBattalionTactic::Conservative)
	{
		Result.Code = EFieldCommandCode::InvalidTarget;
		Result.Reason = NSLOCTEXT("FieldMatch", "InvalidBattalionTactic", "无效的营战术。");
		return Result;
	}
	FFieldBattalionOrderSnapshot* Draft = State.DraftBattalionOrders.FindByPredicate(
		[&BattalionId](const FFieldBattalionOrderSnapshot& Order) { return Order.BattalionId == BattalionId; });
	if (!Draft)
	{
		Result.Code = EFieldCommandCode::NoTargetSelection;
		Result.Reason = NSLOCTEXT("FieldMatch", "NoBattalionOrderDraft", "请先为营选择目标。");
		return Result;
	}
	Draft->Tactic = Tactic;
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::CommitBattalionOrderDraft(const FGuid& BattalionId)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	if (State.TargetSelectionBattalionId == BattalionId)
	{
		Result.Code = EFieldCommandCode::InvalidTarget;
		Result.Reason = NSLOCTEXT("FieldMatch", "BattalionTargetSelectionActive", "请先完成目标选点。");
		return Result;
	}
	const FFieldBattalionOrderSnapshot* Draft = State.DraftBattalionOrders.FindByPredicate(
		[&BattalionId](const FFieldBattalionOrderSnapshot& Order) { return Order.BattalionId == BattalionId; });
	if (!Draft)
	{
		Result.Code = EFieldCommandCode::NoTargetSelection;
		Result.Reason = NSLOCTEXT("FieldMatch", "NoBattalionOrderDraft", "请先为营选择目标。");
		return Result;
	}
	if (!State.Battalions.ContainsByPredicate([&BattalionId](const FFieldBattalionSnapshot& Battalion)
		{ return Battalion.Id == BattalionId; }))
	{
		Result.Code = EFieldCommandCode::InvalidBattalion;
		Result.Reason = NSLOCTEXT("FieldMatch", "CommitInvalidBattalion", "目标营已不可用。");
		return Result;
	}
	const FFieldBattalionOrderSnapshot Committed = *Draft;
	const int32 ExistingIndex = State.CommittedBattalionOrders.IndexOfByPredicate(
		[&BattalionId](const FFieldBattalionOrderSnapshot& Order) { return Order.BattalionId == BattalionId; });
	if (ExistingIndex == INDEX_NONE) State.CommittedBattalionOrders.Add(Committed);
	else State.CommittedBattalionOrders[ExistingIndex] = Committed;
	State.DraftBattalionOrders.RemoveAll([&BattalionId](const FFieldBattalionOrderSnapshot& Order)
		{ return Order.BattalionId == BattalionId; });
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::AddMemberToTransit(const FGuid& BattalionId, const FGuid& MemberId)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	FFieldBattalionSnapshot* Battalion = State.Battalions.FindByPredicate(
		[&BattalionId](const FFieldBattalionSnapshot& Candidate) { return Candidate.Id == BattalionId; });
	if (!Battalion || bSingleRoundMode || !State.bDetailsAuthorized)
	{
		Result.Code = EFieldCommandCode::InvalidBattalion;
		Result.Reason = NSLOCTEXT("FieldMatch", "InvalidBattalion", "Invalid battalion.");
		return Result;
	}
	const int32 AvailableIndex = State.AvailableMembers.IndexOfByPredicate(
		[&MemberId](const FFieldMemberSnapshot& Member) { return Member.Id == MemberId; });
	if (AvailableIndex == INDEX_NONE)
	{
		Result.Code = EFieldCommandCode::InvalidMember;
		Result.Reason = NSLOCTEXT("FieldMatch", "MemberUnavailable", "Member is not available.");
		return Result;
	}
	if (Battalion->Members.Num() + Battalion->EnRouteMembers.Num() >= Battalion->Capacity)
	{
		Result.Code = EFieldCommandCode::CapacityExceeded;
		Result.Reason = NSLOCTEXT("FieldMatch", "BattalionFull", "Battalion capacity reached.");
		return Result;
	}
	auto& Departing = State.AvailableMembers[AvailableIndex];
	for (int32 I = 0; I < Battalion->Capacity; ++I)
	{
		const int32 Lane = I % 2 == 0 ? I / 2 : -(I + 1) / 2;
		if (!Battalion->EnRouteMembers.ContainsByPredicate([Lane](const auto& M){ return M.TransitLane == Lane; }))
		{
			Departing.TransitLane = Lane;
			break;
		}
	}
	Battalion->EnRouteMembers.Add(Departing);
	State.AvailableMembers.RemoveAt(AvailableIndex);
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::RemoveMemberFromBattalion(const FGuid& BattalionId, const FGuid& MemberId)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	FFieldBattalionSnapshot* Battalion = State.Battalions.FindByPredicate(
		[&BattalionId](const FFieldBattalionSnapshot& Candidate) { return Candidate.Id == BattalionId; });
	if (!Battalion || bSingleRoundMode || !State.bDetailsAuthorized)
	{
		Result.Code = EFieldCommandCode::InvalidBattalion;
		Result.Reason = NSLOCTEXT("FieldMatch", "InvalidBattalionRemoval", "Invalid battalion.");
		return Result;
	}
	const int32 MemberIndex = Battalion->Members.IndexOfByPredicate(
		[&MemberId](const FFieldMemberSnapshot& Member) { return Member.Id == MemberId; });
	if (MemberIndex == INDEX_NONE || Battalion->Members[MemberIndex].Condition == EFieldUnitCondition::Incapacitated)
	{
		Result.Code = EFieldCommandCode::InvalidMember;
		Result.Reason = NSLOCTEXT("FieldMatch", "MemberNotPresent", "Member is not currently in this battalion.");
		return Result;
	}
	FFieldMemberSnapshot RemovedMember = Battalion->Members[MemberIndex];
	if (RemovedMember.bHasPrimarySpecialization)
	{
		State.Inventory.Add(RemovedMember.PrimarySpecialization);
		RemovedMember.bHasPrimarySpecialization = false;
		RemovedMember.PrimarySpecialization = FFieldEquipmentSnapshot{};
	}
	if (RemovedMember.bHasSecondarySpecialization)
	{
		State.Inventory.Add(RemovedMember.SecondarySpecialization);
		RemovedMember.bHasSecondarySpecialization = false;
		RemovedMember.SecondarySpecialization = FFieldEquipmentSnapshot{};
	}
	State.AvailableMembers.Add(RemovedMember);
	Battalion->Members.RemoveAt(MemberIndex);
	Changed.Broadcast();
	return Result;
}

bool UFieldMatchSession::ToggleFrontlineSample()
{
	if (!State.bSampleMap) return false;
	State.FrontlineSample = State.FrontlineSample == 0 ? 1 : 0;
	State.Frontline = State.FrontlineSample == 0
		? TArray<FVector>{FVector(-4200.0f, -850.0f, 35.0f), FVector(-1800.0f, -250.0f, 35.0f), FVector(400.0f, -500.0f, 35.0f), FVector(2900.0f, 250.0f, 35.0f)}
		: TArray<FVector>{FVector(-4200.0f, -500.0f, 35.0f), FVector(-1600.0f, 150.0f, 35.0f), FVector(600.0f, 50.0f, 35.0f), FVector(2900.0f, 650.0f, 35.0f)};
	Changed.Broadcast();
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS
bool UFieldMatchSession::SetGold(int32 Gold)
{
	if (Gold < 0 || Gold == State.Gold)
	{
		return false;
	}
	State.Gold = Gold;
	Changed.Broadcast();
	return true;
}

bool UFieldMatchSession::RemoveEquipment(const FGuid& EquipmentId)
{
	const int32 Index = State.Inventory.IndexOfByPredicate([&](const FFieldEquipmentSnapshot& Item)
	{
		return Item.Id == EquipmentId;
	});
	if (Index == INDEX_NONE)
	{
		return false;
	}
	State.Inventory.RemoveAt(Index);
	Changed.Broadcast();
	return true;
}

bool UFieldMatchSession::SetTestCommittedBattalionOrder(const FGuid& BattalionId, const FVector& Location)
{
	if (!BattalionId.IsValid() || !FMath::IsFinite(Location.X) || !FMath::IsFinite(Location.Y) ||
		!FMath::IsFinite(Location.Z))
	{
		return false;
	}
	FFieldBattalionOrderSnapshot Order;
	Order.BattalionId = BattalionId;
	Order.TargetLocation = Location;
	Order.Type = ClassifyBattalionOrderTarget(Location);
	const int32 ExistingIndex = State.CommittedBattalionOrders.IndexOfByPredicate(
		[&BattalionId](const FFieldBattalionOrderSnapshot& Existing)
		{
			return Existing.BattalionId == BattalionId;
		});
	if (ExistingIndex != INDEX_NONE)
	{
		Order.Tactic = State.CommittedBattalionOrders[ExistingIndex].Tactic;
		State.CommittedBattalionOrders[ExistingIndex] = Order;
	}
	else
	{
		State.CommittedBattalionOrders.Add(Order);
	}
	Changed.Broadcast();
	return true;
}

bool UFieldMatchSession::SetTestMatchPhase(const EFieldMatchPhase Phase)
{
	if (!ClockWorld.IsValid()) return false;
	const EFieldMatchPhase PreviousPhase = State.Phase;
	if (bSingleRoundMode && PreviousPhase == EFieldMatchPhase::Spectating && Phase == EFieldMatchPhase::Settlement)
	{
		State.HistoricalIntel = State.VisibleIntel;
	}
	else if (bSingleRoundMode && Phase == EFieldMatchPhase::Deployment && PreviousPhase != EFieldMatchPhase::Deployment)
	{
        State.RoundResult = FFieldRoundResultSnapshot{};
		State.SkillPreviews.Reset();
		State.VisibleIntel.Reset();
		State.HistoricalIntel.Reset();
	}
	State.Phase = Phase;
	Changed.Broadcast();
	return true;
}

#endif

bool UFieldMatchSession::ConfigureAndStartClock(UWorld* World, float DeploymentSeconds,
	float SpectatingSeconds, float SettlementSeconds, const bool bSingleRound,
    const bool bInSimulationTimedSpectating)
{
	if (!IsValid(World) || !State.SessionId.IsValid() || ClockWorld.IsValid() ||
		!FMath::IsFinite(DeploymentSeconds) || !FMath::IsFinite(SpectatingSeconds) || !FMath::IsFinite(SettlementSeconds) ||
		DeploymentSeconds <= 0 || SpectatingSeconds <= 0 || SettlementSeconds <= 0 ||
		DeploymentSeconds + SpectatingSeconds + SettlementSeconds > 120.0f)
	{
		return false;
	}
	ClockWorld = World;
    State.RoundResult = FFieldRoundResultSnapshot{};
	DeploymentDuration = DeploymentSeconds;
	SpectatingDuration = SpectatingSeconds;
	SettlementDuration = SettlementSeconds;
	bSingleRoundMode = bSingleRound;
    bSimulationTimedSpectating = bSingleRound && bInSimulationTimedSpectating;
	bMatchComplete = false;
	PhaseDeadline = World->GetTimeSeconds() + DurationForPhase();
	State.SecondsRemaining = FMath::CeilToInt(DurationForPhase());
	World->GetTimerManager().SetTimer(ClockTimer, this, &UFieldMatchSession::UpdateClock, 0.1f, true);
	Changed.Broadcast();
	return true;
}

void UFieldMatchSession::UpdateSimulationTimedSpectatingClock(const int32 RemainingFixedSteps,
    const float FixedStepSeconds)
{
    if (!bSingleRoundMode || !bSimulationTimedSpectating || State.Phase != EFieldMatchPhase::Spectating ||
        !FMath::IsFinite(FixedStepSeconds) || FixedStepSeconds <= 0.f)
    {
        return;
    }
    const int32 NewSecondsRemaining = FMath::CeilToInt(FMath::Max(0, RemainingFixedSteps) * FixedStepSeconds);
    if (State.SecondsRemaining != NewSecondsRemaining)
    {
        State.SecondsRemaining = NewSecondsRemaining;
        ClockChanged.Broadcast();
    }
}

bool UFieldMatchSession::SetRoundResult(const EFieldRoundWinner Winner,
    const EFieldRoundEndReason Reason, const FFieldRoundResultSnapshot& Summary)
{
    if (!bSingleRoundMode || Winner == EFieldRoundWinner::None || Reason == EFieldRoundEndReason::None)
    {
        return false;
    }
    const bool bFinalizeTimeoutSummary = State.RoundResult.bIsSet &&
        State.RoundResult.EndReason == EFieldRoundEndReason::TimeLimit &&
        !State.RoundResult.bSummaryFinalized && Reason == EFieldRoundEndReason::TimeLimit;
    if (State.RoundResult.bIsSet && !bFinalizeTimeoutSummary)
    {
        return false;
    }
    const EFieldRoundWinner EffectiveWinner = bFinalizeTimeoutSummary ? State.RoundResult.Winner : Winner;
    const EFieldRoundEndReason EffectiveReason = bFinalizeTimeoutSummary ? State.RoundResult.EndReason : Reason;
    State.RoundResult = Summary;
    State.RoundResult.bIsSet = true;
    State.RoundResult.bSummaryFinalized = true;
    State.RoundResult.Winner = EffectiveWinner;
    State.RoundResult.EndReason = EffectiveReason;
    if (State.Phase == EFieldMatchPhase::Spectating)
    {
        State.HistoricalIntel = State.VisibleIntel;
        State.Phase = EFieldMatchPhase::Settlement;
        if (UWorld* World = ClockWorld.Get())
        {
            PhaseDeadline = World->GetTimeSeconds() + SettlementDuration;
            State.SecondsRemaining = FMath::CeilToInt(SettlementDuration);
        }
    }
    Changed.Broadcast();
    return true;
}

bool UFieldMatchSession::IsClockRunning() const
{
	const UWorld* World = ClockWorld.Get();
	return World && World->GetTimerManager().IsTimerActive(ClockTimer);
}

float UFieldMatchSession::GetConfiguredDuration(const EFieldMatchPhase Phase) const
{
	switch (Phase)
	{
	case EFieldMatchPhase::Deployment: return DeploymentDuration;
	case EFieldMatchPhase::Spectating: return SpectatingDuration;
	case EFieldMatchPhase::Settlement: return SettlementDuration;
	default: return 0.0f;
	}
}

void UFieldMatchSession::StopClock()
{
	if (UWorld* World = ClockWorld.Get())
	{
		World->GetTimerManager().ClearTimer(ClockTimer);
	}
	ClockWorld.Reset();
}

float UFieldMatchSession::DurationForPhase() const
{
	switch (State.Phase)
	{
	case EFieldMatchPhase::Deployment: return DeploymentDuration;
	case EFieldMatchPhase::Spectating: return SpectatingDuration;
	default: return SettlementDuration;
	}
}

void UFieldMatchSession::UpdateClock()
{
	UWorld* World = ClockWorld.Get();
	if (!World)
	{
		return;
	}
	if (!bSingleRoundMode) AdvanceTransports();
	const double Remaining = PhaseDeadline - World->GetTimeSeconds();
    if (bSingleRoundMode && bSimulationTimedSpectating && State.Phase == EFieldMatchPhase::Spectating)
    {
        // The M2 fixed-step simulation owns this phase's time limit. Wall-clock
        // expiry must not make the final combat step depend on render/timer scheduling.
        return;
    }
	if (Remaining <= 0.0f)
	{
		if (bSingleRoundMode && State.Phase == EFieldMatchPhase::Settlement)
		{
			if (bMatchComplete)
			{
				return;
			}
			bMatchComplete = true;
            if (State.RoundResult.bIsSet) State.RoundResult.bSummaryFinalized = true;
			World->GetTimerManager().ClearTimer(ClockTimer);
			ClockWorld.Reset();
			Changed.Broadcast();
			return;
		}
		AdvancePhase();
		return;
	}
	const int32 Seconds = FMath::CeilToInt(Remaining);
	if (Seconds != State.SecondsRemaining)
	{
		State.SecondsRemaining = Seconds;
		ClockChanged.Broadcast();
	}
}

void UFieldMatchSession::AdvancePhase()
{
	UWorld* World = ClockWorld.Get();
	if (!World)
	{
		return;
	}
	if (State.Phase == EFieldMatchPhase::Deployment)
	{
		State.TargetSelectionBattalionId.Invalidate();
		PendingSkill = EFieldSkillType::None;
	}
	switch (State.Phase)
	{
	case EFieldMatchPhase::Deployment: State.Phase = EFieldMatchPhase::Spectating; break;
	case EFieldMatchPhase::Spectating:
		State.HistoricalIntel = State.VisibleIntel;
		State.Phase = EFieldMatchPhase::Settlement;
        if (bSingleRoundMode && !State.RoundResult.bIsSet)
        {
            State.RoundResult.bIsSet = true;
            State.RoundResult.bSummaryFinalized = false;
            State.RoundResult.Winner = EFieldRoundWinner::Draw;
            State.RoundResult.EndReason = EFieldRoundEndReason::TimeLimit;
        }
		break;
	case EFieldMatchPhase::Settlement:
		State.Phase = EFieldMatchPhase::Deployment;
		++State.Round;
		State.SkillPreviews.RemoveAll([](const auto& Site){ return Site.bRemoved || Site.Type == EFieldSkillType::AirSupport; });
		if (!bSingleRoundMode && !Economy.Pool.IsEmpty())
		{
			Economy.Pay(State);
			Economy.Deal(State);
		}
		if (bSingleRoundMode)
		{
			State.VisibleIntel.Reset();
			State.HistoricalIntel.Reset();
		}
		break;
	}
	PhaseDeadline = World->GetTimeSeconds() + DurationForPhase();
	State.SecondsRemaining = FMath::CeilToInt(DurationForPhase());
	Changed.Broadcast();
}

bool UFieldMatchSession::Ready()
{
	if (!ClockWorld.IsValid() || State.Phase != EFieldMatchPhase::Deployment)
	{
		return false;
	}
	AdvancePhase();
	return true;
}

FFieldCommandResult UFieldMatchSession::ValidateDeploymentCommand() const
{
	FFieldCommandResult Result;
	if (!ClockWorld.IsValid())
	{
		Result.Code = EFieldCommandCode::NoActiveMatch;
		Result.Reason = NSLOCTEXT("FieldMatch", "NoActiveMatch", "当前没有进行中的对局。");
	}
	else if (State.Phase != EFieldMatchPhase::Deployment)
	{
		Result.Code = EFieldCommandCode::WrongPhase;
		Result.Reason = NSLOCTEXT("FieldMatch", "WrongPhase", "只能在部署阶段执行此操作。");
	}
	return Result;
}

#if WITH_DEV_AUTOMATION_TESTS
FFieldCommandResult UFieldMatchSession::SpendTestGold(int32 Amount)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded())
	{
		return Result;
	}
	if (Amount <= 0)
	{
		Result.Code = EFieldCommandCode::InvalidAmount;
		Result.Reason = NSLOCTEXT("FieldMatch", "InvalidAmount", "消耗金额必须大于零。");
		return Result;
	}
	if (Amount > State.Gold)
	{
		Result.Code = EFieldCommandCode::InsufficientGold;
		Result.Reason = NSLOCTEXT("FieldMatch", "InsufficientGold", "金币不足。");
		return Result;
	}
	State.Gold -= Amount;
	Changed.Broadcast();
	return Result;
}

#endif

FFieldCommandResult UFieldMatchSession::UpgradeBattalion(const FGuid& BattalionId)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	if (!State.bDetailsAuthorized)
	{
		Result.Code = EFieldCommandCode::InvalidBattalion;
		Result.Reason = NSLOCTEXT("FieldMatch", "UpgradeDetailsUnavailable", "当前无法查看或升级该营。");
		return Result;
	}
	FFieldBattalionSnapshot* Battalion = State.Battalions.FindByPredicate(
		[&BattalionId](const FFieldBattalionSnapshot& Candidate) { return Candidate.Id == BattalionId; });
	if (!Battalion)
	{
		Result.Code = EFieldCommandCode::InvalidBattalion;
		Result.Reason = NSLOCTEXT("FieldMatch", "UpgradeInvalidBattalion", "目标营已不可用。");
		return Result;
	}
	if (bSingleRoundMode || Battalion->UpgradeCost <= 0)
	{
		Result.Code = EFieldCommandCode::InvalidAmount;
		return Result;
	}
	if (State.Gold < Battalion->UpgradeCost)
	{
		Result.Code = EFieldCommandCode::InsufficientGold;
		Result.Reason = NSLOCTEXT("FieldMatch", "UpgradeInsufficientGold", "金币不足，无法进行升级。");
		return Result;
	}

	State.Gold -= Battalion->UpgradeCost;
	++Battalion->Level;
	Battalion->UpgradeCost = Economy.BattalionCosts.IsValidIndex(Battalion->Level - 1)
		? Economy.BattalionCosts[Battalion->Level - 1] : 0;
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::RefreshEquipmentShop()
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	if (bSingleRoundMode || Economy.Pool.IsEmpty())
	{
		Result.Code = EFieldCommandCode::OfferUnavailable;
		return Result;
	}
	if (State.Gold < State.RefreshCost)
	{
		Result.Code = EFieldCommandCode::InsufficientGold;
		Result.Reason = NSLOCTEXT("FieldMatch", "InsufficientShopRefreshGold", "金币不足，无法刷新装备商店。");
		return Result;
	}
	State.Gold -= State.RefreshCost;
	Economy.Deal(State);
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::PurchaseEquipmentShopOffer(const FGuid& OfferId)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	auto RejectPurchase = [this, &Result](const EFieldCommandCode Code, const FText& Reason)
	{
		Result.Code = Code;
		Result.Reason = Reason;
		State.EquipmentShopMessage = Reason;
		State.bEquipmentShopMessageIsError = true;
		Changed.Broadcast();
		return Result;
	};
	if (!Result.Succeeded())
	{
		return RejectPurchase(Result.Code, Result.Reason);
	}
	FFieldEquipmentShopOfferSnapshot* Offer = State.EquipmentShopOffers.FindByPredicate(
		[&OfferId](const FFieldEquipmentShopOfferSnapshot& Candidate) { return Candidate.Id == OfferId; });
	if (bSingleRoundMode || !OfferId.IsValid() || !Offer || Offer->bSold)
	{
		return RejectPurchase(EFieldCommandCode::OfferUnavailable,
			NSLOCTEXT("FieldMatch", "ShopOfferUnavailable", "该装备已售出或已不可用。"));
	}
	if (Offer->Price <= 0)
	{
		return RejectPurchase(EFieldCommandCode::InvalidAmount,
			NSLOCTEXT("FieldMatch", "InvalidShopOfferPrice", "该装备价格无效。"));
	}
	if (State.Gold < Offer->Price)
	{
		return RejectPurchase(EFieldCommandCode::InsufficientGold,
			NSLOCTEXT("FieldMatch", "InsufficientPurchaseGold", "金币不足，无法购买该装备。"));
	}

	FFieldEquipmentSnapshot Item;
	Item.Id = Offer->Id;
	Item.Kind = Offer->Kind;
	Item.Specialization = Offer->Specialization;
	Item.Price = Offer->Price;
	Item.UpgradeCost = Economy.EquipmentCosts[0];
	State.Inventory.Add(Item);
	State.Gold -= Offer->Price;
	Offer->bSold = true;
	State.EquipmentShopMessage = NSLOCTEXT("FieldMatch", "EquipmentPurchaseSucceeded", "装备已加入库存。");
	State.bEquipmentShopMessageIsError = false;
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::EquipEquipmentToMember(const FGuid& BattalionId, const FGuid& MemberId,
	const EFieldEquipmentSlot Slot, const FGuid& EquipmentId)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	if (!State.bDetailsAuthorized)
	{
		Result.Code = EFieldCommandCode::InvalidMember;
		Result.Reason = NSLOCTEXT("FieldMatch", "EquipmentDetailsUnavailable", "当前无法查看或修改士兵装备。");
		return Result;
	}
	FFieldBattalionSnapshot* Battalion = State.Battalions.FindByPredicate(
		[&BattalionId](const FFieldBattalionSnapshot& Candidate) { return Candidate.Id == BattalionId; });
	if (!Battalion)
	{
		Result.Code = EFieldCommandCode::InvalidBattalion;
		Result.Reason = NSLOCTEXT("FieldMatch", "EquipmentInvalidBattalion", "目标营已不可用。");
		return Result;
	}
	FFieldMemberSnapshot* Member = Battalion->Members.FindByPredicate(
		[&MemberId](const FFieldMemberSnapshot& Candidate) { return Candidate.Id == MemberId; });
	if (!Member || Member->Condition == EFieldUnitCondition::Incapacitated)
	{
		Result.Code = EFieldCommandCode::InvalidMember;
		Result.Reason = NSLOCTEXT("FieldMatch", "EquipmentMemberNotPresent", "士兵不在当前营中。");
		return Result;
	}
	FFieldEquipmentSnapshot* EquippedItem = nullptr;
	bool* bHasEquippedItem = nullptr;
	switch (Slot)
	{
	case EFieldEquipmentSlot::PrimarySpecialization:
		EquippedItem = &Member->PrimarySpecialization;
		bHasEquippedItem = &Member->bHasPrimarySpecialization;
		break;
	case EFieldEquipmentSlot::SecondarySpecialization:
		EquippedItem = &Member->SecondarySpecialization;
		bHasEquippedItem = &Member->bHasSecondarySpecialization;
		break;
	default:
		Result.Code = EFieldCommandCode::InvalidTarget;
		Result.Reason = NSLOCTEXT("FieldMatch", "InvalidEquipmentSlot", "特化槽位无效。");
		return Result;
	}
	const int32 InventoryIndex = State.Inventory.IndexOfByPredicate(
		[&EquipmentId](const FFieldEquipmentSnapshot& Item) { return Item.Id == EquipmentId; });
	if (!EquipmentId.IsValid() || InventoryIndex == INDEX_NONE)
	{
		Result.Code = EFieldCommandCode::EquipmentUnavailable;
		Result.Reason = NSLOCTEXT("FieldMatch", "EquipmentNotInInventory", "该装备已不在库存中。");
		return Result;
	}
	const bool bAlreadyEquipped = State.Battalions.ContainsByPredicate([&EquipmentId](const FFieldBattalionSnapshot& CandidateBattalion)
	{
		return CandidateBattalion.Members.ContainsByPredicate([&EquipmentId](const FFieldMemberSnapshot& CandidateMember)
		{
			return (CandidateMember.bHasPrimarySpecialization && CandidateMember.PrimarySpecialization.Id == EquipmentId) ||
				(CandidateMember.bHasSecondarySpecialization && CandidateMember.SecondarySpecialization.Id == EquipmentId);
		});
	});
	if (bAlreadyEquipped)
	{
		Result.Code = EFieldCommandCode::EquipmentUnavailable;
		Result.Reason = NSLOCTEXT("FieldMatch", "EquipmentAlreadyEquipped", "该装备已装配到其他槽位。");
		return Result;
	}

	const FFieldEquipmentSnapshot NewItem = State.Inventory[InventoryIndex];
	if (*bHasEquippedItem)
	{
		State.Inventory.Add(*EquippedItem);
	}
	State.Inventory.RemoveAt(InventoryIndex);
	*EquippedItem = NewItem;
	*bHasEquippedItem = true;
	Changed.Broadcast();
	return Result;
}

FFieldCommandResult UFieldMatchSession::UnequipEquipmentFromMember(const FGuid& BattalionId, const FGuid& MemberId,
	const EFieldEquipmentSlot Slot)
{
	FFieldCommandResult Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	if (!State.bDetailsAuthorized)
	{
		Result.Code = EFieldCommandCode::InvalidMember;
		Result.Reason = NSLOCTEXT("FieldMatch", "EquipmentDetailsUnavailable", "当前无法查看或修改士兵装备。");
		return Result;
	}
	FFieldBattalionSnapshot* Battalion = State.Battalions.FindByPredicate(
		[&BattalionId](const FFieldBattalionSnapshot& Candidate) { return Candidate.Id == BattalionId; });
	if (!Battalion)
	{
		Result.Code = EFieldCommandCode::InvalidBattalion;
		Result.Reason = NSLOCTEXT("FieldMatch", "EquipmentInvalidBattalion", "目标营已不可用。");
		return Result;
	}
	FFieldMemberSnapshot* Member = Battalion->Members.FindByPredicate(
		[&MemberId](const FFieldMemberSnapshot& Candidate) { return Candidate.Id == MemberId; });
	if (!Member || Member->Condition == EFieldUnitCondition::Incapacitated)
	{
		Result.Code = EFieldCommandCode::InvalidMember;
		Result.Reason = NSLOCTEXT("FieldMatch", "EquipmentMemberNotPresent", "士兵不在当前营中。");
		return Result;
	}
	FFieldEquipmentSnapshot* EquippedItem = nullptr;
	bool* bHasEquippedItem = nullptr;
	switch (Slot)
	{
	case EFieldEquipmentSlot::PrimarySpecialization:
		EquippedItem = &Member->PrimarySpecialization;
		bHasEquippedItem = &Member->bHasPrimarySpecialization;
		break;
	case EFieldEquipmentSlot::SecondarySpecialization:
		EquippedItem = &Member->SecondarySpecialization;
		bHasEquippedItem = &Member->bHasSecondarySpecialization;
		break;
	default:
		Result.Code = EFieldCommandCode::InvalidTarget;
		Result.Reason = NSLOCTEXT("FieldMatch", "InvalidEquipmentSlot", "特化槽位无效。");
		return Result;
	}
	if (!*bHasEquippedItem || !EquippedItem->Id.IsValid())
	{
		Result.Code = EFieldCommandCode::EmptyEquipmentSlot;
		Result.Reason = NSLOCTEXT("FieldMatch", "EquipmentSlotEmpty", "该特化槽当前为空。");
		return Result;
	}
	if (State.Inventory.ContainsByPredicate([EquippedItem](const FFieldEquipmentSnapshot& Item)
		{ return Item.Id == EquippedItem->Id; }))
	{
		Result.Code = EFieldCommandCode::EquipmentUnavailable;
		Result.Reason = NSLOCTEXT("FieldMatch", "EquipmentDuplicateOwnership", "装备所有权状态异常，无法卸下。");
		return Result;
	}
	State.Inventory.Add(*EquippedItem);
	*EquippedItem = FFieldEquipmentSnapshot{};
	*bHasEquippedItem = false;
	Changed.Broadcast();
	return Result;
}
