#include "FieldHud.h"

#include "Engine/GameViewportClient.h"
#include "Engine/Canvas.h"
#include "EngineUtils.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "M1/FieldPlayerController.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M2/M2SceneActors.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "M1FieldHud"

namespace
{
const FLinearColor Panel(0.019f, 0.031f, 0.046f, 1.0f);
const FLinearColor Row(0.038f, 0.058f, 0.077f);
const FLinearColor Selection(0.046f, 0.118f, 0.120f);
const FLinearColor Ink(0.91f, 0.95f, 0.98f);
const FLinearColor Muted(0.54f, 0.66f, 0.73f);
const FLinearColor Accent(0.35f, 0.88f, 0.77f);

TSharedRef<STextBlock> Text(const FText& Label, int32 Size, const FLinearColor& Color = Ink, bool bBold = false)
{
	return SNew(STextBlock)
		.Text(Label)
		.Font(FCoreStyle::GetDefaultFontStyle(bBold ? TEXT("Bold") : TEXT("Regular"), Size))
		.ColorAndOpacity(Color)
		.OverflowPolicy(ETextOverflowPolicy::Ellipsis);
}

TSharedRef<SBorder> Surface(TSharedRef<SWidget> Content, const FLinearColor& Color, FMargin Padding)
{
	return SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(Color)
		.Padding(Padding)
		[Content];
}

TSharedRef<SButton> FixtureButton(TSharedRef<SWidget> Content, const FLinearColor& Color,
	const FOnClicked& Handler, const bool bEnabled = true)
{
	return SNew(SButton)
		.ButtonStyle(FCoreStyle::Get(), "NoBorder")
		.ContentPadding(0)
		.IsFocusable(false)
		.IsEnabled(bEnabled)
		.OnClicked(Handler)
		[Surface(Content, Color, FMargin(12, 8))];
}

TSharedRef<SWidget> Stat(const FText& Label, const FText& Value, const FLinearColor& Color = Ink)
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Text(Label, 10, Muted, true)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)[Text(Value, 15, Color, true)];
}

TSharedRef<SWidget> StatWidget(const FText& Label, const TSharedRef<STextBlock>& Value)
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Text(Label, 10, Muted, true)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)[Value];
}

FText RoundWinnerLabel(const EFieldRoundWinner Winner)
{
    switch (Winner)
    {
    case EFieldRoundWinner::Draw: return LOCTEXT("RoundDraw", "DRAW");
    case EFieldRoundWinner::Vanguard: return LOCTEXT("VanguardWins", "VANGUARD WINS");
    case EFieldRoundWinner::Opposition: return LOCTEXT("OppositionWins", "OPPOSITION WINS");
    default: return LOCTEXT("RoundResultPending", "RESULT PENDING");
    }
}

FText RoundEndReasonLabel(const EFieldRoundEndReason Reason)
{
    switch (Reason)
    {
    case EFieldRoundEndReason::HeadquartersCaptured: return LOCTEXT("HeadquartersCaptured", "Headquarters captured");
    case EFieldRoundEndReason::SimultaneousHeadquartersCapture: return LOCTEXT("MutualHeadquartersCapture", "Simultaneous headquarters capture");
    case EFieldRoundEndReason::AllMembersIncapacitated: return LOCTEXT("AllMembersIncapacitated", "All members incapacitated");
    case EFieldRoundEndReason::MutualIncapacitation: return LOCTEXT("MutualIncapacitation", "Both forces incapacitated");
    case EFieldRoundEndReason::TimeLimit: return LOCTEXT("TimeLimit", "Time limit");
    default: return LOCTEXT("RoundEndPending", "Round ended");
    }
}

FText PhaseLabel(const EFieldMatchPhase Phase)
{
	switch (Phase)
	{
	case EFieldMatchPhase::Spectating: return LOCTEXT("Spectating", "Spectating");
	case EFieldMatchPhase::Settlement: return LOCTEXT("Settlement", "Settlement");
	default: return LOCTEXT("Deployment", "Deployment");
	}
}

FText TacticLabel(const EFieldBattalionTactic Tactic)
{
	return Tactic == EFieldBattalionTactic::Aggressive
		? LOCTEXT("AggressiveTactic", "Aggressive") : LOCTEXT("ConservativeTactic", "Conservative");
}

bool HasMaterializedWireAt(UWorld* World, const FVector& PreviewLocation)
{
	if (!World)
	{
		return false;
	}
	for (TActorIterator<AM2SceneWire> It(World); It; ++It)
	{
		if (IsValid(*It) && It->IsWireAvailable() &&
			FVector::DistSquared2D(It->GetActorLocation(), PreviewLocation) <= 1.f)
		{
			return true;
		}
	}
	return false;
}

enum class EMinePreviewPresentation : uint8
{
	Missing,
	Armed,
	Consumed
};

EMinePreviewPresentation FindMinePresentationById(UWorld* World, const FGuid& StableId)
{
	if (!World || !StableId.IsValid())
	{
		return EMinePreviewPresentation::Missing;
	}
	for (TActorIterator<AM2SceneMine> It(World); It; ++It)
	{
		if (IsValid(*It) && It->GetStableId() == StableId)
		{
			return It->IsConsumed()
				? EMinePreviewPresentation::Consumed : EMinePreviewPresentation::Armed;
		}
	}
	return EMinePreviewPresentation::Missing;
}

FText SkillPreviewLabel(const EFieldSkillType Type, const bool bMaterializedWire,
	const EMinePreviewPresentation MinePresentation)
{
	switch (Type)
	{
	case EFieldSkillType::Trench: return LOCTEXT("PreviewTrench", "TRENCH");
	case EFieldSkillType::Wire: return bMaterializedWire
		? LOCTEXT("MaterializedWire", "WIRE OBSTACLE: ACTIVE SLOW ZONE")
		: LOCTEXT("WirePlacementPreview", "WIRE PLACEMENT PREVIEW: SLOW ZONE");
	case EFieldSkillType::AntiPersonnelMine:
		return MinePresentation == EMinePreviewPresentation::Consumed
			? LOCTEXT("ApMineTriggered", "AP MINE TRIGGERED / CONSUMED")
			: MinePresentation == EMinePreviewPresentation::Armed
				? LOCTEXT("ApMineArmed", "AP MINE ARMED") : LOCTEXT("ApMinePreview", "AP MINE PLACEMENT PREVIEW");
	case EFieldSkillType::AntiTankMine:
		return MinePresentation == EMinePreviewPresentation::Consumed
			? LOCTEXT("AtMineTriggered", "AT MINE TRIGGERED / CONSUMED")
			: MinePresentation == EMinePreviewPresentation::Armed
				? LOCTEXT("AtMineArmed", "AT MINE ARMED") : LOCTEXT("AtMinePreview", "AT MINE PLACEMENT PREVIEW");
	case EFieldSkillType::AirSupport: return LOCTEXT("PreviewAirSupport", "AIR SUPPORT USED");
	default: return LOCTEXT("PreviewUnknown", "TEST PREVIEW");
	}
}

TSharedRef<SWidget> StatusBar(const FFieldMatchSnapshot& Snapshot, TSharedPtr<STextBlock>* OutClockText)
{
	const FText ClockValue = FText::FromString(FString::Printf(TEXT("%02d:%02d"),
		Snapshot.SecondsRemaining / 60, Snapshot.SecondsRemaining % 60));
	TSharedRef<STextBlock> ClockValueText = Text(ClockValue, 15, Ink, true);
	if (OutClockText)
	{
		*OutClockText = ClockValueText;
	}
	return Surface(SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
		[Text(LOCTEXT("Sector", "Training grounds"), 20, Ink, true)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 26, 0)
		[Stat(LOCTEXT("Round", "ROUND"), FText::AsNumber(Snapshot.Round))]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 26, 0)
		[Stat(LOCTEXT("Phase", "PHASE"), PhaseLabel(Snapshot.Phase), Accent)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 26, 0)
		[StatWidget(LOCTEXT("Time", "TIME LEFT"), ClockValueText)]
		+ SHorizontalBox::Slot().AutoWidth()
		[Stat(LOCTEXT("Gold", "GOLD"), FText::AsNumber(Snapshot.Gold))], Panel, FMargin(16, 10));
}

FText EquipmentShopOfferLabel(const FName Kind)
{
	if (Kind == TEXT("TestOptic")) return LOCTEXT("TestOptic", "Field optic");
	if (Kind == TEXT("TestRadio")) return LOCTEXT("TestRadio", "Portable radio");
	if (Kind == TEXT("TestMedkit")) return LOCTEXT("TestMedkit", "Medical kit");
	if (Kind == TEXT("TestSmokeGrenade")) return LOCTEXT("TestSmokeGrenade", "Smoke grenade");
	if (Kind == TEXT("TestArmor")) return LOCTEXT("TestArmor", "Field armor");
	if (Kind == TEXT("TestEquipment")) return LOCTEXT("StartingEquipment", "Starting kit");
	return LOCTEXT("UnknownEquipmentOffer", "Unknown equipment");
}

FText EquipmentSpecializationLabel(const FName Specialization)
{
	if (Specialization == TEXT("Recon")) return LOCTEXT("ReconSpecialization", "Recon");
	if (Specialization == TEXT("Command")) return LOCTEXT("CommandSpecialization", "Command");
	if (Specialization == TEXT("Medical")) return LOCTEXT("MedicalSpecialization", "Medical");
	if (Specialization == TEXT("Suppression")) return LOCTEXT("SuppressionSpecialization", "Suppression");
	if (Specialization == TEXT("Defense")) return LOCTEXT("DefenseSpecialization", "Defense");
	if (Specialization == TEXT("General")) return LOCTEXT("GeneralSpecialization", "General");
	return LOCTEXT("UnspecifiedSpecialization", "Unspecified");
}

TSharedRef<SWidget> EquipmentShopPanel(const FFieldMatchSnapshot& Snapshot, AFieldPlayerController* Controller,
	const FOnClicked& RefreshHandler)
{
	TSharedRef<SHorizontalBox> Offers = SNew(SHorizontalBox);
	for (const FFieldEquipmentShopOfferSnapshot& Offer : Snapshot.EquipmentShopOffers)
	{
		const FGuid OfferId = Offer.Id;
		const FOnClicked BuyHandler = FOnClicked::CreateLambda(
			[WeakController = TWeakObjectPtr<AFieldPlayerController>(Controller), OfferId]
			{
				if (WeakController.IsValid()) WeakController->PurchaseEquipmentShopOffer(OfferId);
				return FReply::Handled();
			});
		Offers->AddSlot().FillWidth(1).Padding(0, 0, 6, 0)
		[
			FixtureButton(SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[Text(EquipmentShopOfferLabel(Offer.Kind), 12, Ink, true)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
				[Text(EquipmentSpecializationLabel(Offer.Specialization), 10, Muted)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
				[Text(FText::Format(LOCTEXT("OfferPrice", "{0} G"), FText::AsNumber(Offer.Price)), 11, Accent, true)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
				[Text(Offer.bSold ? LOCTEXT("OfferSold", "SOLD") : LOCTEXT("OfferBuy", "BUY"),
					10, Offer.bSold ? Muted : Ink, true)],
				Offer.bSold ? Row : Selection, BuyHandler,
				Snapshot.Phase == EFieldMatchPhase::Deployment && !Offer.bSold)
		];
	}
	FString InventorySummary;
	for (const FFieldEquipmentSnapshot& Item : Snapshot.Inventory)
	{
		if (!InventorySummary.IsEmpty()) InventorySummary += TEXT("  |  ");
		InventorySummary += FString::Printf(TEXT("%s / %s"), *EquipmentShopOfferLabel(Item.Kind).ToString(),
			*EquipmentSpecializationLabel(Item.Specialization).ToString());
	}
	if (InventorySummary.IsEmpty()) InventorySummary = LOCTEXT("InventoryEmpty", "No equipment").ToString();
	return Surface(SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[Text(LOCTEXT("EquipmentShop", "EQUIPMENT SHOP"), 10, Accent, true)]
			+ SHorizontalBox::Slot().AutoWidth()
			[FixtureButton(Text(FText::Format(LOCTEXT("RefreshShop", "Refresh  R  /  {0} G"),
				FText::AsNumber(Snapshot.RefreshCost)), 10, Ink, true), Selection,
				RefreshHandler, Snapshot.Phase == EFieldMatchPhase::Deployment)]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)[Offers]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)
		[Text(FText::Format(LOCTEXT("InventoryHeading", "INVENTORY  /  {0}"), FText::AsNumber(Snapshot.Inventory.Num())),
			10, Accent, true)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
		[Text(FText::FromString(InventorySummary), 10, Muted)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
		[Text(Snapshot.EquipmentShopMessage, 10, Snapshot.bEquipmentShopMessageIsError
			? FLinearColor(1.0f, 0.40f, 0.36f) : Accent)], Panel, FMargin(12));
}

TSharedRef<SWidget> RosterButton(const FFieldBattalionSnapshot& Battalion, bool bSelected,
	const FOnClicked& Handler)
{
	const FString Counts = FString::Printf(TEXT("%d / %d present | %d en route"),
		Battalion.Members.Num(), Battalion.Capacity, Battalion.EnRouteMembers.Num());
	return FixtureButton(SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Text(Battalion.Name, 13, Ink, true)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)[Text(FText::FromString(Counts), 11, bSelected ? Accent : Muted)],
		bSelected ? Selection : Row, Handler);
}

TSharedRef<SWidget> BattalionList(const FFieldMatchSnapshot& Snapshot, const FGuid& SelectedBattalion,
	AFieldPlayerController* Controller, const AFieldGameMode* GameMode)
{
	TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
	List->AddSlot().AutoHeight().Padding(0, 0, 0, 14)
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
		[Text(LOCTEXT("Battalions", "Battalions"), 17, Ink, true)]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			FixtureButton(Text(LOCTEXT("ClearSelection", "Clear"), 10, Muted), Row,
				FOnClicked::CreateLambda([WeakController = TWeakObjectPtr<AFieldPlayerController>(Controller)]
				{
					if (WeakController.IsValid()) WeakController->ClearBattalionSelection();
					return FReply::Handled();
				}))
		]
	];
	if ((!Snapshot.bDetailsAuthorized && !(GameMode && (GameMode->IsM2FullMapDebugEnabled() || GameMode->IsSingleRoundMode()))) ||
        Snapshot.Battalions.IsEmpty())
	{
		List->AddSlot().AutoHeight()[Text(LOCTEXT("NoVisibleBattalions", "No visible battalions"), 11, Muted)];
	}
	else
	{
		for (const FFieldBattalionSnapshot& Battalion : Snapshot.Battalions)
		{
            if (GameMode && !GameMode->IsBattalionVisibleToObserver(Battalion.Id)) continue;
			const FGuid Id = Battalion.Id;
			const FOnClicked SelectHandler = FOnClicked::CreateLambda(
				[WeakController = TWeakObjectPtr<AFieldPlayerController>(Controller), Id]
				{
					if (WeakController.IsValid()) WeakController->SelectBattalion(Id);
					return FReply::Handled();
				});
			List->AddSlot().AutoHeight().Padding(0, 0, 0, 6)
			[
				RosterButton(Battalion, Battalion.Id == SelectedBattalion, SelectHandler)
			];
		}
	}
	return Surface(List, Panel, FMargin(12));
}

FText ConditionLabel(EFieldUnitCondition Condition);

TSharedRef<SWidget> MemberCard(const FText& Role, const FText& Status, const FText& Action,
	const FOnClicked& Handler, const bool bActionEnabled = true)
{
	return Surface(SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
		[
			SNew(SBox).HeightOverride(64)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Text(Role, 13, Ink, true)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)[Text(Status, 11, Muted)]
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(FCoreStyle::Get(), "NoBorder")
			.ContentPadding(0)
			.IsEnabled(bActionEnabled)
			.OnClicked(Handler)
			[Surface(Text(Action, 10, bActionEnabled ? Accent : Muted, true), Selection, FMargin(8, 6))]
		], Row, FMargin(10, 4));
}

TSharedRef<SWidget> EquipmentSlotControl(const FFieldMatchSnapshot& Snapshot, UFieldMatchSession* Session,
	const FGuid& BattalionId, const FFieldMemberSnapshot& Member, const EFieldEquipmentSlot Slot)
{
	const bool bPrimary = Slot == EFieldEquipmentSlot::PrimarySpecialization;
	const bool bEquipped = bPrimary ? Member.bHasPrimarySpecialization : Member.bHasSecondarySpecialization;
	const FFieldEquipmentSnapshot& Equipped = bPrimary ? Member.PrimarySpecialization : Member.SecondarySpecialization;
	const FText SlotLabel = bPrimary ? LOCTEXT("PrimarySpecializationSlot", "Primary specialization")
		: LOCTEXT("SecondarySpecializationSlot", "Secondary specialization");
	const FText EquippedLabel = bEquipped
		? FText::Format(LOCTEXT("EquippedItemLabel", "{0} / {1} / Lv {2}"), EquipmentShopOfferLabel(Equipped.Kind),
			EquipmentSpecializationLabel(Equipped.Specialization), FText::AsNumber(Equipped.Level))
		: LOCTEXT("EmptyEquipmentSlot", "Empty");
	const FGuid MemberId = Member.Id;
	const FOnClicked UnequipHandler = FOnClicked::CreateLambda(
		[WeakSession = TWeakObjectPtr<UFieldMatchSession>(Session), BattalionId, MemberId, Slot]
		{
			if (WeakSession.IsValid()) WeakSession->UnequipEquipmentFromMember(BattalionId, MemberId, Slot);
			return FReply::Handled();
		});
	const FOnGetContent GetInventoryMenu = FOnGetContent::CreateLambda(
		[Inventory = Snapshot.Inventory, WeakSession = TWeakObjectPtr<UFieldMatchSession>(Session), BattalionId, MemberId, Slot]()
		{
			TSharedRef<SScrollBox> Options = SNew(SScrollBox)
				.ScrollBarVisibility(EVisibility::Visible)
				.ConsumeMouseWheel(EConsumeMouseWheel::Always);
			for (const FFieldEquipmentSnapshot& Item : Inventory)
			{
				const FGuid EquipmentId = Item.Id;
				const FText Label = FText::Format(LOCTEXT("EquipmentInventoryOption", "{0} / {1} / {2} G / Lv {3}"),
					EquipmentShopOfferLabel(Item.Kind), EquipmentSpecializationLabel(Item.Specialization),
					FText::AsNumber(Item.Price), FText::AsNumber(Item.Level));
				Options->AddSlot().Padding(0, 0, 0, 3)
				[
					SNew(SButton)
					.ButtonStyle(FCoreStyle::Get(), "NoBorder")
					.ContentPadding(0)
					.OnClicked(FOnClicked::CreateLambda([WeakSession, BattalionId, MemberId, Slot, EquipmentId]
					{
						if (WeakSession.IsValid())
						{
							WeakSession->EquipEquipmentToMember(BattalionId, MemberId, Slot, EquipmentId);
						}
						return FReply::Handled();
					}))
					[Surface(Text(Label, 11, Ink), Row, FMargin(8, 6))]
				];
				if (Item.UpgradeCost > 0)
				{
					Options->AddSlot().Padding(0, 0, 0, 6)
					[FixtureButton(Text(FText::Format(LOCTEXT("ItemUpgrade", "Upgrade {0} -{1} G"),
						EquipmentShopOfferLabel(Item.Kind), FText::AsNumber(Item.UpgradeCost)), 10, Ink), Selection,
						FOnClicked::CreateLambda([WeakSession, EquipmentId, Level = Item.Level]
						{
							if (WeakSession.IsValid()) WeakSession->UpgradeEquipment(EquipmentId, Level);
							return FReply::Handled();
						}))];
				}
			}
			if (Inventory.IsEmpty())
			{
				Options->AddSlot()[Text(LOCTEXT("NoEquipmentAvailable", "No equipment in inventory"), 11, Muted)];
			}
			return SNew(SBox).MaxDesiredHeight(260)[Options];
		});
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
		[Text(SlotLabel, 10, Muted, true)]
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
		[Text(EquippedLabel, 10, bEquipped ? Accent : Muted)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)
		[
			SNew(SComboButton)
			.ContentPadding(FMargin(7, 5))
			.IsFocusable(false)
			.IsEnabled(Snapshot.Phase == EFieldMatchPhase::Deployment && !Snapshot.Inventory.IsEmpty())
			.OnGetMenuContent(GetInventoryMenu)
			.ButtonContent()[Text(bEquipped ? LOCTEXT("ReplaceEquipment", "Replace") : LOCTEXT("EquipEquipment", "Equip"), 10, Ink, true)]
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
		[FixtureButton(Text(LOCTEXT("UnequipEquipment", "Unequip"), 10, bEquipped ? Ink : Muted), Row,
			UnequipHandler, bEquipped && Snapshot.Phase == EFieldMatchPhase::Deployment)];
}

TSharedRef<SWidget> BattalionMemberCard(const FFieldMatchSnapshot& Snapshot, UFieldMatchSession* Session,
	const FGuid& BattalionId, const FFieldMemberSnapshot& Member, const FText& Role,
	const FOnClicked& RemoveHandler)
{
	return Surface(SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Text(Role, 12, Ink, true)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 5)[Text(ConditionLabel(Member.Condition), 10, Muted)]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[FixtureButton(Text(LOCTEXT("RemoveMember", "Remove"), 10, Accent, true), Selection, RemoveHandler,
				Snapshot.Phase == EFieldMatchPhase::Deployment)]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
		[EquipmentSlotControl(Snapshot, Session, BattalionId, Member, EFieldEquipmentSlot::PrimarySpecialization)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
		[EquipmentSlotControl(Snapshot, Session, BattalionId, Member, EFieldEquipmentSlot::SecondarySpecialization)],
		Row, FMargin(8, 7));
}

FText ConditionLabel(const EFieldUnitCondition Condition)
{
	return FieldUnitConditionDisplayName(Condition);
}

TSharedRef<SWidget> BattalionDetails(const FFieldMatchSnapshot& Snapshot, const FGuid& SelectedBattalion,
	UFieldMatchSession* Session, const FOnClicked& UpgradeHandler, const AFieldGameMode* GameMode)
{
	if (!Snapshot.bDetailsAuthorized && !(GameMode && (GameMode->IsM2FullMapDebugEnabled() || GameMode->IsSingleRoundMode())))
	{
		return Surface(Text(LOCTEXT("DetailsRevoked", "Unit details unavailable"), 14, Muted, true), Panel, FMargin(12));
	}
	const FFieldBattalionSnapshot* Battalion = Snapshot.Battalions.FindByPredicate(
		[&SelectedBattalion](const FFieldBattalionSnapshot& Candidate) { return Candidate.Id == SelectedBattalion; });
    if (Battalion && GameMode && !GameMode->IsBattalionVisibleToObserver(Battalion->Id))
    {
        Battalion = nullptr;
    }
	if (!SelectedBattalion.IsValid() || !Battalion)
	{
		return Surface(SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Text(LOCTEXT("BattalionDetails", "BATTALION DETAILS"), 10, Accent, true)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)
			[Text(LOCTEXT("NoBattalionSelected", "No battalion selected"), 12, Muted)], Panel, FMargin(12));
	}
	const FGuid BattalionId = Battalion->Id;
	const bool bSelectingThisTarget = Snapshot.TargetSelectionBattalionId == BattalionId;
	const FOnClicked TargetHandler = FOnClicked::CreateLambda(
		[WeakSession = TWeakObjectPtr<UFieldMatchSession>(Session), BattalionId, bSelectingThisTarget]
		{
			if (WeakSession.IsValid())
			{
				if (bSelectingThisTarget)
				{
					WeakSession->CancelBattalionTargetSelection();
				}
				else
				{
					WeakSession->BeginBattalionTargetSelection(BattalionId);
				}
			}
			return FReply::Handled();
		});
	const FFieldBattalionOrderSnapshot* DraftOrder = Snapshot.DraftBattalionOrders.FindByPredicate(
		[&BattalionId](const FFieldBattalionOrderSnapshot& Order) { return Order.BattalionId == BattalionId; });
	const FFieldBattalionOrderSnapshot* CommittedOrder = Snapshot.CommittedBattalionOrders.FindByPredicate(
		[&BattalionId](const FFieldBattalionOrderSnapshot& Order) { return Order.BattalionId == BattalionId; });
	const FOnClicked AggressiveHandler = FOnClicked::CreateLambda(
		[WeakSession = TWeakObjectPtr<UFieldMatchSession>(Session), BattalionId]
		{
			if (WeakSession.IsValid()) WeakSession->SetBattalionOrderDraftTactic(BattalionId, EFieldBattalionTactic::Aggressive);
			return FReply::Handled();
		});
	const FOnClicked ConservativeHandler = FOnClicked::CreateLambda(
		[WeakSession = TWeakObjectPtr<UFieldMatchSession>(Session), BattalionId]
		{
			if (WeakSession.IsValid()) WeakSession->SetBattalionOrderDraftTactic(BattalionId, EFieldBattalionTactic::Conservative);
			return FReply::Handled();
		});
	const FOnClicked CommitOrderHandler = FOnClicked::CreateLambda(
		[WeakSession = TWeakObjectPtr<UFieldMatchSession>(Session), BattalionId]
		{
			if (WeakSession.IsValid()) WeakSession->CommitBattalionOrderDraft(BattalionId);
			return FReply::Handled();
		});
	const FText Roles[] = {
		LOCTEXT("Commander", "Field commander"), LOCTEXT("Scout", "Scout"), LOCTEXT("Signal", "Signaller"),
		LOCTEXT("Guard", "Guard"), LOCTEXT("Engineer", "Engineer"), LOCTEXT("Medic", "Medic"),
		LOCTEXT("FirstRifle", "Rifleman A"), LOCTEXT("SecondRifle", "Rifleman B"),
	};
	TSharedRef<SScrollBox> Members = SNew(SScrollBox)
		.ScrollBarVisibility(EVisibility::Visible)
		.AnimateWheelScrolling(false)
		.ConsumeMouseWheel(EConsumeMouseWheel::Always);
	for (int32 Index = 0; Index < Battalion->Members.Num(); ++Index)
	{
		const int32 RoleIndex = FMath::Min(Index, static_cast<int32>(UE_ARRAY_COUNT(Roles)) - 1);
		const FText& Role = Roles[RoleIndex];
		const FGuid MemberId = Battalion->Members[Index].Id;
		const FOnClicked RemoveHandler = FOnClicked::CreateLambda(
			[WeakSession = TWeakObjectPtr<UFieldMatchSession>(Session), BattalionId, MemberId]
			{
				if (WeakSession.IsValid()) WeakSession->RemoveMemberFromBattalion(BattalionId, MemberId);
				return FReply::Handled();
			});
		Members->AddSlot().Padding(0, 0, 5, 6)
		[
			BattalionMemberCard(Snapshot, Session, BattalionId, Battalion->Members[Index], Role, RemoveHandler)
		];
	}
	for (int32 Index = 0; Index < Battalion->EnRouteMembers.Num(); ++Index)
	{
		Members->AddSlot().Padding(0, 0, 5, 0)
		[Text(LOCTEXT("TransitAuto", "Reinforcement / En route"), 10, Accent)];
	}
	if (!Snapshot.EvacuatingMembers.IsEmpty())
	{
		Members->AddSlot().Padding(0, 0, 5, 0)
		[Text(FText::Format(LOCTEXT("HospitalTransit", "To hospital: {0}"),
			FText::AsNumber(Snapshot.EvacuatingMembers.Num())), 10, Accent)];
	}
	for (int32 Index = 0; Index < Snapshot.AvailableMembers.Num(); ++Index)
	{
		const FGuid MemberId = Snapshot.AvailableMembers[Index].Id;
		const FOnClicked AddHandler = FOnClicked::CreateLambda(
			[WeakSession = TWeakObjectPtr<UFieldMatchSession>(Session), BattalionId, MemberId]
			{
				if (WeakSession.IsValid()) WeakSession->AddMemberToTransit(BattalionId, MemberId);
				return FReply::Handled();
			});
		const bool bHasCapacity = Battalion->Members.Num() + Battalion->EnRouteMembers.Num() < Battalion->Capacity;
		Members->AddSlot().Padding(0, 0, 5, 6)
		[
			MemberCard(FText::Format(LOCTEXT("AvailableMember", "Available member {0}"), FText::AsNumber(Index + 1)),
				LOCTEXT("Available", "Available pool"), LOCTEXT("SendToTransit", "Send"), AddHandler,
				bHasCapacity && Snapshot.Phase == EFieldMatchPhase::Deployment)
		];
	}

	return Surface(SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Text(LOCTEXT("BattalionDetails", "BATTALION DETAILS"), 10, Accent, true)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 12)[Text(Battalion ? Battalion->Name : LOCTEXT("Vanguard", "Vanguard"), 20, Ink, true)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[Text(FText::Format(LOCTEXT("BattalionLevel", "LEVEL {0}"), FText::AsNumber(Battalion->Level)), 13, Accent, true)]
			+ SHorizontalBox::Slot().AutoWidth()
			[FixtureButton(Text(Battalion->UpgradeCost == 0 ? LOCTEXT("MaxLevel", "MAX") : FText::Format(LOCTEXT("UpgradeCost", "Upgrade -{0} G"),
				FText::AsNumber(Battalion->UpgradeCost)), 10, Ink, true), Selection,
				UpgradeHandler, Snapshot.Phase == EFieldMatchPhase::Deployment &&
				Battalion->UpgradeCost > 0 && Snapshot.Gold >= Battalion->UpgradeCost)]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			Surface(SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1)[Stat(LOCTEXT("Members", "PRESENT"), FText::AsNumber(Battalion->Members.Num()))]
				+ SHorizontalBox::Slot().FillWidth(1)[Stat(LOCTEXT("Transit", "EN ROUTE"), FText::AsNumber(Battalion->EnRouteMembers.Num()))]
				+ SHorizontalBox::Slot().FillWidth(1)[Stat(LOCTEXT("Capacity", "CAPACITY"), FText::AsNumber(Battalion->Capacity))],
				Selection, FMargin(9, 8))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)
		[
			FixtureButton(Text(bSelectingThisTarget ? LOCTEXT("CancelTargetSelection", "Cancel target selection") : LOCTEXT("SelectTarget", "Select target"),
				11, bSelectingThisTarget ? Muted : Ink, true), bSelectingThisTarget ? Row : Selection, TargetHandler,
				Snapshot.Phase == EFieldMatchPhase::Deployment)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				Text(DraftOrder
					? FText::Format(LOCTEXT("DraftOrderStatus", "Draft: {0} at {1}, {2} / {3}"),
						DraftOrder->Type == EFieldBattalionOrderType::Defend ? LOCTEXT("Defend", "Defend") : LOCTEXT("Attack", "Attack"),
						FText::AsNumber(FMath::RoundToInt(DraftOrder->TargetLocation.X)),
						FText::AsNumber(FMath::RoundToInt(DraftOrder->TargetLocation.Y)), TacticLabel(DraftOrder->Tactic))
					: (CommittedOrder
						? FText::Format(LOCTEXT("SavedOrderStatus", "Saved: {0} at {1}, {2} / {3}"),
							CommittedOrder->Type == EFieldBattalionOrderType::Defend ? LOCTEXT("Defend", "Defend") : LOCTEXT("Attack", "Attack"),
							FText::AsNumber(FMath::RoundToInt(CommittedOrder->TargetLocation.X)),
							FText::AsNumber(FMath::RoundToInt(CommittedOrder->TargetLocation.Y)), TacticLabel(CommittedOrder->Tactic))
						: (bSelectingThisTarget ? LOCTEXT("TargetingHint", "Hover over friendly or enemy ground, then click") : FText::GetEmpty())),
					10, DraftOrder ? Accent : Muted)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
			[
				SNew(SHorizontalBox).Visibility(DraftOrder && Snapshot.Phase == EFieldMatchPhase::Deployment ? EVisibility::Visible : EVisibility::Collapsed)
				+ SHorizontalBox::Slot().FillWidth(1)
				[FixtureButton(Text(LOCTEXT("ConservativeButton", "Conservative"), 10,
					DraftOrder && DraftOrder->Tactic == EFieldBattalionTactic::Conservative ? Accent : Ink, true), Row, ConservativeHandler)]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0, 0, 0)
				[FixtureButton(Text(LOCTEXT("AggressiveButton", "Aggressive"), 10,
					DraftOrder && DraftOrder->Tactic == EFieldBattalionTactic::Aggressive ? Accent : Ink, true), Row, AggressiveHandler)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
				[FixtureButton(Text(LOCTEXT("CommitOrder", "Commit"), 10, Ink, true), Selection, CommitOrderHandler)]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0, 8)[Text(LOCTEXT("Roster", "Roster"), 13, Ink, true)]
		+ SVerticalBox::Slot().FillHeight(1)[Members], Panel, FMargin(12));
}

TSharedRef<SWidget> ActionButton(const FText& Label, const FLinearColor& Color, const FOnClicked& Handler)
{
	return SNew(SButton)
		.ButtonStyle(FCoreStyle::Get(), "NoBorder")
		.ContentPadding(0)
		.OnClicked(Handler)
		[Surface(Text(Label, 11, Ink, true), Color, FMargin(10, 8))];
}

TSharedRef<SWidget> ActionBar(const FFieldMatchSnapshot& Snapshot, const bool bMatchComplete, const FOnClicked& ReadyHandler,
	const FOnClicked& RestartSingleRoundHandler,
	const FOnClicked& TrenchHandler, const FOnClicked& WireHandler, const FOnClicked& AntiPersonnelMineHandler,
	const FOnClicked& AntiTankMineHandler, const FOnClicked& AirSupportHandler)
{
	TSharedRef<SHorizontalBox> RowWidget = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
		[Text(Snapshot.Phase == EFieldMatchPhase::Deployment ? LOCTEXT("DeploymentControls", "DEPLOYMENT CONTROLS") : LOCTEXT("ReadOnly", "READ-ONLY OBSERVATION"), 10, Muted, true)];
	if (Snapshot.Phase == EFieldMatchPhase::Deployment)
	{
		RowWidget->AddSlot().AutoWidth().Padding(0, 0, 4, 0)[ActionButton(LOCTEXT("Trench", "Trench"), Row, TrenchHandler)];
		RowWidget->AddSlot().AutoWidth().Padding(0, 0, 4, 0)[ActionButton(LOCTEXT("Wire", "Wire"), Row, WireHandler)];
		RowWidget->AddSlot().AutoWidth().Padding(0, 0, 4, 0)[ActionButton(LOCTEXT("AntiPersonnelMine", "AP mine"), Row, AntiPersonnelMineHandler)];
		RowWidget->AddSlot().AutoWidth().Padding(0, 0, 4, 0)[ActionButton(LOCTEXT("AntiTankMine", "AT mine"), Row, AntiTankMineHandler)];
		RowWidget->AddSlot().AutoWidth().Padding(0, 0, 4, 0)[ActionButton(LOCTEXT("AirSupport", "Air support"), Row, AirSupportHandler)];
		RowWidget->AddSlot().AutoWidth()[ActionButton(LOCTEXT("Ready", "Ready"), Selection, ReadyHandler)];
	}
	else if (bMatchComplete)
	{
		int32 TotalMembers = 0;
		for (const FFieldBattalionSnapshot& Battalion : Snapshot.Battalions)
		{
			TotalMembers += Battalion.Members.Num();
		}
        const FFieldRoundResultSnapshot& Result = Snapshot.RoundResult;
		RowWidget->AddSlot().FillWidth(1).VAlign(VAlign_Center)
		[
            Text(FText::Format(LOCTEXT("SingleRoundResult",
                "ROUND {0} COMPLETE  /  {1}  /  {2}  /  {3} SHOTS / {4} DIRECT HITS / {5} MISSES / {6}-{7} INCAP"),
                FText::AsNumber(Snapshot.Round), RoundWinnerLabel(Result.Winner), RoundEndReasonLabel(Result.EndReason),
                FText::AsNumber(Result.Projectiles), FText::AsNumber(Result.DirectHits),
                FText::AsNumber(Result.DirectMisses), FText::AsNumber(Result.VanguardIncapacitated),
                FText::AsNumber(Result.OppositionIncapacitated)), 10, Accent, true)
		];
		RowWidget->AddSlot().AutoWidth()[ActionButton(LOCTEXT("RestartSingleRound", "Restart match"), Selection, RestartSingleRoundHandler)];
	}
	return Surface(RowWidget, Panel, FMargin(12, 7));
}

TSharedRef<SWidget> BuildLayout(const FFieldMatchSnapshot& Snapshot, AFieldPlayerController* Controller,
	UFieldMatchSession* Session,
	const FOnClicked& ReadyHandler,
	const FOnClicked& RestartSingleRoundHandler,
	const FOnClicked& RefreshShopHandler,
	const FOnClicked& UpgradeHandler,
	const FOnClicked& TrenchHandler, const FOnClicked& WireHandler, const FOnClicked& AntiPersonnelMineHandler,
	const FOnClicked& AntiTankMineHandler, const FOnClicked& AirSupportHandler,
	TSharedPtr<STextBlock>* OutClockText)
{
    const AFieldGameMode* GameMode = Controller && Controller->GetWorld()
        ? Controller->GetWorld()->GetAuthGameMode<AFieldGameMode>() : nullptr;
    const bool bWatching = GameMode && GameMode->IsSingleRoundMode() &&
        Snapshot.Phase == EFieldMatchPhase::Spectating;
	return SNew(SOverlay).Visibility(EVisibility::SelfHitTestInvisible)
		+ SOverlay::Slot().Padding(12)
		[
			SNew(SVerticalBox).Visibility(EVisibility::SelfHitTestInvisible)
			+ SVerticalBox::Slot().AutoHeight()[StatusBar(Snapshot, OutClockText)]
			+ SVerticalBox::Slot().FillHeight(1).Padding(0, 8)
			[
				SNew(SHorizontalBox).Visibility(EVisibility::SelfHitTestInvisible)
				+ SHorizontalBox::Slot().FillWidth(0.19f)
				[BattalionList(Snapshot, Controller ? Controller->GetSelectedBattalionId() : FGuid(), Controller, GameMode)]
				+ SHorizontalBox::Slot().FillWidth(0.57f).VAlign(VAlign_Top)
				[bWatching ? SNullWidget::NullWidget : EquipmentShopPanel(Snapshot, Controller, RefreshShopHandler)]
				+ SHorizontalBox::Slot().FillWidth(0.24f)
				[bWatching && !Controller->GetSelectedBattalionId().IsValid() ? SNullWidget::NullWidget :
					BattalionDetails(Snapshot, Controller ? Controller->GetSelectedBattalionId() : FGuid(), Session, UpgradeHandler, GameMode)]
			]
			+ SVerticalBox::Slot().AutoHeight()[ActionBar(Snapshot, Session && Session->IsMatchComplete(), ReadyHandler, RestartSingleRoundHandler, TrenchHandler, WireHandler,
				AntiPersonnelMineHandler, AntiTankMineHandler, AirSupportHandler)]
		]
		+ SOverlay::Slot()
		[
			SNew(SOverlay).Visibility(EVisibility::HitTestInvisible)
			+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0, 0, 0, 75)
			[
				Surface(Text(LOCTEXT("MapControls", "WASD   Pan      /      Wheel   Zoom      /      Q E   Height"), 11, Ink),
					Panel, FMargin(12, 6))
			]
		];
}
}

AFieldHud::AFieldHud()
{
	PrimaryActorTick.bCanEverTick = false;
}

void AFieldHud::RefreshM2ObserverView()
{
    HandleMatchChanged();
}

void AFieldHud::BeginPlay()
{
	Super::BeginPlay();

	APlayerController* Controller = GetOwningPlayerController();
	ULocalPlayer* Player = Controller ? Controller->GetLocalPlayer() : nullptr;
	UGameViewportClient* Viewport = Player ? Cast<UGameViewportClient>(Player->GetViewportClient()) : nullptr;
	if (Viewport && GetNetMode() == NM_Standalone)
	{
		LocalPlayer = Player;
		ViewportClient = Viewport;
		FieldController = Cast<AFieldPlayerController>(Controller);
		if (FieldController.IsValid())
		{
			BattalionSelectionChangedHandle = FieldController->OnBattalionSelectionChanged().AddUObject(
				this, &ThisClass::HandleBattalionSelectionChanged);
		}
		if (AFieldGameMode* GameMode = GetWorld()->GetAuthGameMode<AFieldGameMode>())
		{
			MatchSession = GameMode->GetMatchSession();
			if (MatchSession.IsValid())
			{
				MatchChangedHandle = MatchSession->OnChanged().AddUObject(this, &ThisClass::HandleMatchChanged);
				ClockChangedHandle = MatchSession->OnClockChanged().AddUObject(this, &ThisClass::HandleClockChanged);
			}
		}

		const FFieldMatchSnapshot Snapshot = MatchSession.IsValid() ? MatchSession->GetSnapshot() : FFieldMatchSnapshot{};
		Layout = BuildLayout(Snapshot, FieldController.Get(), MatchSession.Get(), FOnClicked::CreateUObject(this, &ThisClass::HandleReadyClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleRestartSingleRoundClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleEquipmentShopRefreshClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleBattalionUpgradeClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleTrenchClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleWireClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleAntiPersonnelMineClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleAntiTankMineClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleAirSupportClicked), &ClockText);
		Viewport->AddViewportWidgetForPlayer(Player, Layout.ToSharedRef(), 0);
	}
}

void AFieldHud::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (MatchSession.IsValid())
	{
		MatchSession->OnChanged().Remove(MatchChangedHandle);
		MatchSession->OnClockChanged().Remove(ClockChangedHandle);
	}
	if (FieldController.IsValid())
	{
		FieldController->OnBattalionSelectionChanged().Remove(BattalionSelectionChangedHandle);
	}
	RemoveLayout();
	MatchSession.Reset();
	FieldController.Reset();
	Super::EndPlay(EndPlayReason);
}

void AFieldHud::DrawHUD()
{
	Super::DrawHUD();
	APlayerController* Controller = GetOwningPlayerController();
	if (Canvas && Controller && GetNetMode() != NM_Standalone)
	{
		const auto* PC = Cast<AFieldPlayerController>(Controller);
		if (!PC) return;
		const auto& V = PC->GetSeatView();
		const FString Status = V.bStarted ? FString::Printf(TEXT("%s | %s | %ds | %dx"),
			V.Side == 0 ? TEXT("Vanguard") : TEXT("Opposition"),
			V.Phase == EFieldMatchPhase::Deployment ? TEXT("Deploy") : V.Phase == EFieldMatchPhase::Spectating ? TEXT("Live") : TEXT("Final"), V.Seconds, V.Speed)
			: FString(TEXT("Waiting for both players"));
		DrawText(Status, FLinearColor::White, 30, 30, nullptr, 1.4f);
		DrawText(TEXT("Speed: 1 / 2 to propose or accept, 0 to decline"), FLinearColor::White, 30, 60);
		if (V.Proposal) DrawText(FString::Printf(TEXT("%s requested %dx"), V.Proposer == V.Side ? TEXT("You") : TEXT("Opponent"), V.Proposal), FLinearColor::Yellow, 30, 82);
		if (V.Result.bSummaryFinalized) DrawText(RoundWinnerLabel(V.Result.Winner).ToString(), FLinearColor::Yellow, 30, 110, nullptr, 1.5f);
		auto Dot = [this, Controller](FVector Location, FLinearColor Color)
		{
			FVector2D Screen;
			if (Controller->ProjectWorldLocationToScreen(Location, Screen)) DrawRect(Color, Screen.X-5, Screen.Y-5, 10, 10);
		};
		for (auto Pos : V.OwnPositions) Dot(Pos, FLinearColor(0.12f, .85f, 1.f));
		for (auto Pos : V.Contacts) Dot(Pos, FLinearColor(1.f, .3f, .15f));
		return;
	}
	if (!Canvas || !Controller || !MatchSession.IsValid())
	{
		return;
	}

	const FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
    if (Snapshot.RoundResult.bIsSet && Snapshot.Phase == EFieldMatchPhase::Settlement)
    {
        const FString ResultLine = FString::Printf(TEXT("ROUND RESULT  %s"), *RoundWinnerLabel(Snapshot.RoundResult.Winner).ToString());
        const FString ReasonLine = FString::Printf(TEXT("%s  |  %d STEPS  |  %d SHOTS  |  %d DIRECT HITS / %d MISSES"),
            *RoundEndReasonLabel(Snapshot.RoundResult.EndReason).ToString(), Snapshot.RoundResult.FixedSteps,
            Snapshot.RoundResult.Projectiles, Snapshot.RoundResult.DirectHits, Snapshot.RoundResult.DirectMisses);
        DrawText(ResultLine, FLinearColor(0.97f, 0.91f, 0.66f, 1.f), 32.f, 34.f, nullptr, 1.3f);
        DrawText(ReasonLine, FLinearColor(0.92f, 0.93f, 0.95f, 1.f), 32.f, 65.f, nullptr, 1.0f);
    }
    const AFieldGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AFieldGameMode>() : nullptr;
    if (GameMode && GameMode->IsSingleRoundMode() && GameMode->IsM2PresentationEnabled() &&
        Snapshot.Phase == EFieldMatchPhase::Spectating)
    {
        DrawM2Spectator(*GameMode, Snapshot);
    }
	const TArray<FFieldIntelSnapshot>& Markers = Snapshot.Phase == EFieldMatchPhase::Spectating
		? Snapshot.VisibleIntel : Snapshot.HistoricalIntel;
	const FLinearColor MarkerColor = Snapshot.Phase == EFieldMatchPhase::Spectating
		? Accent : FLinearColor(0.55f, 0.62f, 0.68f, 0.75f);
	const bool bShowFrontlineSample = Snapshot.Phase == EFieldMatchPhase::Deployment &&
		Snapshot.bDetailsAuthorized && Snapshot.bSampleMap && !(GameMode && GameMode->IsSingleRoundMode());
    if (Snapshot.bDetailsAuthorized && !Snapshot.bSampleMap)
    {
        for (int32 I = 1; I < Snapshot.OwnFrontEdges.Num(); I += 2)
        {
            FVector2D A, B;
            if (Controller->ProjectWorldLocationToScreen(Snapshot.OwnFrontEdges[I-1], A) &&
                Controller->ProjectWorldLocationToScreen(Snapshot.OwnFrontEdges[I], B))
                DrawLine(A.X, A.Y, B.X, B.Y, Accent, 3.f);
        }
    }
	if (bShowFrontlineSample)
	{
		DrawText(TEXT("SAMPLE FRONTLINE"), Accent, 32.f, 84.f);
		for (int32 Index = 1; Index < Snapshot.Frontline.Num(); ++Index)
		{
			FVector2D Previous;
			FVector2D Current;
			if (Controller->ProjectWorldLocationToScreen(Snapshot.Frontline[Index - 1], Previous) &&
				Controller->ProjectWorldLocationToScreen(Snapshot.Frontline[Index], Current))
			{
				DrawLine(Previous.X, Previous.Y, Current.X, Current.Y,
					FLinearColor(0.45f, 0.65f, 0.78f, 0.8f), 3.0f);
			}
		}
	}
	if (!GameMode || !GameMode->IsSingleRoundMode())
	{
		for (const FFieldIntelSnapshot& Marker : Markers)
		{
			FVector2D Screen;
			if (Controller->ProjectWorldLocationToScreen(Marker.Location, Screen))
			{
				const FLinearColor ContactColor = Marker.bLastKnown
					? FLinearColor(0.55f, 0.62f, 0.68f, 0.75f) : MarkerColor;
				DrawText(Marker.Label.ToString(), ContactColor, Screen.X, Screen.Y, nullptr, 1.1f);
			}
		}
	}
	if (Snapshot.bDetailsAuthorized || (GameMode && (GameMode->IsM2FullMapDebugEnabled() || GameMode->IsSingleRoundMode())))
	{
		for (const FFieldBattalionSnapshot& Battalion : Snapshot.Battalions)
		{
            if (GameMode && !GameMode->IsBattalionVisibleToObserver(Battalion.Id)) continue;
			FVector2D Screen;
			if (Controller->ProjectWorldLocationToScreen(Battalion.Location, Screen))
			{
				const AFieldPlayerController* FieldPC = Cast<AFieldPlayerController>(Controller);
				const bool bSelected = FieldPC && FieldPC->GetSelectedBattalionId() == Battalion.Id;
				const FLinearColor BattalionColor = bSelected ? Accent : Muted;
				const float Radius = bSelected ? 12.0f : 9.0f;
				const float Thickness = bSelected ? 3.0f : 2.0f;
				DrawLine(Screen.X - Radius, Screen.Y - Radius, Screen.X - Radius * 0.35f, Screen.Y - Radius, BattalionColor, Thickness);
				DrawLine(Screen.X - Radius, Screen.Y - Radius, Screen.X - Radius, Screen.Y - Radius * 0.35f, BattalionColor, Thickness);
				DrawLine(Screen.X + Radius * 0.35f, Screen.Y - Radius, Screen.X + Radius, Screen.Y - Radius, BattalionColor, Thickness);
				DrawLine(Screen.X + Radius, Screen.Y - Radius, Screen.X + Radius, Screen.Y - Radius * 0.35f, BattalionColor, Thickness);
				DrawLine(Screen.X - Radius, Screen.Y + Radius * 0.35f, Screen.X - Radius, Screen.Y + Radius, BattalionColor, Thickness);
				DrawLine(Screen.X - Radius, Screen.Y + Radius, Screen.X - Radius * 0.35f, Screen.Y + Radius, BattalionColor, Thickness);
				DrawLine(Screen.X + Radius * 0.35f, Screen.Y + Radius, Screen.X + Radius, Screen.Y + Radius, BattalionColor, Thickness);
				DrawLine(Screen.X + Radius, Screen.Y + Radius * 0.35f, Screen.X + Radius, Screen.Y + Radius, BattalionColor, Thickness);
				DrawRect(BattalionColor, Screen.X - 2.5f, Screen.Y - 2.5f, 5.0f, 5.0f);
				DrawText(Battalion.Name.ToString(), BattalionColor, Screen.X + Radius + 6.0f, Screen.Y - 8.0f, nullptr, 0.9f);
				DrawText(ConditionLabel(Battalion.Condition).ToString(),
					Battalion.Condition == EFieldUnitCondition::Critical ||
						Battalion.Condition == EFieldUnitCondition::Incapacitated
						? FLinearColor(1.0f, 0.45f, 0.35f) : BattalionColor,
					Screen.X + Radius + 6.0f, Screen.Y + 6.0f, nullptr, 0.85f);
			}
		}
	}
	if (const AFieldPlayerController* FieldPC = Cast<AFieldPlayerController>(Controller))
	{
		FVector TargetLocation;
		EFieldBattalionOrderType TargetType = EFieldBattalionOrderType::Defend;
		if (FieldPC->GetBattalionTargetPreview(TargetLocation, TargetType))
		{
			FVector2D Screen;
			if (Controller->ProjectWorldLocationToScreen(TargetLocation, Screen))
			{
				const FLinearColor PreviewColor = TargetType == EFieldBattalionOrderType::Defend
					? FLinearColor(0.30f, 0.91f, 0.67f, 0.96f)
					: FLinearColor(1.0f, 0.39f, 0.34f, 0.96f);
				const float Radius = 18.0f;
				DrawLine(Screen.X - Radius, Screen.Y - Radius, Screen.X - 5.0f, Screen.Y - Radius, PreviewColor, 3.0f);
				DrawLine(Screen.X - Radius, Screen.Y - Radius, Screen.X - Radius, Screen.Y - 5.0f, PreviewColor, 3.0f);
				DrawLine(Screen.X + 5.0f, Screen.Y - Radius, Screen.X + Radius, Screen.Y - Radius, PreviewColor, 3.0f);
				DrawLine(Screen.X + Radius, Screen.Y - Radius, Screen.X + Radius, Screen.Y - 5.0f, PreviewColor, 3.0f);
				DrawLine(Screen.X - Radius, Screen.Y + 5.0f, Screen.X - Radius, Screen.Y + Radius, PreviewColor, 3.0f);
				DrawLine(Screen.X - Radius, Screen.Y + Radius, Screen.X - 5.0f, Screen.Y + Radius, PreviewColor, 3.0f);
				DrawLine(Screen.X + 5.0f, Screen.Y + Radius, Screen.X + Radius, Screen.Y + Radius, PreviewColor, 3.0f);
				DrawLine(Screen.X + Radius, Screen.Y + 5.0f, Screen.X + Radius, Screen.Y + Radius, PreviewColor, 3.0f);
				const FText Label = TargetType == EFieldBattalionOrderType::Defend
					? LOCTEXT("DefendTargetPreview", "DEFEND POSITION") : LOCTEXT("AttackTargetPreview", "ATTACK POSITION");
				DrawText(Label.ToString(), PreviewColor, Screen.X + Radius + 8.0f, Screen.Y - 8.0f, nullptr, 0.9f);
			}
		}
	for (const FFieldBattalionOrderSnapshot& Committed : Snapshot.CommittedBattalionOrders)
	{
		if ((!Snapshot.bDetailsAuthorized && !(GameMode && GameMode->IsSingleRoundMode())) ||
			(GameMode && !GameMode->IsBattalionVisibleToObserver(Committed.BattalionId))) continue;
            FVector2D SavedScreen;
		if (!Controller->ProjectWorldLocationToScreen(Committed.TargetLocation, SavedScreen))
		{
			continue;
		}
		const FLinearColor SavedColor = Committed.Type == EFieldBattalionOrderType::Defend
			? FLinearColor(0.30f, 0.91f, 0.67f, 0.95f)
			: FLinearColor(1.0f, 0.39f, 0.34f, 0.95f);
		DrawLine(SavedScreen.X - 10.0f, SavedScreen.Y, SavedScreen.X + 10.0f, SavedScreen.Y, SavedColor, 2.0f);
		DrawLine(SavedScreen.X, SavedScreen.Y - 10.0f, SavedScreen.X, SavedScreen.Y + 10.0f, SavedColor, 2.0f);
		const FString SavedLabel = FString::Printf(TEXT("SAVED %s / %s"),
			Committed.Type == EFieldBattalionOrderType::Defend ? TEXT("DEFEND") : TEXT("ATTACK"),
			Committed.Tactic == EFieldBattalionTactic::Aggressive ? TEXT("AGGRESSIVE") : TEXT("CONSERVATIVE"));
		DrawText(SavedLabel, SavedColor, SavedScreen.X + 13.0f, SavedScreen.Y - 8.0f, nullptr, 0.8f);
	}
		for (const FFieldBattalionOrderSnapshot& Draft : Snapshot.DraftBattalionOrders)
		{
			if ((!Snapshot.bDetailsAuthorized && !(GameMode && GameMode->IsSingleRoundMode())) ||
				(GameMode && !GameMode->IsBattalionVisibleToObserver(Draft.BattalionId))) continue;
            FVector2D DraftScreen;
			if (!Controller->ProjectWorldLocationToScreen(Draft.TargetLocation, DraftScreen))
			{
				continue;
			}
			const FLinearColor DraftColor = Draft.Type == EFieldBattalionOrderType::Defend
				? FLinearColor(0.30f, 0.91f, 0.67f, 0.90f)
				: FLinearColor(1.0f, 0.39f, 0.34f, 0.90f);
			DrawLine(DraftScreen.X - 11.0f, DraftScreen.Y - 11.0f, DraftScreen.X + 11.0f, DraftScreen.Y - 11.0f, DraftColor, 2.0f);
			DrawLine(DraftScreen.X + 11.0f, DraftScreen.Y - 11.0f, DraftScreen.X + 11.0f, DraftScreen.Y + 11.0f, DraftColor, 2.0f);
			DrawLine(DraftScreen.X + 11.0f, DraftScreen.Y + 11.0f, DraftScreen.X - 11.0f, DraftScreen.Y + 11.0f, DraftColor, 2.0f);
			DrawLine(DraftScreen.X - 11.0f, DraftScreen.Y + 11.0f, DraftScreen.X - 11.0f, DraftScreen.Y - 11.0f, DraftColor, 2.0f);
			const FText Label = Draft.Type == EFieldBattalionOrderType::Defend
				? LOCTEXT("DefendDraftMarker", "DRAFT DEFEND") : LOCTEXT("AttackDraftMarker", "DRAFT ATTACK");
			DrawText(Label.ToString(), DraftColor, DraftScreen.X + 15.0f, DraftScreen.Y + 13.0f, nullptr, 0.8f);
		}
	}
	for (const FFieldSkillPreview& Preview : Snapshot.SkillPreviews)
	{
		if (Preview.bRemoved || (!Snapshot.bDetailsAuthorized && !(GameMode && GameMode->IsSingleRoundMode()))) continue;
		FVector2D Screen;
		if (Controller->ProjectWorldLocationToScreen(Preview.Location, Screen))
		{
			const bool bAirSupport = Preview.Type == EFieldSkillType::AirSupport;
			const FLinearColor PreviewColor = bAirSupport
				? FLinearColor(1.0f, 0.62f, 0.25f, 0.95f)
				: Accent;
			const float Left = Screen.X - 24.0f;
			const float Top = Screen.Y - 24.0f;
			const float Right = Screen.X + 24.0f;
			const float Bottom = Screen.Y + 24.0f;
			DrawLine(Left, Top, Right, Top, PreviewColor, 2.0f);
			DrawLine(Right, Top, Right, Bottom, PreviewColor, 2.0f);
			DrawLine(Right, Bottom, Left, Bottom, PreviewColor, 2.0f);
			DrawLine(Left, Bottom, Left, Top, PreviewColor, 2.0f);
			DrawLine(Screen.X - 7.0f, Screen.Y, Screen.X + 7.0f, Screen.Y, PreviewColor, 1.0f);
			DrawLine(Screen.X, Screen.Y - 7.0f, Screen.X, Screen.Y + 7.0f, PreviewColor, 1.0f);
			const bool bMaterializedWire = Preview.Type == EFieldSkillType::Wire &&
				HasMaterializedWireAt(GetWorld(), Preview.Location);
			const EMinePreviewPresentation MinePresentation =
				Preview.Type == EFieldSkillType::AntiPersonnelMine || Preview.Type == EFieldSkillType::AntiTankMine
					? FindMinePresentationById(GetWorld(), Preview.StableId) : EMinePreviewPresentation::Missing;
			const FLinearColor LabelColor = MinePresentation == EMinePreviewPresentation::Consumed
				? FLinearColor(0.60f, 0.42f, 0.26f, 0.95f) : PreviewColor;
			DrawText(SkillPreviewLabel(Preview.Type, bMaterializedWire, MinePresentation).ToString(), LabelColor,
				Left, Bottom + 5.0f, nullptr, 0.85f);
		}
	}
}

void AFieldHud::HandleMatchChanged()
{
	if (MatchSession.IsValid() && ViewportClient.IsValid() && LocalPlayer.IsValid())
	{
		RemoveLayout();
		Layout = BuildLayout(MatchSession->GetSnapshot(), FieldController.Get(), MatchSession.Get(), FOnClicked::CreateUObject(this, &ThisClass::HandleReadyClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleRestartSingleRoundClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleEquipmentShopRefreshClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleBattalionUpgradeClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleTrenchClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleWireClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleAntiPersonnelMineClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleAntiTankMineClicked),
			FOnClicked::CreateUObject(this, &ThisClass::HandleAirSupportClicked), &ClockText);
		ViewportClient->AddViewportWidgetForPlayer(LocalPlayer.Get(), Layout.ToSharedRef(), 0);
	}
}

void AFieldHud::HandleClockChanged()
{
	if (!ClockText.IsValid() || !MatchSession.IsValid())
	{
		return;
	}
	const int32 SecondsRemaining = MatchSession->GetSnapshot().SecondsRemaining;
	ClockText->SetText(FText::FromString(FString::Printf(TEXT("%02d:%02d"),
		SecondsRemaining / 60, SecondsRemaining % 60)));
}

void AFieldHud::HandleBattalionSelectionChanged(const FGuid BattalionId)
{
	(void)BattalionId;
	HandleMatchChanged();
}

FReply AFieldHud::HandleReadyClicked()
{
	if (MatchSession.IsValid())
	{
		MatchSession->Ready();
	}
	return FReply::Handled();
}

FReply AFieldHud::HandleRestartSingleRoundClicked()
{
	if (FieldController.IsValid())
	{
		FieldController->RestartSingleRound();
	}
	return FReply::Handled();
}

FReply AFieldHud::HandleTrenchClicked()
{
	if (MatchSession.IsValid()) MatchSession->BeginSkillSelection(EFieldSkillType::Trench);
	return FReply::Handled();
}

FReply AFieldHud::HandleWireClicked()
{
	if (MatchSession.IsValid()) MatchSession->BeginSkillSelection(EFieldSkillType::Wire);
	return FReply::Handled();
}

FReply AFieldHud::HandleAntiPersonnelMineClicked()
{
	if (MatchSession.IsValid()) MatchSession->BeginSkillSelection(EFieldSkillType::AntiPersonnelMine);
	return FReply::Handled();
}

FReply AFieldHud::HandleAntiTankMineClicked()
{
	if (MatchSession.IsValid()) MatchSession->BeginSkillSelection(EFieldSkillType::AntiTankMine);
	return FReply::Handled();
}

FReply AFieldHud::HandleAirSupportClicked()
{
	if (MatchSession.IsValid()) MatchSession->BeginSkillSelection(EFieldSkillType::AirSupport);
	return FReply::Handled();
}

FReply AFieldHud::HandleEquipmentShopRefreshClicked()
{
	if (FieldController.IsValid()) FieldController->RefreshEquipmentShop();
	return FReply::Handled();
}

FReply AFieldHud::HandleBattalionUpgradeClicked()
{
	if (MatchSession.IsValid() && FieldController.IsValid())
	{
		MatchSession->UpgradeBattalion(FieldController->GetSelectedBattalionId());
	}
	return FReply::Handled();
}

void AFieldHud::RemoveLayout()
{
	if (Layout.IsValid() && ViewportClient.IsValid() && LocalPlayer.IsValid())
	{
		ViewportClient->RemoveViewportWidgetForPlayer(LocalPlayer.Get(), Layout.ToSharedRef());
	}
	Layout.Reset();
	ClockText.Reset();
}

#undef LOCTEXT_NAMESPACE
