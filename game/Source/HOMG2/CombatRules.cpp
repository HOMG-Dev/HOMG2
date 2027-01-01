#include "CombatRules.h"
#include "Combat/CombatTypes.h"

FCombatRuleSet::FCombatRuleSet()
{
    // Shared starting loadouts. Heavy keeps the project's shoulder launcher.
    Heavy.Smokes=3;
    Heavy.Rockets=8;
    Heavy.PaceScale=.84;
    Heavy.SightScale=74.f/46.f;
    Heavy.SpareMagazines=1;
    Heavy.Weapon={100,9,16,9,6.2f,1.f/1.85f,2.4f,290.,.18f,.50f,.075f,16.8f,2.4f,.72f,1900.f};
}

FCombatRoleSpec FCombatRuleSet::ForRole(ECombatRole Role) const
{
    if(Role==ECombatRole::Heavy)return Heavy;
    if(Role==ECombatRole::Infantry)return Infantry;
    if(const auto* Spec=Specialists.Find(Role))return *Spec;
    auto Spec=Infantry;
    auto& W=Spec.Weapon;
    switch(Role)
    {
        case ECombatRole::Scout:
            Spec.SightScale=74.f/46.f; Spec.PaceScale=.94; Spec.Discipline=.8f; Spec.SpareMagazines=3;
            W={30,1,2,19,2.2f,1.f/.42f,.6f,150.,W.PauseMin,W.PauseMax,.16f,24.f,1.4f,.30f,6000.f};
            break;
        case ECombatRole::Medic:
            Spec.SightScale=44.f/46.f; Spec.TreatmentScale=.52f; Spec.Aggression=.35f; Spec.Smokes+=2;
            W.FireInterval=.128f; W.Damage=13.f; W.ReloadSeconds=2.2f; W.SpreadScale=1.f/1.15f; W.IdealRangeCm=1300.f;
            break;
        case ECombatRole::Support:
            Spec.SightScale=44.f/46.f; Spec.PaceScale=.92; Spec.SupplyMagazines=16;
            Spec.SupportWeight=1.6f; Spec.SpareMagazines=3;
            W.FireInterval=.12f; W.Damage=14.f; W.ReloadSeconds=2.f; W.SpreadScale=1.f/1.1f; W.IdealRangeCm=1400.f;
            break;
        default: break;
    }
    return Spec;
}

void UCombatRules::PostLoad()
{
    Super::PostLoad();
    // Old data assets serialized this specific factory preset because it
    // differed from the rifle defaults. Preserve hand-authored weapons.
    auto& Heavy=Rules.Heavy;
    const auto& W=Heavy.Weapon;
    if(W.Magazine==60 && W.BurstMin==6 && W.BurstMax==9 && W.ShotTicks==9 &&
       FMath::IsNearlyEqual(W.ReloadSeconds,4.2f) && FMath::IsNearlyEqual(W.SpreadScale,.73f) &&
       FMath::IsNearlyEqual(W.SuppressionScale,1.38f) && FMath::IsNearlyEqual(W.NearMissCm,440.) &&
       FMath::IsNearlyEqual(W.PauseMin,1.35f) && FMath::IsNearlyEqual(W.PauseMax,2.28f))
    {
        const auto Default=FCombatRuleSet{}.Heavy;
        Heavy.Weapon=Default.Weapon;
        if(FMath::IsNearlyEqual(Heavy.PaceScale,.86))Heavy.PaceScale=Default.PaceScale;
    }
}

FString UCombatRules::CheckRules() const
{
    const auto Within=[](double V,double Min,double Max){return FMath::IsFinite(V) && V>=Min && V<=Max;};
    const auto& S=Rules.Scenario;
    auto ValidSquad=[](const TArray<ECombatRole>& Squad)
    {
        return !Squad.IsEmpty() && !Squad.ContainsByPredicate([](ECombatRole R){return R>ECombatRole::Support;});
    };
    if(!ValidSquad(S.Blue) || !ValidSquad(S.Red))return TEXT("Invalid primary squad");
    for(const auto& Q:S.AdditionalSquads)
        if(Q.Team<0 || Q.Team>1 || Q.Commander<0 || !ValidSquad(Q.Members) || Q.Offset.ContainsNaN())
            return TEXT("Invalid additional squad");
    for(const auto& V:S.Vehicles)
        if(V.Team<0 || V.Team>1 || V.Role>ECombatVehicleRole::Supply || V.Spawn.ContainsNaN() ||
           !Within(V.Speed,1.,3500.) || !Within(V.Sight,50.,100000.) || V.Stores<0)return TEXT("Invalid support vehicle");
    if(!Within(S.InitialSeed,0,1000000000) || S.Wind.ContainsNaN() || S.Wind.Size()>10000. ||
       !Within(S.FirstShotSeconds,0,600) || !Within(S.SlotDelaySeconds,0,60) ||
       !Within(S.StaminaMin,0,100) || !Within(S.StaminaMax,S.StaminaMin,100))return TEXT("Invalid scenario settings");
    for(auto Kind:{ECombatRole::Infantry,ECombatRole::Heavy,ECombatRole::Scout,ECombatRole::Medic,ECombatRole::Support})
    {
        const auto Spec=Rules.ForRole(Kind);
        const auto* Role=&Spec;
        if(!Within(Role->SightScale,.1,5.) || !Within(Role->TreatmentScale,.1,5.) ||
           !Within(Role->Discipline,0,1) || !Within(Role->Aggression,0,1) || !Within(Role->SupportWeight,0,100) ||
           Role->SpareMagazines< -1 || Role->SupplyMagazines<0)return TEXT("Invalid soldier capability");
        const auto& W=Role->Weapon;
        if(!Within(W.FireInterval,0.,10.) || !Within(W.Damage,.01,1000) || !Within(W.SettleSeconds,.01,60.) ||
           !Within(W.SettleGain,0,1) || !Within(W.IdealRangeCm,10.,100000.) || !Within(W.Magazine,1,1000) || !Within(W.BurstMin,1,W.Magazine) || !Within(W.BurstMax,W.BurstMin,W.Magazine) ||
           !Within(W.ShotTicks,1,1200) || !Within(W.ReloadSeconds,.01,120) || !Within(W.SpreadScale,.01,10) ||
           !Within(W.SuppressionScale,0,10) || !Within(W.NearMissCm,0,10000) ||
           !Within(W.PauseMin,0,60) || !Within(W.PauseMax,W.PauseMin,60))return TEXT("Invalid weapon magazine, burst, timing or modifiers");
        if(!Within(Role->PaceScale,.05,5) || !Within(Role->Frags,0,100) || !Within(Role->Smokes,0,100) ||
           !Within(Role->Rockets,0,Kind==ECombatRole::Heavy?100:0))return TEXT("Invalid role speed or inventory");
    }
    const auto& A=Rules.Decisions;
    if(!Within(A.RadioDelay,0,10) || !Within(A.ReportRelay,0,30) || !Within(A.SightCm,100,100000) ||
       !Within(A.FullViewDegrees,10,360) || !Within(A.ScanBudget,1,1000) || !Within(A.HeatHalfLife,.1,120))
        return TEXT("Invalid perception or risk settings");
    if(!Within(A.ReactionMin,0.,10.) || !Within(A.ReactionMax,A.ReactionMin,10.) ||
       !Within(A.CloseAwarenessCm,0.,10000.) || !Within(A.VeteranMemorySeconds,.01,600.) ||
       !Within(A.VeteranRadioDelay,0.,10.) || !Within(A.CalmSuppression,0,100) ||
       !Within(A.BlindFireChance,0,1) || !Within(A.CoveredFragChance,0,1) || !Within(A.BurstSpacingSeconds,0,.5) ||
       !Within(A.BlindSuppression,0,100) || !Within(A.PeekDown,0,100) || !Within(A.PeekUp,0,A.PeekDown))
        return TEXT("Invalid combat perception or posture");
    for(float Modifier:{A.BaseSpread,A.SuppressedSpread,A.MovingSpread,A.UnsettledScale,A.CrouchSpreadScale,
        A.ProneSpreadScale,A.ProneSettleScale,A.BracedSpreadScale})
        if(!Within(Modifier,.0001,10.))return TEXT("Invalid stance or dispersion modifier");
    for(float Rate:{A.PerceptionHz,A.IdlePerceptionHz,A.ThinkHz,A.IdleThinkHz})
        if(!Within(Rate,.1,30.))return TEXT("Invalid combat update frequency");
    for(float Value:{A.CoverCommit,A.CoverSettle,A.CoverDwell,A.StallSeconds,A.DragBlockGrace,A.DragPathGrace})
        if(!Within(Value,.01,300.))return TEXT("Invalid tactical timing");
    for(float Value:{A.CoverSearchCm,A.BoundMaxCm,A.ExposedRunCm,A.OpenGroundCm,A.PositionMarginCm,A.RescueRangeCm,A.WalkSpeed,A.RunSpeed,A.StrafeSpeed})
        if(!Within(Value,1.,20000.))return TEXT("Invalid movement range or speed");
    if(!Within(Rules.ReviveHealth,1,100) || !Within(Rules.WoundTimeFactor,.01,1.) ||
       !Within(Rules.WoundHealthFactor,.01,1.))return TEXT("Invalid wound settings");
    if(!Within(A.MovementSteps,1,300) || !Within(A.MemorySeconds,.01,600) || !Within(A.FireWindow,.01,600) ||
       !Within(A.SearchSeconds,.01,600) || !Within(A.RetreatSuppression,0,100))return TEXT("Invalid AI decisions");
    if(!Within(Rules.TreatmentSeconds,.01,600) || !Within(Rules.RescueWindow,Rules.TreatmentSeconds+1.6,3600) ||
       !Within(Rules.DragSpeed,1,1000) || !Within(Rules.RepeatWoundSeconds,0,3600))return TEXT("Invalid RescueWindow, treatment or drag settings");
    return {};
}
