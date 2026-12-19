#include "Combat/CombatBattle.h"
#include "Components/SkeletalMeshComponent.h"
#if WITH_EDITOR

// Opt-in real-time test. Use the same road, static cover survey, physics assets
// and rescue decisions as the game. Only the starting positions and hits are scripted.
void ACombatBattleSimulation::EvacuationTestTick()
{
    auto& Patient=Units[0];
    auto& Medic=Units[1];
    auto& Fatality=Units[2];
    auto& Blue=Squads[0];
    static const bool TestDeadline=FParse::Param(FCommandLine::Get(),TEXT("CombatRescueWindowTest"));
    if(SimFrame==4)
    {
        for(auto& Unit:Units)SetAction(Unit,ECombatAction::Look);
        Patient.Foot=RoutesRef().Ground(FVector(-810,70,0));
        Medic.Foot=RoutesRef().Ground(FVector(-1040,580,0));
        Fatality.Foot=RoutesRef().Ground(FVector(-1730,-150,0));
        Fatality.Path={RoutesRef().Ground(FVector(-630,-150,0))};
        SetAction(Fatality,ECombatAction::Move);
        UE_LOG(LogCombat,Display,TEXT("evac_test road=%d"),RoutesRef().Road(Patient.Foot));
    }
    if(SimFrame==ClockHz*2)
    {
        const FVector Source(7600,150,0);
        Fatality.LastHelped=Time-5.f;
        Fatality.Health=0;
        DownFighter(Fatality,Source);
        Patient.Health=0;
        DownFighter(Patient,Source);
        if(TestDeadline)
        {
            // Leave one patient unattended. Delay the other rescue beyond the previous deadline.
            Units[7].Health=0;
            DownFighter(Units[7],Source);
            Patient.RetryRescueAt=Time+30.f;
        }
    }
    AssignRescue(0);
    if(Blue.Helper>=0)Decide(Units[Blue.Helper]);
    if(Medic.Action==ECombatAction::Drag && Time-Blue.Evac.Started>1.f &&
        FParse::Param(FCommandLine::Get(),TEXT("CombatDropTest")))
    {
        Medic.LastHelped=Time-5.f;
        Medic.Health=0;
        DownFighter(Medic,FVector(6000,0,0));
    }
    for(const int32 Id:{0,1,2})
    {
        const auto* Fig=Figures[Id].Get();
        const FVector P=Fig->DragAnchor();
        const FVector Head=Fig->Body->GetSocketLocation(TEXT("head"));
        UE_LOG(LogCombat,Display,TEXT("phys %.2f %d %s %d %d %.1f %.1f %.1f %.1f %.1f %.1f %.1f %d"),
            Time,Id,Units[Id].Label(),Fig->Body->IsSimulatingPhysics(TEXT("spine_03")),Fig->IsHeld(),
            P.X,P.Y,P.Z,Head.Z,Units[Id].Foot.X,Units[Id].Foot.Y,FVector::Dist2D(P,Units[Id].Foot),RoutesRef().Road(RoutesRef().Ground(P)));
    }
    if(TestDeadline && (SimFrame==ClockHz*62 || SimFrame==ClockHz*62+ClockHz/5))
    {
        const bool ExpectedDead=SimFrame>ClockHz*62;
        if(Units[7].bDead!=ExpectedDead || !Patient.Active() || Patient.LastHelped<32.f)
            UE_LOG(LogCombat,Error,TEXT("Unexpected rescue deadline or delayed treatment failed"));
        UE_LOG(LogCombat,Display,TEXT("rescue_window elapsed=%.2f dead=%d revived_after=%.2f"),
            Time-Units[7].DownAt,Units[7].bDead,Patient.LastHelped-Patient.DownAt);
    }
    if(Time>=(TestDeadline?62.2f:24.f) && !FParse::Param(FCommandLine::Get(),TEXT("CombatRecord")))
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
