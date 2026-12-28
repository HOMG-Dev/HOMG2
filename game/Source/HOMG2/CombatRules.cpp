#include "CombatRules.h"
#include "Combat/CombatTypes.h"

FString UCombatRules::CheckRules() const
{
    const auto Within=[](double V,double Min,double Max){return FMath::IsFinite(V) && V>=Min && V<=Max;};
    const auto& S=Rules.Scenario;
    for(const auto* Squad:{&S.Blue,&S.Red})
    {
        if(Squad->Num()!=FCombatRoster::SquadSize)return TEXT("Scenario requires eight slots per squad");
        for(auto Role:*Squad)
            if(Role!=ECombatRole::Infantry && Role!=ECombatRole::Heavy)return TEXT("Unknown role in squad");
    }
    if(!Within(S.InitialSeed,0,1000000000) || S.Wind.ContainsNaN() || S.Wind.Size()>10000. ||
       !Within(S.FirstShotSeconds,0,600) || !Within(S.SlotDelaySeconds,0,60) ||
       !Within(S.StaminaMin,0,100) || !Within(S.StaminaMax,S.StaminaMin,100))return TEXT("Invalid scenario settings");
    for(const auto* Role:{&Rules.Infantry,&Rules.Heavy})
    {
        const auto& W=Role->Weapon;
        if(!Within(W.Magazine,1,1000) || !Within(W.BurstMin,1,W.Magazine) || !Within(W.BurstMax,W.BurstMin,W.Magazine) ||
           !Within(W.ShotTicks,1,1200) || !Within(W.ReloadSeconds,.01,120) || !Within(W.SpreadScale,.01,10) ||
           !Within(W.SuppressionScale,0,10) || !Within(W.NearMissCm,0,10000) ||
           !Within(W.PauseMin,0,60) || !Within(W.PauseMax,W.PauseMin,60))return TEXT("Invalid weapon magazine, burst, timing or modifiers");
        if(!Within(Role->PaceScale,.05,5) || !Within(Role->Frags,0,100) || !Within(Role->Smokes,0,100) ||
           !Within(Role->Rockets,0,Role==&Rules.Heavy?100:0))return TEXT("Invalid role speed or inventory");
    }
    const auto& A=Rules.Decisions;
    if(!Within(A.MovementSteps,1,300) || !Within(A.MemorySeconds,.01,600) || !Within(A.FireWindow,.01,600) ||
       !Within(A.SearchSeconds,.01,600) || !Within(A.RetreatSuppression,0,100))return TEXT("Invalid AI decisions");
    if(!Within(Rules.TreatmentSeconds,.01,600) || !Within(Rules.RescueWindow,Rules.TreatmentSeconds+1.6,3600) ||
       !Within(Rules.DragSpeed,1,1000) || !Within(Rules.RepeatWoundSeconds,0,3600))return TEXT("Invalid RescueWindow, treatment or drag settings");
    return {};
}
