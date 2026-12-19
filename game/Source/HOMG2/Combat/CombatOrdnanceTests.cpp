#include "Combat/CombatBattle.h"

#if WITH_EDITOR
// Opt-in decision test. Use the real planner, inventory and release path. Isolate
// them from weapon fire by presenting known contacts on the open objective approach.
void ACombatBattleSimulation::RunSupportTest()
{
    using EA=ECombatAction;
    using EP=ECombatPayload;
    const auto Initial=Units;
    int32 Cases=0,Failures=0;
    auto Verify=[&](bool bPassed,const TCHAR* Label)
    {
        ++Cases;
        if(!bPassed)
        {
            ++Failures;
            UE_LOG(LogCombat,Error,TEXT("support_test failed: %s"),Label);
        }
    };
    bFastForward=true;
    auto& Q=Squads[0];
    auto Arrange=[&](float Now)
    {
        ClearOrdnance();
        Time=Now;
        Units=Initial;
        Q=FCombatSquad{};
        auto& Thrower=Units[3];
        Thrower.Action=EA::Hide;
        Thrower.Foot=RoutesRef().Ground(FVector(-2200,0,0));
        Thrower.Position.Slot=0;
        Thrower.Position.Hide=Thrower.Foot;
        Thrower.Position.bReady=true;
        auto& Ally=Units[0];
        Ally.Foot=RoutesRef().Ground(FVector(-1700,0,0));
        Ally.Action=EA::Bound;
        Ally.Move=FVector(260,0,0);
        Q.Contacts[0]={RoutesRef().Ground(FVector(500,0,0)),Time,7,true};
        Ally.Seen=Q.Contacts[0];
        Thrower.LastShot=Time;
    };
    auto Press=[&]()
    {
        auto& Ally=Units[0];
        Ally.RecordIncoming(7,Time-.1f,false);
        Ally.RecordIncoming(7,Time,false);
        Ally.Suppression=15.f;
        PlanSupport(0);
    };
    auto Release=[&]()
    {
        Time+=.9f;
        TickOrdnance();
    };
    auto Unspent=[&]()
    {
        const auto& F=Units[3];
        return !F.Throwing() && Projectiles.IsEmpty() &&
            F.Kit.Frags==4 && F.Kit.Smokes==3 && F.Kit.Rounds==3;
    };

    // Repeated decisions all the way to the final tick with a visible, isolated
    // enemy and friendly fire. Neither spending nor starting a throw is useful.
    Arrange(5.f);
    bool bHeld=true;
    for(;Time<Duration;Time+=.5f)
    {
        Units[3].LastShot=Time;
        Q.Contacts[0].Stamp=Time;
        Units[0].Seen=Q.Contacts[0];
        PlanSupport(0);
        bHeld&=Unspent();
    }
    Verify(bHeld,TEXT("quiet advance and own gunfire, including endgame"));

    Arrange(170.f);
    Units[0].RecordIncoming(7,Time,false);
    PlanSupport(0);
    Verify(Unspent(),TEXT("one near miss"));
    Arrange(170.f);
    Q.Contacts[0].bVisual=false;
    Press();
    Verify(Unspent(),TEXT("sound is not a visual fix"));
    Arrange(170.f);
    Q.Contacts[0].Stamp-=5.f;
    Press();
    Verify(Unspent(),TEXT("outdated report"));
    Arrange(170.f);
    for(auto& U:Units)if(U.Team==0)U.Kit.Smokes=0;
    Units[3].Kit.Smokes=1;
    Press();
    Verify(!Units[3].Throwing() && Units[3].Kit.Smokes==1,TEXT("last smoke still reserved late"));

    Arrange(170.f);
    Press();
    Verify(Units[3].Action==EA::ThrowSmoke,TEXT("exposed teammate under fire"));
    Units[0].Action=EA::Hide;
    Units[0].Move=FVector::ZeroVector;
    Release();
    Verify(Unspent(),TEXT("teammate reached cover before release"));

    Arrange(90.f);
    Press();
    Smoke.Add({Units[3].Pending.End,Time});
    Release();
    Verify(Unspent(),TEXT("other screen already forming"));

    Arrange(90.f);
    Press();
    Release();
    Verify(Projectiles.Num()==1 && Projectiles[0].Kind==EP::Smoke &&
        Units[3].Kit.Smokes==2,TEXT("confirmed screen spends one"));
    TickOrdnance();
    Verify(Units[3].Kit.Smokes==2,TEXT("no double spend"));

    Arrange(90.f);
    Units[0].Action=EA::Wounded;
    Units[0].Health=0;
    Units[0].DownAt=Time;
    Units[0].WoundSource=Q.Contacts[0].Last;
    Q.Casualty=0;
    Q.Helper=1;
    PlanSupport(0);
    Verify(Units[3].Action==EA::ThrowSmoke,TEXT("rescue needs screening"));
    Q.Casualty=Q.Helper=INDEX_NONE;
    Release();
    Verify(Unspent(),TEXT("rescue cancelled"));

    auto Cluster=[&](double X)
    {
        Arrange(90.f);
        Q.Contacts[0].Last=RoutesRef().Ground(FVector(X,0,0));
        Q.Contacts[1]={RoutesRef().Ground(FVector(X,170,0)),Time,8,true};
        PlanSupport(0);
    };
    Cluster(500.);
    Verify(Units[3].Action==EA::ThrowFrag,TEXT("two nearby contacts"));
    Q.Contacts[1].Last.X+=1600.;
    Release();
    Verify(Unspent(),TEXT("target group dispersed"));
    Cluster(500.);
    Units[1].Foot=Units[3].Pending.End;
    Release();
    Verify(Unspent(),TEXT("friendly entered blast area"));
    Cluster(3400.);
    Verify(Units[3].Action==EA::Launch,TEXT("heavy can use launcher"));
    Q.Contacts[0].bVisual=Q.Contacts[1].bVisual=false;
    Release();
    Verify(Unspent(),TEXT("launcher lost visual confirmation"));
    Cluster(500.);
    Release();
    Verify(Units[3].Kit.Frags==3 && Projectiles.Num()==1,TEXT("confirmed cluster spends one"));
    Arrange(Duration-.4f);
    Press();
    Verify(Unspent(),TEXT("insufficient time for effect"));
    ClearOrdnance();
    UE_LOG(LogCombat,Display,TEXT("support_test cases=%d failures=%d"),Cases,Failures);
}
#endif
