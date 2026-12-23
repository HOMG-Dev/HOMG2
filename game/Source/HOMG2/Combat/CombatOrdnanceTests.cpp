#include "Combat/CombatBattle.h"
#include "Combat/CombatGround.h"

#if WITH_EDITOR
#include "Components/BoxComponent.h"
#include "Engine/World.h"

// Opt-in decision test. Use the real planner, inventory and release path. Isolate
// them from weapon fire by presenting known contacts on the open objective approach.
bool ACombatBattleSimulation::RunSupportTest()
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
            F.Kit.Frags==4 && F.Kit.Smokes==3 && F.Kit.Rounds==8;
    };

    Verify(Units.Num()==FCombatRoster::Total && CountActive(0)==8 && CountActive(1)==8,
        TEXT("eight soldiers on each side"));
    for(int32 Side=0;Side<2;++Side)
    {
        int32 Heavies=0;
        for(const auto& F:Units)if(F.Team==Side && F.Kit.IsHeavy())++Heavies;
        const int32 NewId=FCombatRoster::SoldierId(Side,7);
        Verify(Heavies==2 && Units.IsValidIndex(NewId) && Units[NewId].Kit.IsHeavy() &&
            Units[NewId].Team==Side && Units[NewId].Number==7,
            TEXT("second heavy appended without replacing existing infantry"));
    }
    Verify(Units[0].Team==0 && Units[7].Team==1 && Units[3].Kit.IsHeavy() && Units[10].Kit.IsHeavy(),
        TEXT("original formation and soldier identities retained"));

    const auto RifleKit=FCombatLoadout::For(ECombatRole::Infantry);
    auto HeavyKit=FCombatLoadout::For(ECombatRole::Heavy);
    Verify(RifleKit.Frags==4 && RifleKit.Smokes==2 && RifleKit.Remaining(EP::RPG)==0,
        TEXT("infantry carries four frags and two smoke canisters"));
    Verify(HeavyKit.Frags==4 && HeavyKit.Smokes==3 && HeavyKit.Rounds==8,
        TEXT("heavy carries eight RPG rounds alongside existing grenades"));
    bool SpentAll=true;
    for(int I=0;I<8;++I)SpentAll&=HeavyKit.Spend(EP::RPG);
    Verify(SpentAll && HeavyKit.Rounds==0 && !HeavyKit.Spend(EP::RPG),
        TEXT("eight shots exhaust RPG inventory"));

    // Repeated decisions beyond the old three-minute limit with a visible, isolated
    // enemy and friendly fire. Neither spending nor starting a throw is useful.
    Arrange(5.f);
    bool bHeld=true;
    for(;Time<360.f;Time+=.5f)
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
    Q.Contacts[0].Stamp-=19.f;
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
        if(X>1000.)Units[0].Foot.Y+=350.; // leave a clear RPG launch lane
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
    Verify(Units[3].Action==EA::Launch,TEXT("heavy can use RPG"));
    Q.Contacts[0].bVisual=Q.Contacts[1].bVisual=false;
    Release();
    Verify(Unspent(),TEXT("RPG lost visual confirmation"));
    Cluster(500.);
    Release();
    Verify(Units[3].Kit.Frags==3 && Projectiles.Num()==1,TEXT("confirmed cluster spends one"));
    Verify(FMath::IsNearlyEqual(Units[3].NextThrow-Time,3.2f,.001f) && FMath::IsNearlyEqual(Q.NextAttack-Time,1.2f,.001f),
        TEXT("shorter grenade and squad attack cooldowns"));
    // A single visually confirmed firing position is enough while stocked.
    auto FirePosition=[&](bool Peek)
    {
        Arrange(90.f);
        auto& Heavy=Units[3];
        Units[0].Foot.Y+=350.;
        Q.Contacts[0].Last=RoutesRef().Ground(FVector(3400.,0,0));
        Q.ObservedFire[0]=Q.Contacts[0];
        if(Peek)
        {
            Heavy.Position.Fire=Heavy.Foot;
            Heavy.Position.Hide.Y+=110.;
            Heavy.Position.Watch=Q.Contacts[0];
            Heavy.ExposeUntil=Time+1.5f;
            Heavy.Action=EA::Aim;
        }
    };
    FirePosition(false);
    PlanSupport(0);
    Verify(Units[3].Action==EA::Launch,TEXT("observed hostile burst warrants a single-target RPG"));
    Release();
    Verify(Units[3].Kit.Rounds==7 && Projectiles.Num()==1,TEXT("confirmed RPG spends exactly one"));
    Verify(FMath::IsNearlyEqual(Units[3].NextThrow-Time,2.15f,.001f) &&
        FMath::IsNearlyEqual(Q.NextAttack-Time,.55f,.001f),TEXT("RPG follow-up does not block the second heavy"));
    FirePosition(false);
    Q.ObservedFire[0].Stamp-=10.f;
    PlanSupport(0);
    Verify(Units[3].Action==EA::Launch,
        TEXT("a confirmed enemy area can receive proactive RPG fire from cover"));
    FirePosition(false);
    Units[3].Kit.Rounds=1;
    PlanSupport(0);
    Verify(!Units[3].Throwing() && Units[3].Kit.Rounds==1,TEXT("reserve last rocket for urgent support or group"));
    FirePosition(true);
    PlanSupport(0);
    Verify(Units[3].Pending.bFromPeek && Units[3].Action==EA::Launch,TEXT("RPG can use an existing firing step"));
    Release();
    Time+=.5f;
    TickOrdnance();
    Verify(Units[3].Kit.Rounds==7 && Units[3].Action==EA::Retract &&
        Units[3].HasRoute() && Units[3].FinalGoal==Units[3].Position.Hide,TEXT("return to cover after RPG"));
    FirePosition(true);
    Q.ObservedFire[0]=FCombatContact{};
    PlanSupport(0);
    Verify(Units[3].Action==EA::Launch,TEXT("stocked heavy proactively attacks its acquired visual target"));
    Release();
    Verify(Units[3].Kit.Rounds==7 && Projectiles.Num()==1,TEXT("acquired-target rocket survives the release recheck"));

    Arrange(90.f);
    auto& Grenadier=Units[1];
    Grenadier.Action=EA::Aim;
    Grenadier.Foot=RoutesRef().Ground(FVector(-2200.,-350.,0));
    Grenadier.Position.Slot=1;Grenadier.Position.bReady=true;
    Grenadier.Position.Fire=Grenadier.Foot;
    Grenadier.Position.Hide=Grenadier.Foot-FVector(0,110.,0);
    Grenadier.Position.Watch=Q.Contacts[0];
    Grenadier.ExposeUntil=Time+.2f;
    PlanSupport(0);
    Verify(Grenadier.Action==EA::ThrowFrag && Grenadier.Pending.bFromPeek,
        TEXT("stocked infantry can throw a grenade at a freshly acquired close target"));
    Time+=.70f;
    TickOrdnance();
    Verify(Grenadier.Kit.Frags==3 && Projectiles.Num()==1,
        TEXT("proactive grenade releases once from its existing firing step"));

    FirePosition(true);
    Units[3].ExposeUntil=Time+.2f;
    PlanSupport(0);
    Verify(Units[3].Action==EA::Launch && Units[3].ExposeUntil>=Units[3].Pending.Release,
        TEXT("short firing step can commit enough time for RPG windup"));
    Release();
    Verify(Units[3].Kit.Rounds==7 && Projectiles.Num()==1,TEXT("short firing-step RPG actually releases"));

    FirePosition(true);
    Q.ObservedFire[0]=FCombatContact{};
    Units[3].BurstTarget=Q.Contacts[0];
    StartBurst(Units[3],EA::CoverFire);
    Verify(Units[3].Action==EA::Launch && Units[3].Burst==0,
        TEXT("launcher choice precedes the machine-gun burst between squad ticks"));
    Release();
    Verify(Units[3].Kit.Rounds==7 && Projectiles.Num()==1,
        TEXT("priority launch still completes the normal release recheck"));
    FirePosition(true);
    Q.ObservedFire[0]=FCombatContact{};
    Units[3].Kit.Rounds=1;
    Units[3].BurstTarget=Q.Contacts[0];
    StartBurst(Units[3],EA::CoverFire);
    Verify(Units[3].Firing() && Units[3].Kit.Rounds==1,
        TEXT("normal gunfire remains available when the rocket is reserved"));
    FirePosition(true);
    Units[3].BurstTarget=Q.Contacts[0];
    Units[0].Foot.Y=0.;
    StartBurst(Units[3],EA::CoverFire);
    Verify(!Units[3].Throwing() && Units[3].Kit.Rounds==8,
        TEXT("launcher priority cannot bypass a friendly crossing the ray"));

    // Isolate range/coordination from the village's intervening buildings.
    // The real world sweep still runs against this temporary flat test surface.
    const FVector RangeOrigin(500000.,500000.,0);
    auto* RangeFloor=NewObject<UBoxComponent>(this);
    RangeFloor->SetBoxExtent(FVector(19000.,12500.,40.));
    RangeFloor->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    RangeFloor->SetCollisionResponseToAllChannels(ECR_Ignore);
    RangeFloor->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
    RangeFloor->SetCanEverAffectNavigation(false);
    RangeFloor->SetWorldLocation(RangeOrigin+FVector(15000.,0,-40.));
    RangeFloor->RegisterComponent();
    auto OpenFirePosition=[&]()
    {
        FirePosition(false);
        auto& F=Units[3];
        F.Foot=F.Position.Hide=RangeOrigin;
        Q.Contacts[0].Last=RangeOrigin+FVector(5600.,0,0);
        Q.ObservedFire[0]=Q.Contacts[0];
    };
    OpenFirePosition();
    Q.Contacts[0].Last=RangeOrigin+FVector(22000.,0,0);
    Q.ObservedFire[0]=Q.Contacts[0];
    PlanSupport(0);
    Verify(Units[3].Action==EA::Launch && FVector::Dist2D(Units[3].Foot,Units[3].Pending.End)>19000.,
        TEXT("RPG covers confirmed fire beyond the former 190 metre limit"));

    if(Units[3].Throwing())
    {
        auto Probe=Units[3].Pending;
        Verify(IntegrateProjectile(Probe,Probe.Flight+.02f,true) &&
            FVector::Dist2D(Probe.Position,Units[3].Pending.End)<120. &&
            Probe.RocketAim.IsSet() && Probe.ReservedArea().Equals(Q.Contacts[0].Last,.2) &&
            FVector::Dist2D(Probe.End,Probe.ReservedArea())>1.,
            TEXT("clear ground preserves both the intended report and the separate physical intercept"));
    }
    else Verify(false,TEXT("missing long-range launch to test physical ground impact"));
    auto SecondHeavy=[&]()
    {
        auto& F=Units[FCombatRoster::SoldierId(0,7)];
        F.Action=EA::Hide;
        F.Foot=RoutesRef().Ground(Units[3].Foot+FVector(0,350,0));
        F.Position.Slot=1;
        F.Position.Hide=F.Foot;
        F.Position.bReady=true;
        return F.Id;
    };
    // A miss well past the old 34 m cap must remain a straight, physical
    // shot and respect a friendly standing near its scattered impact.
    OpenFirePosition();
    FCombatThrow WideShot;
    WideShot.Kind=EP::RPG;
    WideShot.Owner=3;
    WideShot.RocketAim=RangeOrigin+FVector(13000.,0.,0.);
    WideShot.End=WideShot.ReservedArea()+FVector(0.,6200.,WideShot.Radius()-.12);
    WideShot.Launch(RangeOrigin+FVector(91.,0.,147.),0.f,GetWorld()->GetGravityZ());
    auto WideProbe=WideShot;
    Verify(AlliesSafe(WideShot) && ClearArc(WideShot) &&
        IntegrateProjectile(WideProbe,WideShot.Fuse,true) &&
        FVector::Dist2D(WideProbe.Position,WideProbe.ReservedArea())>6000. &&
        FVector::Dist2D(WideProbe.Position,WideProbe.End)<150.,
        TEXT("a physical impact beyond 50 m stays separate from its frozen report"));
    Units[0].Foot=WideShot.End+FVector(0.,760.,0.);
    Verify(!AlliesSafe(WideShot),TEXT("a friendly at a distant miss still prevents release"));

    OpenFirePosition();
    const int32 OtherHeavy=SecondHeavy();
    PlanSupport(0);
    PlanSupport(0);
    Verify(Units[3].Action==EA::Launch && !Units[OtherHeavy].Throwing(),
        TEXT("two heavies do not duplicate a reserved impact area"));

    OpenFirePosition();
    SecondHeavy();
    // Both sectors stay outside the short-range safety band even after
    // dispersion, so this specifically tests concurrent launcher reservations.
    Q.Contacts[1]={RangeOrigin+FVector(10500.,1200.,0),Time,8,true};
    Q.ObservedFire[1]=Q.Contacts[1];
    Units[3].Order.Kind=ECombatOrder::Attack;
    Units[3].Order.Anchor=Q.Contacts[0].Last;
    PlanSupport(0);
    PlanSupport(0);
    Verify(Units[3].Action==EA::Launch && Units[OtherHeavy].Action==EA::Launch &&
        Units[3].Pending.Beneficiary!=Units[OtherHeavy].Pending.Beneficiary,
        TEXT("two heavies prepare concurrent RPG strikes on distinct fire positions"));
    Q.Contacts[2]={RangeOrigin+FVector(2700.,-1200,0),Time,9,true};
    Q.ObservedFire[2]=Q.Contacts[2];
    auto& Third=Units[1];
    Third.Foot=RangeOrigin+FVector(0,-350.,0);
    Third.Position.Slot=2;Third.Position.Hide=Third.Foot;Third.Position.bReady=true;
    Third.Action=EA::Hide;
    PlanSupport(0);
    Verify(!Third.Throwing(),TEXT("two support reservations leave the rest of the squad covering"));
    Release();
    Verify(Units[3].Kit.Rounds==7 && Units[OtherHeavy].Kit.Rounds==7 && Projectiles.Num()==2,
        TEXT("both concurrent rockets release and consume their own ammunition"));
    auto OpenPeek=[&]()
    {
        OpenFirePosition();
        auto& F=Units[3];
        F.Action=EA::Aim;
        F.Position.Fire=F.Foot;
        F.Position.Hide.Y-=110.;
        F.Position.Watch=Q.Contacts[0];
        F.ExposeUntil=Time+1.5f;
    };
    // Contact age is tested with open ground on both sides of the report.
    OpenPeek();
    Q.Contacts[0].Stamp=Time-3.f;
    Q.ObservedFire[0]=FCombatContact{};
    PlanSupport(0);
    Verify(Units[3].Action==EA::Launch,
        TEXT("a ducking target can still receive fire at its recently observed area"));
    Release();
    Verify(Units[3].Kit.Rounds==7 && Projectiles.Num()==1,
        TEXT("a brief loss of visual contact does not cancel a committed area shot"));
    OpenPeek();
    Q.Contacts[0].Stamp=Time-6.1f;
    Q.ObservedFire[0]=FCombatContact{};
    PlanSupport(0);
    Verify(Unspent(),TEXT("unobscured stale area reports expire"));

    // Isolate the ammunition decision from village geometry. With a wide
    // miss a safe report on the street may legitimately point at a facade.
    OpenPeek();
    Q.ObservedFire[0]=FCombatContact{};
    Units[3].Kit.Rounds=2;
    Units[3].BurstTarget=Q.Contacts[0];
    StartBurst(Units[3],EA::CoverFire);
    Verify(Units[3].Action==EA::Launch,
        TEXT("the penultimate rocket can attack an acquired visual target"));
    Release();
    Verify(Units[3].Kit.Rounds==1 && Projectiles.Num()==1,
        TEXT("proactive fire retains the final rocket as reserve"));

    OpenPeek();
    Q.Contacts[0].Stamp=Q.ObservedFire[0].Stamp=Time-1.f;
    Smoke.Add({RangeOrigin+FVector(2800.,0,0),Time-3.f});
    const FVector SmokeViewStart=Units[3].Foot+FVector(0,0,143);
    const FVector SmokeViewEnd=Q.Contacts[0].Last+FVector(0,0,100);
    PlanSupport(0);
    Verify(Obscuration(Units[3].Foot+FVector(0,0,143),Q.Contacts[0].Last+FVector(0,0,100))>.64f &&
        RoutesRef().Sees(SmokeViewStart,SmokeViewEnd) && !SpectatorCanSee(SmokeViewStart,SmokeViewEnd) &&
        Units[3].Action==EA::Launch &&
        Units[3].Pending.bAimThroughSmoke && Units[3].Pending.ReservedArea().Equals(Q.Contacts[0].Last,.2) &&
        FVector::Dist2D(Units[3].Pending.End,Q.Contacts[0].Last)<3750.,
        TEXT("spectator rejects a clear but smoke-obscured view while RPG fire retains its report"));
    const FVector Report=Q.Contacts[0].Last;
    const FVector ChosenRay=Units[3].Pending.End;
    Units[7].Foot=Report+FVector(0.,3000.,0.);
    Release();
    Verify(Units[3].Kit.Rounds==7 && Projectiles.Num()==1 &&
        Projectiles[0].ReservedArea().Equals(Report,.2) && Projectiles[0].End.Equals(ChosenRay,.01),
        TEXT("smoke-screen rocket uses a frozen visual report through release"));
    if(!Projectiles.IsEmpty())
    {
        FCombatThrow Regripped=Projectiles[0];
        Regripped.Launch(Regripped.Start+FVector(0.,8.,4.),Regripped.Flight,GetWorld()->GetGravityZ());
        Verify(Regripped.ReservedArea().Equals(Report,.2) && Regripped.End.Equals(ChosenRay,.01),
            TEXT("animated grip cannot re-roll dispersion or change the report"));
    }
    FRandomStream ClearStream(1637),SmokeStream(1637);
    double ClearSum=0.,SmokeSum=0.;
    int32 Inside20=0,Inside50=0;
    FRandomStream NearStream(2841);
    bool CloseSector=true;
    FVector Bias=FVector::ZeroVector;
    for(int32 Sample=0;Sample<4096;++Sample)
    {
        const FVector Clear=FCombatThrow::RocketScatter(ClearStream,15000.f,12.f,1.f,0.f);
        const FVector Hazy=FCombatThrow::RocketScatter(SmokeStream,15000.f,12.f,1.f,1.f);
        const FVector Near=FCombatThrow::RocketScatter(NearStream,2500.f,45.f,5.f,1.f);
        CloseSector&=Near.Size2D()<2500. && !Near.ContainsNaN();
        Inside20+=Clear.Size2D()<=2000.;
        Inside50+=Clear.Size2D()<=5000.;
        ClearSum+=Clear.Size2D();
        SmokeSum+=Hazy.Size2D();
        Bias+=Clear;
    }
    Verify(ClearSum>4096.*450. && Bias.Size2D()<ClearSum*.06 && Bias.Z==0.,
        TEXT("clear rocket scatter is nonzero and directionally balanced"));
    Verify(SmokeSum>ClearSum*1.2,TEXT("the same reports through smoke have wider dispersion"));
    // This checks the sampler in isolation. check_ground_fire.py measures
    // the actual distribution after route, ally and impact checks.
    Verify(Inside20>4096*.20 && Inside50-Inside20>4096*.30 && 4096-Inside50>4096*.10,
        TEXT("unfiltered samples populate all three bands before obstacle and safety checks"));
    Verify(CloseSector,TEXT("short-range scatter stays in front of the launcher even in smoke"));
    OpenPeek();
    Q.Contacts[0].Stamp=Q.ObservedFire[0].Stamp=Time-18.1f;
    Smoke.Add({RangeOrigin+FVector(2800.,0,0),Time-3.f});
    PlanSupport(0);
    Verify(Unspent(),TEXT("smoke cannot authorize rockets on stale visual reports"));
    OpenPeek();
    Q.Contacts[0].Stamp=Time-4.f;
    Q.ObservedFire[0]=FCombatContact{};
    Smoke.Add({RangeOrigin+FVector(2800.,0,0),Time-3.f});
    PlanSupport(0);
    Verify(Units[3].Action==EA::Launch,
        TEXT("smoke permits area suppression without a recent observed hostile burst"));


    OpenFirePosition();
    Q.Contacts[0].Last=RangeOrigin+FVector(2250.,0.,0.);
    Q.ObservedFire[0]=Q.Contacts[0];
    PlanSupport(0);
    Verify(Units[3].Action!=EA::Launch && Units[3].Kit.Rounds==8,
        TEXT("dispersion cannot make the launcher safe against a too-close target"));

    OpenFirePosition();
    auto& SafeHeavy=Units[3];
    SafeHeavy.BurstTarget=Q.Contacts[0];
    Units[0].Foot=Q.Contacts[0].Last+FVector(0,850.,0);
    PlanSupport(0);
    Verify(!SafeHeavy.Throwing(),TEXT("expanded RPG damage radius also expands friendly exclusion"));

    OpenFirePosition();
    FCombatThrow NearWall;
    NearWall.Kind=EP::RPG;
    NearWall.Owner=3;
    NearWall.End=RangeOrigin+FVector(5600.,0,90.);
    NearWall.Launch(RangeOrigin+FVector(91.,0,147.),1.f,GetWorld()->GetGravityZ());
    auto* NearTargetPanel=NewObject<UBoxComponent>(this);
    NearTargetPanel->SetBoxExtent(FVector(1.,120.,150.));
    NearTargetPanel->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    NearTargetPanel->SetCollisionResponseToAllChannels(ECR_Ignore);
    NearTargetPanel->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
    NearTargetPanel->SetCanEverAffectNavigation(false);
    NearTargetPanel->SetWorldLocation(RangeOrigin+FVector(5000.,0,147.));
    NearTargetPanel->RegisterComponent();
    Verify(ClearArc(NearWall),
        TEXT("a real impact near the reported area is a valid approximate RPG shot"));
    Units[0].Foot=RangeOrigin+FVector(5000.,1100.,0);
    Verify(FVector::Dist2D(Units[0].Foot,NearWall.End)>1155. && !AlliesSafe(NearWall),
        TEXT("friendly safety checks the actual forecast impact before a near-target wall"));
    NearTargetPanel->DestroyComponent();

    OpenFirePosition();
    auto Crossing=NearWall;
    Crossing.End=RangeOrigin+FVector(11000.,0.,5.);
    Crossing.Launch(RangeOrigin+FVector(91.,0,147.),0.f,GetWorld()->GetGravityZ());
    Units[0].Foot=RangeOrigin+FVector(5100.,89.,0.);
    Units[0].Move=FVector(0.,400.,0.);
    Verify(AlliesSafe(Crossing),TEXT("a runner clearing the lane does not block the shot"));
    Units[0].Move.Y=-400.;
    Verify(!AlliesSafe(Crossing),TEXT("a friendly about to cross the flight line prevents launch"));
    Units[0].Move=FVector::ZeroVector;
    Crossing.RocketAim=RangeOrigin+FVector(11000.,1900.,0.);
    Units[0].Foot=Crossing.ReservedArea();
    Verify(!AlliesSafe(Crossing),TEXT("a scattered shot cannot bypass friendly exclusion around the report"));

    OpenFirePosition();
    FCombatThrow Splash;
    Splash.Kind=EP::RPG;
    Splash.Owner=3;
    Splash.Position=RangeOrigin+FVector(10000.,0,90.);
    Units[7].Foot=RangeOrigin+FVector(10000.,0,0);
    Units[8].Foot=RangeOrigin+FVector(10500.,0,0);
    Units[9].Foot=RangeOrigin+FVector(10900.,0,0);
    Units[10].Foot=RangeOrigin+FVector(11100.,0,0);
    for(int Id:{7,8,9,10})Units[Id].Health=100.f;
    Detonate(Splash);
    Verify(Units[7].Health<Units[8].Health && Units[8].Health<Units[9].Health &&
        Units[9].Health<100.f && FMath::IsNearlyEqual(Units[10].Health,100.f),
        TEXT("RPG damage decreases continuously across the enlarged ten metre radius"));
    Verify(Units[10].Suppression>0.f,
        TEXT("RPG suppression reaches beyond the damaging radius"));

    RangeFloor->DestroyComponent();

    FirePosition(true);
    PlanSupport(0);
    Units[0].Foot.Y=0.;
    Release();
    Verify(Unspent() && Units[3].Action==EA::Retract,TEXT("cancel and retract if a friendly crosses the RPG ray"));
    FirePosition(false);
    PlanSupport(0);
    Q.Contacts[0].Last.Y+=1300.;
    Release();
    Verify(Unspent(),TEXT("do not fire at an abandoned position"));
    Arrange(90.f);
    auto& Stalled=Units[0];
    Stalled.Action=EA::Recover;
    Stalled.Move=FVector::ZeroVector;
    Stalled.RecordIncoming(7,Time,true);
    Stalled.Suppression=40.f;
    PlanSupport(0);
    Verify(Units[3].Action==EA::ThrowSmoke,TEXT("screen a stalled exposed ally"));
    Stalled.bSheltered=true;
    Release();
    Verify(Unspent(),TEXT("cancel if stalled ally reaches protection"));
    Arrange(90.f);
    Units[3].Order.Kind=ECombatOrder::Attack;
    Units[3].Order.Anchor=Q.Contacts[0].Last;
    PlanSupport(0);
    Verify(Units[3].Action==EA::ThrowFrag,TEXT("attack order permits a frag on a confirmed defender"));
    Q.Contacts[0].bVisual=false;
    Release();
    Verify(Unspent(),TEXT("attack order alone cannot authorize blind support"));
    Arrange(420.f);
    Press();
    Release();
    Verify(Projectiles.Num()==1 && Units[3].Kit.Smokes==2,TEXT("support works in extended encounters"));
    ClearOrdnance();
    Units=Initial;
    const double Gravity=GetWorld()->GetGravityZ();
    const FVector Road=RoutesRef().Ground(FVector(-2200.,0.,0.));
    const FVector Hand=Road+FVector(27.,0.,171.);
    FCombatThrow Frag;
    Frag.Owner=3;
    Frag.End=RoutesRef().Ground(FVector(-680.,0.,0.))+FVector(0,0,Frag.GroundOffset());
    Frag.Launch(Hand,1.22f,Gravity);
    const FVector InitialSpeed=Frag.Velocity;
    auto Moving=Frag;
    for(int I=0;I<30;++I)IntegrateProjectile(Moving,FixedStep,true);
    Verify(Moving.Velocity.Z<InitialSpeed.Z &&
        Moving.Position.Equals(Hand+InitialSpeed*.25+FVector(0,0,.03125*Gravity),.01) &&
        !Moving.Rotation.Equals(Frag.Rotation,.01),TEXT("free flight follows gravity with spin"));
    bool Slowed=false;
    for(int I=0;I<300 && !Moving.bResting;++I)
    {
        const auto Before=Moving;
        IntegrateProjectile(Moving,FixedStep,true);
        if(Before.Bounces==0 && Moving.Bounces==1)
            Slowed=Before.Velocity.Z<0. && Moving.Velocity.Z>0. && Moving.Velocity.Size()<Before.Velocity.Size();
    }
    Verify(Slowed,TEXT("ground contact rebounds and dissipates energy"));
    Verify(Moving.bResting && Moving.Velocity.IsZero() && Moving.Angular.IsZero(),
        TEXT("rolling stops before the fuse expires"));
    const auto RunFuse=[&](FCombatThrow P)
    {
        P.Release=Time;
        ReleaseProjectile(P);
        const int Steps=FMath::RoundToInt(P.Fuse*ClockHz);
        for(int I=1;I<Steps;++I)
        {
            Time=P.Release+float(I)*FixedStep;
            TickProjectiles();
        }
        Verify(Projectiles.Num()==1 && Smoke.IsEmpty() && Blasts.IsEmpty(),
            TEXT("first contact does not bypass the fuse"));
        const FVector FinalPoint=Projectiles.IsEmpty()?P.Start:Projectiles[0].Position;
        Time=P.Release+float(Steps)*FixedStep;
        TickProjectiles();
        const bool Correct=P.Kind==EP::Smoke ? Smoke.Num()==1 && Smoke[0].Origin.Equals(FinalPoint,1.) :
            Blasts.Num()==1 && Blasts[0].Origin.Equals(FinalPoint,1.);
        Verify(Correct && Projectiles.IsEmpty() && FVector::Dist(FinalPoint,P.End)>10.,
            TEXT("the effect originates at the body rather than the requested point"));
        ClearOrdnance();
    };
    RunFuse(Frag);
    Frag.Kind=EP::Smoke;
    Frag.Launch(Hand,1.22f,Gravity);
    RunFuse(Frag);

    FCombatThrow Rocket;
    Rocket.Kind=EP::RPG;
    Rocket.Owner=3;
    const FVector Muzzle=Road+FVector(91.,0.,147.);
    Rocket.End=Muzzle+FVector(10000.,0.,0.);
    Rocket.Launch(Muzzle,.9f,Gravity);
    Verify(Rocket.Velocity.Equals(FVector(22500.,0.,0.),.001) && Rocket.Acceleration.IsZero() &&
        FMath::IsNearlyEqual(Rocket.Flight,100.f/225.f,.00001f),TEXT("RPG travels 100 m in 0.444 s without drop"));
    auto Straight=Rocket;
    for(int I=0;I<24;++I)IntegrateProjectile(Straight,FixedStep,true);
    Verify(Straight.Position.Equals(Muzzle+FVector(4500.,0.,0.),.01) &&
        Straight.Velocity==Rocket.Velocity,TEXT("constant direct flight at 120 Hz"));
    auto Inclined=Rocket;
    Inclined.End=Muzzle+FVector(4200.,-30.,125.);
    Inclined.Launch(Muzzle,.3f,Gravity*3.);
    IntegrateProjectile(Inclined,Inclined.Flight,true);
    Verify(Inclined.Position.Equals(Inclined.End,.01) &&
        FMath::Abs(Inclined.Velocity.Length()-FCombatThrow::RocketSpeed)<.001,TEXT("inclined aim ignores gravity"));

    // Place a 2 cm test panel between consecutive 1.875 m samples. The real
    // continuous sweep has to stop on it, including on a slow rendering frame.
    auto* Panel=NewObject<UBoxComponent>(this);
    Panel->SetBoxExtent(FVector(1.,120.,150.));
    Panel->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Panel->SetCollisionResponseToAllChannels(ECR_Ignore);
    Panel->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
    Panel->SetWorldLocation(Muzzle+FVector(840.,0.,0.));
    Panel->RegisterComponent();
    Verify(!ClearArc(Rocket),TEXT("aim review sees a thin obstacle"));
    auto Coarse=Rocket;
    Verify(IntegrateProjectile(Coarse,.10f,true) &&
        FMath::Abs(Coarse.Position.X-Muzzle.X-(839.-Rocket.Radius()))<1.,TEXT("large step cannot skip the panel"));
    Rocket.Release=Time;
    ReleaseProjectile(Rocket);
    for(int I=0;I<12 && !Projectiles.IsEmpty();++I)
    {
        Time+=FixedStep;
        TickProjectiles();
    }
    Verify(Projectiles.IsEmpty() && Blasts.Num()==1 && Blasts[0].Origin.Equals(Coarse.Position,.1) &&
        Blasts[0].Normal.X<-.99,TEXT("RPG detonates once on the first blocking surface"));
    Panel->DestroyComponent();
    ClearOrdnance();
    Units[7].Foot=Muzzle+FVector(840.,0.,-100.);
    auto Intercepted=Rocket;
    Verify(IntegrateProjectile(Intercepted,.1f,false) && Intercepted.Position.X<Muzzle.X+840. &&
        Intercepted.Position.X>Muzzle.X+805.,TEXT("a character can intercept a rocket between frames"));
    Units=Initial;
    // Exercise authored terrain and real collision, including a tile boundary.
    ImpactGround->ResetGround();
    const FVector Paved=RoutesRef().Ground(FVector(3400.,0.,0.));
    const FVector Soil=RoutesRef().Ground(FVector(4200.,850.,0.));
    const FVector Outside=RoutesRef().Ground(FVector(4100.,0.,0.));
    auto Stamp=[&](FVector P,EP Kind,FVector N=FVector::UpVector)
    {
        FCombatBlast B{P+FVector(0.,0.,5.),Time,Kind,N};
        ImpactGround->Excavate(B,Seed);
        return B;
    };
    const auto IgnoreAir=Stamp(Paved+FVector(0.,0.,125.),EP::RPG);
    const auto IgnoreWall=Stamp(Paved,EP::RPG,FVector::RightVector);
    const auto IgnoreSmoke=Stamp(Paved,EP::Smoke);
    Verify(IgnoreAir.Ground==EImpactGround::None && IgnoreWall.Ground==EImpactGround::None &&
        IgnoreSmoke.Ground==EImpactGround::None && ImpactGround->Count()==0,
        TEXT("no crater beneath an air burst, side impact or smoke canister"));
    const auto Pavement=Stamp(Paved,EP::RPG);
    const auto Mud=Stamp(Soil,EP::Frag);
    Verify(Pavement.Ground==EImpactGround::Pavement && Mud.Ground==EImpactGround::Soil &&
        ImpactGround->Count()==2,TEXT("the actual road and soil select different debris"));
    Verify(Paved.Z-RoutesRef().Ground(Paved).Z>Pavement.CraterRadius*.16 &&
        Soil.Z-RoutesRef().Ground(Soil).Z>Mud.CraterRadius*.18,
        TEXT("new complex collision reaches the bowl beneath the original terrain"));
    Verify(RoutesRef().Road(RoutesRef().Ground(Paved)) && RoutesRef().Ground(Outside).Equals(Outside,1.),
        TEXT("road recognition and nearby unaffected ground survive the mesh change"));
    const auto FirstFloor=RoutesRef().Ground(Paved);
    Verify(RoutesRef().CanPass(FirstFloor,Outside) && RoutesRef().CanPass(Outside,FirstFloor),
        TEXT("a soldier can leave the crater without colliding with its own lip"));
    auto* Barrier=NewObject<UBoxComponent>(this);
    Barrier->SetBoxExtent(FVector(5.,65.,170.));
    Barrier->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Barrier->SetCollisionResponseToAllChannels(ECR_Ignore);
    Barrier->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
    Barrier->SetWorldLocation((Paved+Outside)*.5+FVector(0.,0.,90.));
    Barrier->RegisterComponent();
    Verify(!RoutesRef().CanPass(FirstFloor,Outside),TEXT("a solid wall beyond the crater rim still blocks walking"));
    Barrier->DestroyComponent();
    Stamp(RoutesRef().Ground(Paved+FVector(52.,0.,0.)),EP::RPG);
    Verify(ImpactGround->Count()==3 && RoutesRef().Ground(Paved).Z<=FirstFloor.Z+1.,
        TEXT("overlap does not fill the old cavity or lose surface identity"));
    ImpactGround->ResetGround();
    Verify(ImpactGround->Count()==0 && RoutesRef().Ground(Paved).Equals(Paved,.12) &&
        RoutesRef().Ground(Soil).Equals(Soil,.12),TEXT("round reset restores original collision"));
    bool Variation=true,Shape=true;
    float Small=MAX_flt,Large=0;
    for(int32 I=0;I<256;++I)
    {
        const auto H=FCombatBlastProfile::For(EP::RPG);
        const auto R=FCombatCrater::Make(Paved,EImpactGround::Soil,H,I);
        const auto G=FCombatCrater::Make(Paved,EImpactGround::Soil,FCombatBlastProfile::For(EP::Frag),I);
        const auto Bigger=FCombatCrater::Make(Paved,EImpactGround::Soil,{1500.f,165.f,1.f},I);
        const float Ratio=R.Radius/H.ExcavationRadius();
        Small=FMath::Min(Small,Ratio);
        Large=FMath::Max(Large,Ratio);
        Variation&=Ratio>=.6999f && Ratio<=1.3001f && G.Radius<R.Radius && R.Radius<Bigger.Radius;
        Shape&=R.Height(0.,Paved)<0. && R.Height(1.,Paved)>0. &&
            R.Height(1.6,Paved)==0. && FMath::Abs(R.Distance(Paved+FVector(100,0,0))-R.Distance(Paved+FVector(0,100,0)))>.000001;
    }
    Verify(Variation && Small<.73f && Large>1.27f,TEXT("yield scaling and plus or minus 30 percent size variation"));
    Verify(Shape,TEXT("independent irregular outlines, centre depression and raised rim"));
    UE_LOG(LogCombat,Display,TEXT("support_test cases=%d failures=%d"),Cases,Failures);
    return Failures==0;
}

// Render-only fixture. The normal throw preparation, contact recheck,
// release socket, collision and effects run unchanged in the playable world.
void ACombatBattleSimulation::ProjectilePreviewTick()
{
    if(ProjectileView>=20 && ProjectileView<=24)
    {
        if(SimFrame==4)
        {
            for(auto& U:Units)U.Action=ECombatAction::Look;
        }
        const bool Soil=ProjectileView==21 || ProjectileView==23;
        const bool Frag=ProjectileView==22 || ProjectileView==23;
        const FVector P=RoutesRef().Ground(Soil?FVector(4200.,850.,0.):FVector(3400.,0.,0.));
        if(SimFrame==ClockHz)
        {
            FCombatThrow Round;
            Round.Owner=3;
            Round.Kind=Frag?ECombatPayload::Frag:ECombatPayload::RPG;
            Round.Release=Time;
            Round.End=P+FVector(0,0,Round.Radius());
            if(Frag)
            {
                Round.Position=Round.Previous=Round.Start=Round.End;
                Round.bResting=true;
                Round.Fuse=.06f;
            }
            else Round.Launch(P+FVector(-1060.,310.,490.),0.f,0.);
            ReleaseProjectile(Round);
        }
        if(ProjectileView==24 && SimFrame==3*ClockHz)
        {
            FCombatThrow R;
            R.Kind=ECombatPayload::Frag;
            R.Owner=3;
            R.Position=RoutesRef().Ground(P+FVector(426.,52.,0.))+FVector(0.,0.,5.);
            Detonate(R);
        }
        if(FParse::Param(FCommandLine::Get(),TEXT("GroundReveal")) && SimFrame==int32(ClockHz*2.6f))
            Blasts.Reset();
        return;
    }
    const bool Rocket=ProjectileView==1 || ProjectileView==2 || ProjectileView==3 ||
        ProjectileView==6 || (ProjectileView>=8 && ProjectileView!=15);
    // Diagnostics only. Neither wind nor impact positions are changed in a normal match.
    if(SimFrame==4 && ProjectileView==12)Wind=-Wind;
    if(ProjectileView==14 && (SimFrame==3*ClockHz || SimFrame==4*ClockHz))
    {
        const bool Heavy=SimFrame==4*ClockHz;
        const FVector P=RoutesRef().Ground(FVector(Heavy?2540.:4240.,0.,0.));
        Blasts.Add({P+FVector(0,0,5),Time,Heavy?ECombatPayload::RPG:ECombatPayload::Frag,FVector::UpVector});
    }
    if(ProjectileView==16 && SimFrame==3*ClockHz)
    {
        for(auto& U:Units)if(U.Team==1){U.bDead=true;U.Health=0;}
    }
    auto& F=Units[3];
    const FVector Aim=RoutesRef().Ground(FVector(Rocket?3400.:-680.,0,0));
    if(SimFrame==4)
    {
        for(auto& U:Units)
        {
            U.Action=ECombatAction::Look;
            U.AimPoint=FVector::ZeroVector;
        }
        F.Foot=F.PreviousFoot=RoutesRef().Ground(FVector(-2200.,0.,0.));
        F.Position.Slot=0;
        F.Position.bReady=true;
        F.Position.Hide=F.Foot;
        F.AimPoint=Aim;
        SetAction(F,ECombatAction::Hide);
    }
    if(Time<2.6f)
    {
        auto& Q=Squads[0];
        Q.Contacts[0]={Aim,Time,7,true};
        Q.Contacts[1]={Aim+FVector(0,110.,0),Time,8,true};
    }
    if(SimFrame==ClockHz && ProjectileView==19)
    {
        // Snow-covered verge next to the town hall. Use the regular projectile sweep.
        FCombatThrow P;
        P.Owner=3;
        P.Kind=ECombatPayload::RPG;
        P.Release=Time;
        P.End=RoutesRef().Ground(FVector(1720.,-734.,0.))+FVector(0.,0.,P.Radius());
        P.Launch(FVector(1410.,320.,420.),0.f,0.);
        ReleaseProjectile(P);
        return;
    }
    if(SimFrame==ClockHz && ProjectileView==13)
    {
        // Fire from the street towards the actual facade of the town hall.
        FCombatThrow P;
        P.Owner=3;
        P.Kind=ECombatPayload::RPG;
        P.Release=Time;
        P.End=FVector(1100.,-2200.,170.);
        P.Launch(FVector(1100.,900.,170.),0.f,0.);
        ReleaseProjectile(P);
        return;
    }
    if(SimFrame==ClockHz)
    {
        if(!PrepareThrow(F,Rocket?ECombatPayload::RPG:ECombatPayload::Frag,Aim,ECombatRequest::Attack,7))
            UE_LOG(LogCombat,Error,TEXT("Projectile preview could not start"));
    }
}
#endif
