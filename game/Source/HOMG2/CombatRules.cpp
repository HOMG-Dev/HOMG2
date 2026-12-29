#include "CombatRules.h"
#include "Combat/CombatTypes.h"

FCombatRoleSpec FCombatRuleSet::ForRole(ECombatRole Role) const
{
    if(Role==ECombatRole::Heavy)return Heavy;
    if(Role==ECombatRole::Infantry)return Infantry;
    if(const auto* Spec=Specialists.Find(Role))return *Spec;
    auto Spec=Infantry;
    switch(Role)
    {
        case ECombatRole::Scout: Spec.SightScale=1.22f; Spec.PaceScale*=1.08; Spec.Discipline=.8f; break;
        case ECombatRole::Medic: Spec.TreatmentScale=.65f; Spec.Aggression=.35f; Spec.Smokes+=2; break;
        case ECombatRole::Support: Spec.SupplyMagazines=16; Spec.SupportWeight=1.6f; break;
        default: break;
    }
    return Spec;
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
        if(!Within(W.Magazine,1,1000) || !Within(W.BurstMin,1,W.Magazine) || !Within(W.BurstMax,W.BurstMin,W.Magazine) ||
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
    if(!Within(A.MovementSteps,1,300) || !Within(A.MemorySeconds,.01,600) || !Within(A.FireWindow,.01,600) ||
       !Within(A.SearchSeconds,.01,600) || !Within(A.RetreatSuppression,0,100))return TEXT("Invalid AI decisions");
    if(!Within(Rules.TreatmentSeconds,.01,600) || !Within(Rules.RescueWindow,Rules.TreatmentSeconds+1.6,3600) ||
       !Within(Rules.DragSpeed,1,1000) || !Within(Rules.RepeatWoundSeconds,0,3600))return TEXT("Invalid RescueWindow, treatment or drag settings");
    return {};
}
