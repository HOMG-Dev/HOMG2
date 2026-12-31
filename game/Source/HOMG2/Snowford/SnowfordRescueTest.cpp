#include "Combat/CombatBattle.h"
#include "Components/SkeletalMeshComponent.h"
#if WITH_EDITOR

// Opt-in real-time test. Use the same road, static cover survey, physics assets
// and rescue decisions as the game. Only the starting positions and hits are scripted.
void ACombatBattleSimulation::EvacuationTestTick()
{
    auto& Patient=State.Units[0];
    auto& Medic=State.Units[1];
    auto& Fatality=State.Units[2];
    auto& Blue=State.Squads[0];
    static const bool TestDeadline=FParse::Param(FCommandLine::Get(),TEXT("CombatRescueWindowTest"));
    if(State.SimFrame==4)
    {
        for(auto& Unit:State.Units)SetAction(Unit,ECombatAction::Look);
        // Both scripted hits now occur during a genuine crossing. Starting
        // the actors idle on the road would immediately send them to safety.
        Medic.Foot=RoutesRef().Ground(FVector(-1220,690,0));
        auto Cross=[&](FCombatFighter& U,double X,double Y)
        {
            U.Foot=RoutesRef().Ground(FVector(X,Y,0));
            U.Position=U.LastCover={};
            const auto& Map=RoutesRef();
            double Best=MAX_dbl;
            for(int I=0;I<Map.Cover.Num();++I)
            {
                const auto& Post=Map.Cover[I];
                const auto P=Post.Foot;
                const double D=FVector::Dist2D(P,FVector(X,-920.,0.));
                const FVector Watch=P-Post.Normal*6000.;
                if(P.Y> -535. || D>=Best || Map.Road(P) || !Map.CanPass(U.Foot,P) || !Map.Sheltered(P,Watch))continue;
                Best=D; U.Position={I,P,P,{Watch},false};
            }
            U.Path={U.Position.Hide}; U.Step=0; U.FinalGoal=U.Path[0];
            U.Seen={FVector(7600,150,0),State.Time,7,true};
            if(PlanCrossing(U))
            {
                FVector Screen;
                for(int I=0;I<3 && !CrossingProtected(U,Screen) && Screen!=U.Foot;++I)
                    State.Smoke.Add({Screen,State.Time-3.f});
            }
            SetAction(U,ECombatAction::Move);
        };
        Cross(Patient,-810.,920.);
        Cross(Fatality,-1730.,780.);
    }
    if(State.SimFrame==ClockHz*2)
    {
        UE_LOG(LogCombat,Display,TEXT("evac_test road=%d"),RoutesRef().Road(Patient.Foot));
        const FVector Source(7600,150,0);
        Fatality.LastHelped=State.Time-5.f;
        Fatality.Health=0;
        DownFighter(Fatality,Source);
        Patient.Health=0;
        DownFighter(Patient,Source);
        if(TestDeadline)
        {
            // Leave one patient unattended. Delay the other rescue beyond the previous deadline.
            State.Units[7].Health=0;
            DownFighter(State.Units[7],Source);
            Patient.RetryRescueAt=State.Time+30.f;
        }
    }
    AssignRescue(0);
    if(Blue.Helper>=0)Decide(State.Units[Blue.Helper]);
    if(Medic.Action==ECombatAction::Drag && State.Time-Blue.Evac.Started>1.f &&
        FParse::Param(FCommandLine::Get(),TEXT("CombatDropTest")))
    {
        Medic.LastHelped=State.Time-5.f;
        Medic.Health=0;
        DownFighter(Medic,FVector(6000,0,0));
    }
    for(const int32 Id:{0,1,2})
    {
        const auto* Fig=Figures[Id].Get();
        const FVector P=Fig->DragAnchor();
        const FVector Head=Fig->Body->GetSocketLocation(TEXT("head"));
        UE_LOG(LogCombat,Display,TEXT("phys %.2f %d %s %d %d %.1f %.1f %.1f %.1f %.1f %.1f %.1f %d"),
            State.Time,Id,State.Units[Id].Label(),Fig->Body->IsSimulatingPhysics(TEXT("spine_03")),Fig->IsHeld(),
            P.X,P.Y,P.Z,Head.Z,State.Units[Id].Foot.X,State.Units[Id].Foot.Y,FVector::Dist2D(P,State.Units[Id].Foot),RoutesRef().Road(RoutesRef().Ground(P)));
    }
    const int DeadlineTick=FMath::RoundToInt((2.f+State.Rules.RescueWindow)*ClockHz);
    if(TestDeadline && (State.SimFrame==DeadlineTick || State.SimFrame==DeadlineTick+ClockHz/5))
    {
        const bool ExpectedDead=State.SimFrame>DeadlineTick;
        if(State.Units[7].bDead!=ExpectedDead || !Patient.Active() || Patient.LastHelped<32.f)
            UE_LOG(LogCombat,Error,TEXT("Unexpected rescue deadline or delayed treatment failed"));
        UE_LOG(LogCombat,Display,TEXT("rescue_window elapsed=%.2f dead=%d revived_after=%.2f"),
            State.Time-State.Units[7].DownAt,State.Units[7].bDead,Patient.LastHelped-Patient.DownAt);
    }
    if(State.Time>=(TestDeadline?State.Rules.RescueWindow+2.2f:State.Rules.TreatmentSeconds+20.f) && !FParse::Param(FCommandLine::Get(),TEXT("CombatRecord")))
    {
        ResetEncounter();
        for(const auto& Fig:Figures)
            if(Fig->IsHeld() || Fig->IsRagdoll() || Fig->Body->IsSimulatingPhysics(TEXT("spine_03")))
                UE_LOG(LogCombat,Error,TEXT("Physics still active after reset"));
        UE_LOG(LogCombat,Display,TEXT("evac_test reset"));
        bEvacTest=false;
        FPlatformMisc::RequestExit(false);
    }
}
#endif
