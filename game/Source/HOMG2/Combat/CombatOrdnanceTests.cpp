#include "Combat/CombatBattle.h"
#include "Combat/CombatGround.h"
#include "Combat/CombatDestruction.h"

#if WITH_EDITOR
#include "Components/BoxComponent.h"
#include "Engine/World.h"

// Opt-in decision test. Use the real planner, inventory and release path. Isolate
// them from weapon fire by presenting known contacts on the open objective approach.
bool ACombatBattleSimulation::RunSupportTest()
{
    using EA=ECombatAction;
    using EP=ECombatPayload;
    const auto Initial=State.Units;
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
    State.bFastForward=true;
    auto& Q=State.Squads[0];
    // Fixtures need physical firing cover. A hand-written Slot value alone
    // must never make the bare test range into a protected position.
    auto Shield=[&](FVector Base,double Width)
    {
        auto* Panel=NewObject<UBoxComponent>(this);
        Panel->SetBoxExtent(FVector(9.,Width,60.));
        Panel->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Panel->SetCollisionResponseToAllChannels(ECR_Ignore);
        Panel->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
        Panel->SetCanEverAffectNavigation(false);
        Panel->SetWorldLocation(Base+FVector(133.,0.,60.));
        Panel->RegisterComponent();
        return Panel;
    };
    auto* HeavyWall=Shield(RoutesRef().Ground(FVector(-2470,-490,0)),200.);

    auto Arrange=[&](float Now)
    {
        ClearOrdnance();
        State.Time=Now;
        State.Units=Initial;
        Q=FCombatSquad{};
        auto& Thrower=State.Units[3];
        Thrower.Action=EA::Hide;
        Thrower.Foot=RoutesRef().Ground(FVector(-2470,-490,0));
        Thrower.Position.Slot=0;
        Thrower.Position.Hide=Thrower.Foot;
        Thrower.Position.bReady=true;
        auto& Ally=State.Units[0];
        // Keep the friendly in the launch lane until a case moves it clear.
        Ally.Foot=RoutesRef().Ground(FMath::Lerp(Thrower.Foot,FVector(500,0,0),.26));
        Ally.Action=EA::Bound;
        Ally.Move=FVector(260,0,0);
        Q.Contacts[0]={RoutesRef().Ground(FVector(500,0,0)),State.Time,7,true};
        Ally.Seen=Q.Contacts[0];
        Thrower.LastShot=State.Time;
    };
    auto Press=[&]()
    {
        auto& Ally=State.Units[0];
        Ally.RecordIncoming(7,State.Time-.1f,false);
        Ally.RecordIncoming(7,State.Time,false);
        Ally.Suppression=15.f;
        PlanSupport(0);
    };
    auto Release=[&]()
    {
        State.Time+=.9f;
        TickOrdnance();
    };
    auto Unspent=[&]()
    {
        const auto& F=State.Units[3];
        return !F.Throwing() && State.Projectiles.IsEmpty() &&
            F.Kit.Frags==4 && F.Kit.Smokes==3 && F.Kit.Rounds==8;
    };

    Verify(State.Units.Num()==FCombatRoster::Total && CountActive(0)==8 && CountActive(1)==8,
        TEXT("eight soldiers on each side"));
    for(int32 Side=0;Side<2;++Side)
    {
        int32 Heavies=0;
        for(const auto& F:State.Units)if(F.Team==Side && F.Kit.IsHeavy())++Heavies;
        const int32 NewId=FCombatRoster::SoldierId(Side,7);
        Verify(Heavies==2 && State.Units.IsValidIndex(NewId) && State.Units[NewId].Kit.IsHeavy() &&
            State.Units[NewId].Team==Side && State.Units[NewId].Number==7,
            TEXT("second heavy appended without replacing existing infantry"));
    }
    Verify(State.Units[0].Team==0 && State.Units[7].Team==1 && State.Units[3].Kit.IsHeavy() && State.Units[10].Kit.IsHeavy(),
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
    for(;State.Time<360.f;State.Time+=.5f)
    {
        State.Units[3].LastShot=State.Time;
        Q.Contacts[0].Stamp=State.Time;
        State.Units[0].Seen=Q.Contacts[0];
        PlanSupport(0);
        bHeld&=Unspent();
    }
    Verify(bHeld,TEXT("quiet advance and own gunfire, including endgame"));

    Arrange(170.f);
    State.Units[0].RecordIncoming(7,State.Time,false);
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
    for(auto& U:State.Units)if(U.Team==0)U.Kit.Smokes=0;
    State.Units[3].Kit.Smokes=1;
    Press();
    Verify(!State.Units[3].Throwing() && State.Units[3].Kit.Smokes==1,TEXT("last smoke still reserved late"));

    Arrange(170.f);
    Press();
    Verify(State.Units[3].Action==EA::ThrowSmoke,TEXT("exposed teammate under fire"));
    State.Units[0].Action=EA::Hide;
    State.Units[0].Move=FVector::ZeroVector;
    Release();
    Verify(Unspent(),TEXT("teammate reached cover before release"));

    Arrange(90.f);
    Press();
    State.Smoke.Add({State.Units[3].Pending.End,State.Time});
    Release();
    Verify(Unspent(),TEXT("other screen already forming"));

    Arrange(90.f);
    Press();
    Release();
    Verify(State.Projectiles.Num()==1 && State.Projectiles[0].Kind==EP::Smoke &&
        State.Units[3].Kit.Smokes==2,TEXT("confirmed screen spends one"));
    TickOrdnance();
    Verify(State.Units[3].Kit.Smokes==2,TEXT("no double spend"));

    Arrange(90.f);
    State.Units[0].Action=EA::Wounded;
    State.Units[0].Health=0;
    State.Units[0].DownAt=State.Time;
    State.Units[0].WoundSource=Q.Contacts[0].Last;
    Q.Casualty=0;
    Q.Helper=1;
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::ThrowSmoke,TEXT("rescue needs screening"));
    Q.Casualty=Q.Helper=INDEX_NONE;
    Release();
    Verify(Unspent(),TEXT("rescue cancelled"));

    auto Cluster=[&](double X)
    {
        Arrange(90.f);
        if(X>1000.)State.Units[0].Foot.Y+=350.; // leave a clear RPG launch lane
        Q.Contacts[0].Last=RoutesRef().Ground(FVector(X,0,0));
        Q.Contacts[1]={RoutesRef().Ground(FVector(X,170,0)),State.Time,8,true};
        PlanSupport(0);
    };
    Cluster(500.);
    Verify(State.Units[3].Action==EA::ThrowFrag,TEXT("two nearby contacts"));
    Q.Contacts[1].Last.X+=1600.;
    Release();
    Verify(Unspent(),TEXT("target group dispersed"));
    Cluster(500.);
    State.Units[1].Foot=State.Units[3].Pending.End;
    Release();
    Verify(Unspent(),TEXT("friendly entered blast area"));
    Cluster(3400.);
    Verify(State.Units[3].Action==EA::Launch,TEXT("heavy can use RPG"));
    Q.Contacts[0].bVisual=Q.Contacts[1].bVisual=false;
    Release();
    Verify(Unspent(),TEXT("RPG lost visual confirmation"));
    Cluster(500.);
    Release();
    Verify(State.Units[3].Kit.Frags==3 && State.Projectiles.Num()==1,TEXT("confirmed cluster spends one"));
    Verify(FMath::IsNearlyEqual(State.Units[3].NextThrow-State.Time,2.65f,.001f) && FMath::IsNearlyEqual(Q.NextAttack-State.Time,.95f,.001f),
        TEXT("shorter grenade and squad attack cooldowns"));
    // A single visually confirmed firing position is enough while stocked.
    auto FirePosition=[&](bool Peek)
    {
        Arrange(90.f);
        auto& Heavy=State.Units[3];
        State.Units[0].Foot.Y+=350.;
        Q.Contacts[0].Last=RoutesRef().Ground(FVector(3400.,0,0));
        Q.ObservedFire[0]=Q.Contacts[0];
        if(Peek)
        {
            Heavy.Position.Fire=Heavy.Foot;
            Heavy.Position.Hide.Y-=85.;
            Heavy.Position.Watch=Q.Contacts[0];
            Heavy.ExposeUntil=State.Time+1.5f;
            Heavy.Action=EA::Aim;
        }
    };
    FirePosition(false);
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::Launch,TEXT("observed hostile burst warrants a single-target RPG"));
    Release();
    Verify(State.Units[3].Kit.Rounds==7 && State.Projectiles.Num()==1,TEXT("confirmed RPG spends exactly one"));
    Verify(FMath::IsNearlyEqual(State.Units[3].NextThrow-State.Time,2.15f,.001f) &&
        FMath::IsNearlyEqual(Q.NextAttack-State.Time,.55f,.001f),TEXT("RPG follow-up does not block the second heavy"));
    FirePosition(false);
    Q.ObservedFire[0].Stamp-=10.f;
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::Launch,
        TEXT("a confirmed enemy area can receive proactive RPG fire from cover"));
    FirePosition(false);
    State.Units[3].Kit.Rounds=1;
    PlanSupport(0);
    Verify(!State.Units[3].Throwing() && State.Units[3].Kit.Rounds==1,TEXT("reserve last rocket for urgent support or group"));
    FirePosition(true);
    PlanSupport(0);
    Verify(State.Units[3].Pending.bFromPeek && State.Units[3].Action==EA::Launch,TEXT("RPG can use an existing firing step"));
    Release();
    State.Time+=.5f;
    TickOrdnance();
    Verify(State.Units[3].Kit.Rounds==7 && State.Units[3].Action==EA::Retract &&
        State.Units[3].HasRoute() && State.Units[3].FinalGoal==State.Units[3].Position.Hide,TEXT("return to cover after RPG"));
    FirePosition(true);
    Q.ObservedFire[0]=FCombatContact{};
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::Launch,TEXT("stocked heavy proactively attacks its acquired visual target"));
    Release();
    Verify(State.Units[3].Kit.Rounds==7 && State.Projectiles.Num()==1,TEXT("acquired-target rocket survives the release recheck"));

    Arrange(90.f);
    auto* RifleWall=Shield(RoutesRef().Ground(FVector(-2200,-530,0)),225.);
    auto& Grenadier=State.Units[1];
    Grenadier.Action=EA::Aim;
    Grenadier.Foot=RoutesRef().Ground(FVector(-2200.,-530.,0));
    Verify(!RoutesRef().Road(Grenadier.Foot),TEXT("grenade firing step is on the verge"));
    Grenadier.Position.Slot=1;Grenadier.Position.bReady=true;
    Grenadier.Position.Fire=Grenadier.Foot;
    Grenadier.Position.Hide=Grenadier.Foot;
    Grenadier.Position.Watch=Q.Contacts[0];
    Grenadier.ExposeUntil=State.Time+.2f;
    PlanSupport(0);
    Verify(Grenadier.Action==EA::ThrowFrag && Grenadier.Pending.bFromPeek,
        TEXT("stocked infantry can throw a grenade at a freshly acquired close target"));
    State.Time+=.70f;
    TickOrdnance();
    Verify(Grenadier.Kit.Frags==3 && State.Projectiles.Num()==1,
        TEXT("proactive grenade releases once from its existing firing step"));

    // Use the exact same single contact with and without the additional
    // covered opportunity. A change to the chance cannot cancel a commitment.
    {
        TGuardValue<float> Chance(State.Rules.Decisions.CoveredFragChance,0.f);
        auto Tucked=[&](int Frags)
        {
            Arrange(90.f);
            auto& F=State.Units[1];
            F.Action=EA::Hide; F.Kit.Frags=Frags;
            F.Foot=RoutesRef().Ground(FVector(-2200.,-530.,0));
            F.Position={1,F.Foot,F.Foot,Q.Contacts[0],true};
            F.Seen=Q.Contacts[0];
            State.Units[3].Position={};
            PlanSupport(0);
        };
        Tucked(2);
        Verify(!State.Units[1].Throwing(),TEXT("covered grenade opportunity can be disabled"));
        State.Rules.Decisions.CoveredFragChance=1.f;
        Tucked(1);
        Verify(!State.Units[1].Throwing(),TEXT("covered opportunity preserves the last frag"));
        Tucked(2);
        Verify(State.Units[1].Action==EA::ThrowFrag && State.Units[1].Pending.bCoveredFrag,
            TEXT("throw at a fresh visual contact without standing up to aim first"));
        State.Rules.Decisions.CoveredFragChance=0.f;
        Release();
        Verify(State.Units[1].Kit.Frags==1 && State.Projectiles.Num()==1,TEXT("committed frag is not rerolled at release"));
        State.Rules.Decisions.CoveredFragChance=1.f;
        Tucked(2);
        Q.Contacts[0].Stamp-=2.f;
        Release();
        Verify(State.Units[1].Kit.Frags==2 && State.Projectiles.IsEmpty(),TEXT("a stale report cancels a covered grenade"));
    }

    RifleWall->DestroyComponent();
    FirePosition(true);
    State.Units[3].ExposeUntil=State.Time+.2f;
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::Launch && State.Units[3].ExposeUntil>=State.Units[3].Pending.Release,
        TEXT("short firing step can commit enough time for RPG windup"));
    Release();
    Verify(State.Units[3].Kit.Rounds==7 && State.Projectiles.Num()==1,TEXT("short firing-step RPG actually releases"));

    FirePosition(true);
    Q.ObservedFire[0]=FCombatContact{};
    State.Units[3].BurstTarget=Q.Contacts[0];
    StartBurst(State.Units[3],EA::CoverFire);
    Verify(State.Units[3].Action==EA::Launch && State.Units[3].Burst==0,
        TEXT("launcher choice precedes the machine-gun burst between squad ticks"));
    Release();
    Verify(State.Units[3].Kit.Rounds==7 && State.Projectiles.Num()==1,
        TEXT("priority launch still completes the normal release recheck"));
    FirePosition(true);
    Q.ObservedFire[0]=FCombatContact{};
    State.Units[3].Kit.Rounds=1;
    State.Units[3].BurstTarget=Q.Contacts[0];
    StartBurst(State.Units[3],EA::CoverFire);
    Verify(State.Units[3].Firing() && State.Units[3].Kit.Rounds==1,
        TEXT("normal gunfire remains available when the rocket is reserved"));
    FirePosition(true);
    State.Units[3].BurstTarget=Q.Contacts[0];
    State.Units[0].Foot=RoutesRef().Ground(FMath::Lerp(State.Units[3].Foot,Q.Contacts[0].Last,.18));
    StartBurst(State.Units[3],EA::CoverFire);
    Verify(!State.Units[3].Throwing() && State.Units[3].Kit.Rounds==8,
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
    // Exercise the real cover and barrel traces on an isolated low wall
    // and both ends of a tall wall. No map-specific cover markers required.
    {
        auto* Wall=NewObject<UBoxComponent>(this);
        Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Wall->SetCollisionResponseToAllChannels(ECR_Ignore);
        Wall->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
        Wall->SetCanEverAffectNavigation(false);
        Wall->RegisterComponent();
        TGuardValue<float> Chance(State.Rules.Decisions.BlindFireChance,1.f);
        for(int Side:{0,-1,1})
        {
            Arrange(90.f);
            const double HalfHeight=Side?105.:61.;
            Wall->SetBoxExtent(FVector(10.,220.,HalfHeight));
            Wall->SetWorldLocation(RangeOrigin+FVector(93.,-Side*135.,HalfHeight));
            auto& F=State.Units[1];
            F.Foot=RangeOrigin;
            F.Seen={F.Foot+FVector(3600.,0,0),State.Time,7,true};
            F.AimPoint=F.Seen.Last;
            F.Position={0,F.Foot,F.Foot+FVector(0,Side*135.,0),F.Seen,true};
            F.Action=EA::Hide; F.Crouch=1.f; F.Body.Yaw=0.f;
            F.Mind.Tracks.Reset();
            if(Side)
            {
                Verify(!TryShelteredShot(F),TEXT("cannot stretch through the middle of a tall wall"));
                Verify(ApproachCorner(F) && !ApproachCorner(F) && F.Position.bAdjusted,
                    TEXT("commit to one protected corner approach per reservation"));
                for(int Tick=0;Tick<24 && !F.AtCover();++Tick)
                {
                    State.Time+=1.f/30.f;
                    Walk(F,1.f/30.f);
                    UpdatePosture(F,1.f/30.f);
                }
                Verify(F.AtCover() && F.Crouch>.98f && RoutesRef().Sheltered(F.Foot,F.Seen.Last),
                    TEXT("crouch all the way to the protected edge"));
                State.Time+=.15f;
                HandleCover(F,F.Foot);
            }
            else
            {
                F.Seen.bVisual=false;
                Verify(!TryShelteredShot(F),TEXT("a sound alone cannot authorize hand fire"));
                F.Seen.bVisual=true;
                TryShelteredShot(F);
            }
            Verify(F.Firing() && F.Body.HandOnly() && F.Body.LeanSide==Side &&
                F.Body.Intent==EFireIntent::Area && F.BurstTarget.Enemy==INDEX_NONE,
                TEXT("choose the open side or overhead port without tracking an actor"));
            const FVector Frozen=F.BurstTarget.Last;
            State.Units[7].Foot+=FVector(0.,900.,0.);
            const int Ammo=F.Ammo;
            State.Time=F.NextShot;
            Fire(F);
            Verify(F.Ammo==Ammo,TEXT("rifle cannot fire before arms reach the port"));
            for(int Tick=0;Tick<14;++Tick)UpdatePosture(F,1.f/30.f);
            const FVector Aim=Frozen+FVector(0,0,126.);
            Verify(F.Crouch>.98f && !RoutesRef().Sees(F.Eye(),Aim) && RoutesRef().Sees(F.Muzzle(),Aim),
                TEXT("protected head and clear muzzle on the same target line"));
            Fire(F);
            Verify(F.Ammo==Ammo-1 && F.BurstTarget.Last==Frozen,TEXT("one shot at the immutable reported area"));
            State.Units[0].Foot=F.Foot+FVector(310.,Side*45.,0.);
            State.Time=F.NextShot;
            Fire(F);
            Verify(!F.Firing() && F.Ammo==Ammo-1,TEXT("a crossing ally stops a blind burst"));
        }
        Wall->DestroyComponent();
    }
    auto* RangeCover=Shield(RangeOrigin,680.);
    auto OpenFirePosition=[&]()
    {
        FirePosition(false);
        auto& F=State.Units[3];
        F.Foot=F.Position.Hide=RangeOrigin;
        Q.Contacts[0].Last=RangeOrigin+FVector(5600.,0,0);
        Q.ObservedFire[0]=Q.Contacts[0];
    };
    OpenFirePosition();
    Q.Contacts[0].Last=RangeOrigin+FVector(22000.,0,0);
    Q.ObservedFire[0]=Q.Contacts[0];
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::Launch && FVector::Dist2D(State.Units[3].Foot,State.Units[3].Pending.End)>19000.,
        TEXT("RPG covers confirmed fire beyond the former 190 metre limit"));

    if(State.Units[3].Throwing())
    {
        auto Probe=State.Units[3].Pending;
        Verify(IntegrateProjectile(Probe,Probe.Flight+.02f,true) &&
            FVector::Dist2D(Probe.Position,State.Units[3].Pending.End)<120. &&
            Probe.RocketAim.IsSet() && Probe.ReservedArea().Equals(Q.Contacts[0].Last,.2) &&
            FVector::Dist2D(Probe.End,Probe.ReservedArea())>1.,
            TEXT("clear ground preserves both the intended report and the separate physical intercept"));
    }
    else Verify(false,TEXT("missing long-range launch to test physical ground impact"));
    auto SecondHeavy=[&]()
    {
        auto& F=State.Units[FCombatRoster::SoldierId(0,7)];
        F.Action=EA::Hide;
        F.Foot=RoutesRef().Ground(State.Units[3].Foot+FVector(0,350,0));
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
    State.Units[0].Foot=WideShot.End+FVector(0.,760.,0.);
    Verify(!AlliesSafe(WideShot),TEXT("a friendly at a distant miss still prevents release"));

    OpenFirePosition();
    const int32 OtherHeavy=SecondHeavy();
    PlanSupport(0);
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::Launch && !State.Units[OtherHeavy].Throwing(),
        TEXT("two heavies do not duplicate a reserved impact area"));

    OpenFirePosition();
    SecondHeavy();
    // Both sectors stay outside the short-range safety band even after
    // dispersion, so this specifically tests concurrent launcher reservations.
    Q.Contacts[1]={RangeOrigin+FVector(10500.,1200.,0),State.Time,8,true};
    Q.ObservedFire[1]=Q.Contacts[1];
    State.Units[3].Order.Kind=ECombatOrder::Attack;
    State.Units[3].Order.Anchor=Q.Contacts[0].Last;
    PlanSupport(0);
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::Launch && State.Units[OtherHeavy].Action==EA::Launch &&
        State.Units[3].Pending.Beneficiary!=State.Units[OtherHeavy].Pending.Beneficiary,
        TEXT("two heavies prepare concurrent RPG strikes on distinct fire positions"));
    Q.Contacts[2]={RangeOrigin+FVector(2700.,-1200,0),State.Time,9,true};
    Q.ObservedFire[2]=Q.Contacts[2];
    auto& Third=State.Units[1];
    Third.Foot=RangeOrigin+FVector(0,-350.,0);
    Third.Position.Slot=2;Third.Position.Hide=Third.Foot;Third.Position.bReady=true;
    Third.Action=EA::Hide;
    PlanSupport(0);
    Verify(!Third.Throwing(),TEXT("two support reservations leave the rest of the squad covering"));
    Release();
    Verify(State.Units[3].Kit.Rounds==7 && State.Units[OtherHeavy].Kit.Rounds==7 && State.Projectiles.Num()==2,
        TEXT("both concurrent rockets release and consume their own ammunition"));
    auto OpenPeek=[&]()
    {
        OpenFirePosition();
        auto& F=State.Units[3];
        F.Action=EA::Aim;
        F.Position.Fire=F.Foot;
        F.Position.Hide.Y-=110.;
        F.Position.Watch=Q.Contacts[0];
        F.ExposeUntil=State.Time+1.5f;
    };
    // Contact age is tested with open ground on both sides of the report.
    OpenPeek();
    Q.Contacts[0].Stamp=State.Time-3.f;
    Q.ObservedFire[0]=FCombatContact{};
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::Launch,
        TEXT("a ducking target can still receive fire at its recently observed area"));
    Release();
    Verify(State.Units[3].Kit.Rounds==7 && State.Projectiles.Num()==1,
        TEXT("a brief loss of visual contact does not cancel a committed area shot"));
    OpenPeek();
    Q.Contacts[0].Stamp=State.Time-6.1f;
    Q.ObservedFire[0]=FCombatContact{};
    PlanSupport(0);
    Verify(Unspent(),TEXT("unobscured stale area reports expire"));

    // Isolate the ammunition decision from village geometry. With a wide
    // miss a safe report on the street may legitimately point at a facade.
    OpenPeek();
    Q.ObservedFire[0]=FCombatContact{};
    State.Units[3].Kit.Rounds=2;
    State.Units[3].BurstTarget=Q.Contacts[0];
    StartBurst(State.Units[3],EA::CoverFire);
    Verify(State.Units[3].Action==EA::Launch,
        TEXT("the penultimate rocket can attack an acquired visual target"));
    Release();
    Verify(State.Units[3].Kit.Rounds==1 && State.Projectiles.Num()==1,
        TEXT("proactive fire retains the final rocket as reserve"));

    OpenPeek();
    Q.Contacts[0].Stamp=Q.ObservedFire[0].Stamp=State.Time-1.f;
    State.Smoke.Add({RangeOrigin+FVector(2800.,0,0),State.Time-3.f});
    const FVector SmokeViewStart=State.Units[3].Foot+FVector(0,0,143);
    const FVector SmokeViewEnd=Q.Contacts[0].Last+FVector(0,0,100);
    PlanSupport(0);
    Verify(Obscuration(State.Units[3].Foot+FVector(0,0,143),Q.Contacts[0].Last+FVector(0,0,100))>.64f &&
        RoutesRef().Sees(SmokeViewStart,SmokeViewEnd) && !SpectatorCanSee(SmokeViewStart,SmokeViewEnd) &&
        State.Units[3].Action==EA::Launch &&
        State.Units[3].Pending.bAimThroughSmoke && State.Units[3].Pending.ReservedArea().Equals(Q.Contacts[0].Last,.2) &&
        FVector::Dist2D(State.Units[3].Pending.End,Q.Contacts[0].Last)<3750.,
        TEXT("spectator rejects a clear but smoke-obscured view while RPG fire retains its report"));
    const FVector Report=Q.Contacts[0].Last;
    const FVector ChosenRay=State.Units[3].Pending.End;
    State.Units[7].Foot=Report+FVector(0.,3000.,0.);
    Release();
    Verify(State.Units[3].Kit.Rounds==7 && State.Projectiles.Num()==1 &&
        State.Projectiles[0].ReservedArea().Equals(Report,.2) && State.Projectiles[0].End.Equals(ChosenRay,.01),
        TEXT("smoke-screen rocket uses a frozen visual report through release"));
    if(!State.Projectiles.IsEmpty())
    {
        FCombatThrow Regripped=State.Projectiles[0];
        Regripped.Launch(Regripped.Start+FVector(0.,8.,4.),Regripped.Flight,GetWorld()->GetGravityZ());
        Verify(Regripped.ReservedArea().Equals(Report,.2) && Regripped.End.Equals(ChosenRay,.01),
            TEXT("animated grip cannot re-roll dispersion or change the report"));
    }
    FRandomStream ClearStream(1637),SmokeStream(1637);
    double ClearSum=0.,SmokeSum=0.;
    int32 Inside10=0,Inside25=0;
    Verify(FMath::IsNearlyEqual(FCombatThrow::FragErrorCm(0.f),84.f,.001f) &&
        FMath::IsNearlyEqual(FCombatThrow::FragErrorCm(50.f),162.4f,.001f),TEXT("frag aiming error widens by twelve percent"));
    FRandomStream NearStream(2841);
    bool CloseSector=true;
    FVector Bias=FVector::ZeroVector;
    for(int32 Sample=0;Sample<4096;++Sample)
    {
        const FVector Clear=FCombatThrow::RocketScatter(ClearStream,15000.f,12.f,1.f,0.f);
        const FVector Hazy=FCombatThrow::RocketScatter(SmokeStream,15000.f,12.f,1.f,1.f);
        const FVector Near=FCombatThrow::RocketScatter(NearStream,2500.f,45.f,5.f,1.f);
        CloseSector&=Near.Size2D()<=1025. && !Near.ContainsNaN();
        Inside10+=Clear.Size2D()<=1000.;
        Inside25+=Clear.Size2D()<=2500.;
        ClearSum+=Clear.Size2D();
        SmokeSum+=Hazy.Size2D();
        Bias+=Clear;
    }
    Verify(ClearSum>4096.*450. && Bias.Size2D()<ClearSum*.06 && Bias.Z==0.,
        TEXT("clear rocket scatter is nonzero and directionally balanced"));
    Verify(SmokeSum>ClearSum*1.2,TEXT("the same reports through smoke have wider dispersion"));
    // This checks the sampler in isolation. check_ground_fire.py measures
    // the actual distribution after route, ally and impact checks.
    Verify(Inside10>4096*.20 && Inside25-Inside10>4096*.30 && 4096-Inside25>4096*.10,
        TEXT("unfiltered samples populate all three bands before obstacle and safety checks"));
    Verify(CloseSector,TEXT("short-range scatter stays in front of the launcher even in smoke"));
    OpenPeek();
    Q.Contacts[0].Stamp=Q.ObservedFire[0].Stamp=State.Time-18.1f;
    State.Smoke.Add({RangeOrigin+FVector(2800.,0,0),State.Time-3.f});
    PlanSupport(0);
    Verify(Unspent(),TEXT("smoke cannot authorize rockets on stale visual reports"));
    OpenPeek();
    Q.Contacts[0].Stamp=State.Time-4.f;
    Q.ObservedFire[0]=FCombatContact{};
    State.Smoke.Add({RangeOrigin+FVector(2800.,0,0),State.Time-3.f});
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::Launch,
        TEXT("smoke permits area suppression without a recent observed hostile burst"));


    OpenFirePosition();
    Q.Contacts[0].Last=RangeOrigin+FVector(2250.,0.,0.);
    Q.ObservedFire[0]=Q.Contacts[0];
    PlanSupport(0);
    Verify(State.Units[3].Action!=EA::Launch && State.Units[3].Kit.Rounds==8,
        TEXT("dispersion cannot make the launcher safe against a too-close target"));

    OpenFirePosition();
    auto& SafeHeavy=State.Units[3];
    SafeHeavy.BurstTarget=Q.Contacts[0];
    State.Units[0].Foot=Q.Contacts[0].Last+FVector(0,850.,0);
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
    State.Units[0].Foot=RangeOrigin+FVector(5000.,1100.,0);
    Verify(FVector::Dist2D(State.Units[0].Foot,NearWall.End)>1155. && !AlliesSafe(NearWall),
        TEXT("friendly safety checks the actual forecast impact before a near-target wall"));
    State.Units[0].Foot=Initial[0].Foot;
    TArray<FVector> Sectors;
    SampleRocketReach(3,32,Sectors);
    const FVector BehindWall=RangeOrigin+FVector(9000.,0.,0.);
    Verify(Sectors.Num()==32 && FVector::Dist2D(RangeOrigin,Sectors[0])<=5000. &&
        IssueRocketStrike(0,{3},BehindWall).Check==ERocketCheck::Blocked && !State.Units[3].Strike.Active(),
        TEXT("preview perimeter and click reject a wall before the designated point"));
    NearTargetPanel->DestroyComponent();
    Verify(CheckRocketStrike(0,{3},BehindWall).Valid(),TEXT("destroyed obstruction opens a strike direction"));

    OpenFirePosition();
    auto Crossing=NearWall;
    Crossing.End=RangeOrigin+FVector(11000.,0.,5.);
    Crossing.Launch(RangeOrigin+FVector(91.,0,147.),0.f,GetWorld()->GetGravityZ());
    State.Units[0].Foot=RangeOrigin+FVector(5100.,89.,0.);
    State.Units[0].Move=FVector(0.,400.,0.);
    Verify(AlliesSafe(Crossing),TEXT("a runner clearing the lane does not block the shot"));
    State.Units[0].Move.Y=-400.;
    Verify(!AlliesSafe(Crossing),TEXT("a friendly about to cross the flight line prevents launch"));
    State.Units[0].Move=FVector::ZeroVector;
    Crossing.RocketAim=RangeOrigin+FVector(11000.,1900.,0.);
    State.Units[0].Foot=Crossing.ReservedArea();
    Verify(!AlliesSafe(Crossing),TEXT("a scattered shot cannot bypass friendly exclusion around the report"));

    OpenFirePosition();
    FCombatThrow Splash;
    Splash.Kind=EP::RPG;
    Splash.Owner=3;
    Splash.Position=RangeOrigin+FVector(10000.,0,90.);
    State.Units[7].Foot=RangeOrigin+FVector(10000.,0,0);
    State.Units[8].Foot=RangeOrigin+FVector(10500.,0,0);
    State.Units[9].Foot=RangeOrigin+FVector(10900.,0,0);
    State.Units[10].Foot=RangeOrigin+FVector(11100.,0,0);
    for(int Id:{7,8,9,10})State.Units[Id].Health=100.f;
    Detonate(Splash);
    Verify(State.Units[7].Health<State.Units[8].Health && State.Units[8].Health<State.Units[9].Health &&
        State.Units[9].Health<100.f && FMath::IsNearlyEqual(State.Units[10].Health,100.f),
        TEXT("RPG damage decreases continuously across the enlarged ten metre radius"));
    Verify(State.Units[10].Suppression>0.f,
        TEXT("RPG suppression reaches beyond the damaging radius"));

    // The designation is a single inventory transaction, independent of the
    // ordinary order, support contacts and whether a launch pose is interrupted.
    const FVector Mark=RangeOrigin+FVector(14000.,0.,0.);
    const auto QuietRange=[&]()
    {
        OpenFirePosition();
        Q={};
        auto& F=State.Units[3];
        F.Order={ECombatOrder::Move,RangeOrigin+FVector(0.,1000.,0.),RangeOrigin+FVector(0.,1000.,0.)};
    };
    QuietRange();
    Verify(!IssueRocketStrike(0,{0,7,10,INDEX_NONE},Mark).Valid() &&
        !IssueRocketStrike(1,{3},Mark).Valid(),TEXT("rocket command requires a friendly active heavy"));
    Verify(CheckRocketStrike(0,{3},RangeOrigin+FVector(2449.,0,0)).Check==ERocketCheck::TooClose &&
        CheckRocketStrike(0,{3},RangeOrigin+FVector(2450.,0,0)).Valid() &&
        CheckRocketStrike(0,{3},RangeOrigin+FVector(32000.,0,0)).Valid() &&
        CheckRocketStrike(0,{3},RangeOrigin+FVector(32001.,0,0)).Check==ERocketCheck::TooFar,
        TEXT("strike and launcher use the same inclusive 24.5 to 320 metre band"));
    Verify(!CheckRocketStrike(0,{3},Mark+FVector(0.,0.,320.)).Valid() &&
        !State.Units[3].Strike.Active() && Unspent(),TEXT("preview cannot snap a roof onto the ground or consume a round"));
    State.Units[3].Kit.Rounds=0;
    Verify(IssueRocketStrike(0,{3},Mark).Check==ERocketCheck::Empty && !State.Units[3].Strike.Active(),
        TEXT("empty launcher cannot accept a task"));
    QuietRange();
    State.Units[0].Foot=Mark+FVector(0.,900.,0.);
    Verify(IssueRocketStrike(0,{3},Mark).Check==ERocketCheck::Friendly &&
        !State.Units[3].Strike.Active(),TEXT("friendly in intended footprint prevents designation"));
    QuietRange();
    SecondHeavy();
    State.Units[OtherHeavy].Suppression=80.f;
    const TArray<int32> Selected{OtherHeavy,3,3,1,10};
    const auto Preview=CheckRocketStrike(0,Selected,Mark);
    const auto Chosen=IssueRocketStrike(0,Selected,Mark);
    Verify(Preview.Valid() && Preview.Shooter==Chosen.Shooter && Chosen.Shooter==3 &&
        !State.Units[OtherHeavy].Strike.Active() && State.Units[3].Strike.Target==Mark && Unspent(),
        TEXT("mixed selection and preview agree on exactly one available gunner"));
    Verify(IssueRocketStrike(0,Selected,Mark).Check==ERocketCheck::Assigned && !State.Units[OtherHeavy].Strike.Active(),
        TEXT("a repeated mixed selection cannot fan out onto the second heavy"));
    Verify(IssueRocketStrike(0,{3},Mark+FVector(0.,2300.,0.)).Check==ERocketCheck::Assigned &&
        State.Units[3].Strike.Target==Mark,TEXT("second click cannot replace or queue another strike"));
    const auto SavedOrder=State.Units[3].Order;
    PlanSupport(0);
    const float FirstPreparation=State.Units[3].Pending.StoryStamp;
    Verify(FirstPreparation==State.Time,TEXT("first rocket records its preparation time"));
    Verify(State.Units[3].Pending.IsPlayerStrike() && State.Units[3].Pending.Beneficiary==INDEX_NONE &&
        State.Units[3].Pending.RocketAim==Mark && State.Units[3].Kit.Rounds==8,
        TEXT("no sighting or live enemy required, windup reserves without spending"));
    Release();
    Verify(!State.Units[3].Strike.Active() && State.Units[3].Strike.LastLaunch==State.Time &&
        State.Projectiles.Num()==1 && State.Projectiles[0].IsPlayerStrike() && State.Projectiles[0].RocketAim==Mark &&
        State.Units[3].Kit.Rounds==7 && State.Units[OtherHeavy].Kit.Rounds==8,
        TEXT("one actual launch consumes one task and one rocket"));
    Verify(State.Projectiles.Num()==1 && State.Projectiles[0].StoryStamp==FirstPreparation,
        TEXT("projectile retains the windup identity after release"));
    State.Time+=.55f;
    TickOrdnance();
    State.Projectiles.Reset();
    for(int32 I=0;I<40;++I){State.Time+=.2f; PlanSupport(0); TickOrdnance();}
    Verify(State.Units[3].Order.Kind==SavedOrder.Kind && State.Units[3].Order.Slot==SavedOrder.Slot &&
        State.Units[3].Order.Anchor==SavedOrder.Anchor && State.Units[3].Kit.Rounds==7 && State.Projectiles.IsEmpty(),
        TEXT("ordinary move intent retained, no automatic second shot at an empty designation"));
    Verify(IssueRocketStrike(0,{3},Mark).Valid(),TEXT("a new click can order another strike after launch"));
    PlanSupport(0);
    const float SecondPreparation=State.Units[3].Pending.StoryStamp;
    Verify(SecondPreparation==State.Time && SecondPreparation>FirstPreparation,
        TEXT("second shot by the same gunner has a fresh windup identity"));
    Release();
    Verify(State.Units[3].Kit.Rounds==6 && State.Projectiles.Num()==1,TEXT("second explicit task spends exactly one more"));

    // Do not promise the last round if a normal autonomous launch is already
    // winding up. A new task must not consume or cancel that older throw.
    OpenFirePosition();
    PlanSupport(0);
    Verify(State.Units[3].Pending.StoryStamp==State.Time,TEXT("autonomous rocket records its preparation time"));
    State.Units[3].Kit.Rounds=1;
    Verify(State.Units[3].Pending.IsRocket() && !State.Units[3].Pending.IsPlayerStrike() &&
        IssueRocketStrike(0,{3},Mark).Check==ERocketCheck::Empty && !State.Units[3].Strike.Active(),
        TEXT("an autonomous launch has priority over double booking its last round"));
    State.Units[3].Kit.Rounds=8;
    Verify(IssueRocketStrike(0,{3},Mark).Valid() && !State.Units[3].Pending.IsPlayerStrike(),
        TEXT("another round can be designated while autonomous launch is pending"));
    Release();
    Verify(State.Units[3].Kit.Rounds==7 && State.Units[3].Strike.Target==Mark && State.Units[3].Strike.LastLaunch<0.f,
        TEXT("an earlier autonomous release cannot complete a new player designation"));
    QuietRange();
    SecondHeavy();
    State.Units[3].Kit.Rounds=0;
    Verify(IssueRocketStrike(0,Selected,Mark).Shooter==OtherHeavy && State.Units[OtherHeavy].Strike.Active(),
        TEXT("selection skips an empty launcher and assigns a loaded one"));
    State.Units[3].Kit.Rounds=8;
    Verify(IssueRocketStrike(0,{3},Mark).Valid() && State.Units[OtherHeavy].Strike.Active(),
        TEXT("separate commands to individual heavies are independent"));
    CancelRocketStrike(0,OtherHeavy);
    Verify(State.Units[3].Strike.Active() && !State.Units[OtherHeavy].Strike.Active() && Unspent(),
        TEXT("cancelling one selected owner leaves the other assignment intact"));

    QuietRange();
    State.Units[3].Kit.Rounds=1;
    State.Units[3].Pressure.CloseUntil=State.Time+3.f;
    IssueRocketStrike(0,{3},Mark);
    PlanSupport(0);
    Verify(State.Units[3].Strike.Active() && !State.Units[3].Throwing() && State.Units[3].Kit.Rounds==1 &&
        State.Units[3].Foot==RangeOrigin && !State.Units[3].HasRoute(),TEXT("close pressure never forces a rush or a launch"));
    State.Time+=3.1f;
    Q.Helper=3;
    PlanSupport(0);
    Verify(!State.Units[3].Throwing() && State.Units[3].Strike.Active(),TEXT("strike waits for rescue duty"));
    Q.Helper=INDEX_NONE;
    PlanSupport(0);
    Verify(State.Units[3].Pending.IsPlayerStrike(),TEXT("last round is available to a deliberate player command"));
    State.Units[3].Suppression=85.f;
    State.Time+=.1f;
    TickOrdnance();
    Verify(State.Units[3].Strike.Active() && !State.Units[3].Throwing() && State.Units[3].Kit.Rounds==1,
        TEXT("danger aborts a windup before release, retaining the command"));
    State.Units[3].Suppression=0.f;
    State.Time+=2.f;
    PlanSupport(0);
    State.Units[0].Foot=Mark;
    Release();
    Verify(State.Units[3].Strike.Active() && !State.Units[3].Throwing() && State.Units[3].Kit.Rounds==1 && State.Projectiles.IsEmpty(),
        TEXT("friend arriving at release postpones the same task"));
    State.Units[0].Foot=Initial[0].Foot;
    State.Time+=2.f;
    PlanSupport(0);
    Release();
    Verify(State.Projectiles.Num()==1 && State.Units[3].Kit.Rounds==0 && !State.Units[3].Strike.Active(),
        TEXT("safe retry releases once even after multiple interruptions"));

    QuietRange();
    State.Units[3].Order.Kind=ECombatOrder::Attack;
    IssueRocketStrike(0,{3},Mark);
    PlanSupport(0);
    CancelRocketStrike(0,3);
    Release();
    Verify(Unspent() && !State.Units[3].Strike.Active() && State.Units[3].Order.Attacking(),
        TEXT("cancel just the queued strike while preserving the attack order"));
    QuietRange();
    State.Units[3].Order={};
    IssueRocketStrike(0,{3},Mark);
    PlanSupport(0);
    IssueOrder(0,{3},ECombatOrder::Auto,FVector::ZeroVector);
    Release();
    Verify(Unspent() && !State.Units[3].Strike.Active(),TEXT("return to AI cancels an unreleased strike even without movement orders"));
    QuietRange();
    State.Units[3].Position={};
    State.Units[3].Path={SavedOrder.Slot};
    State.Units[3].Move=FVector(0.,310.,0.);
    State.Units[3].Action=EA::Move;
    IssueRocketStrike(0,{3},Mark);
    PlanSupport(0);
    Release();
    Verify(Unspent() && State.Units[3].Strike.Active() && State.Units[3].HasRoute() &&
        State.Units[3].Path[0]==SavedOrder.Slot,TEXT("an unprotected mover retains the strike and keeps moving"));
    QuietRange();
    State.Units[3].Position={};
    State.Units[3].Action=EA::Move;
    State.Units[3].Pressure.bLocalDanger=true;
    IssueRocketStrike(0,{3},Mark);
    PlanSupport(0);
    Verify(Unspent() && State.Units[3].Strike.Active(),TEXT("exposed gunner under threat does not stop moving to shoot"));
    QuietRange();
    IssueRocketStrike(0,{3},Mark);
    PlanSupport(0);
    State.Units[3].Health=0;
    DownFighter(State.Units[3],Mark);
    Release();
    Verify(Unspent() && !State.Units[3].Strike.Active(),TEXT("incapacitation clears a pending strike with no ammo loss"));
    QuietRange();
    IssueRocketStrike(0,{3},Mark);
    ClearOrdnance();
    Verify(!State.Units[3].Strike.Active(),TEXT("no player strike survives a round boundary"));

    // Exercise both surfaces using the real fixed-step flight, not just the
    // scatter sampler. Vary the encounter seed, keep the lane unobstructed.
    const FVector FacePoint=Mark+FVector(0.,0.,520.);
    const FVector FaceNormal(-1.,0.,0.);
    auto CheckPlayerAccuracy=[&](bool Wall)
    {
        constexpr int Trials=16384;
        const auto Target=Wall?FacePoint:Mark;
        const auto Normal=Wall?FaceNormal:FVector::ZeroVector;
        int Arrived=0,Near=0,Far=0,WrongFloor=0;
        const TGuardValue<bool> QuietTrace(bTrace,false);
        const TGuardValue<int32> OriginalSeed(State.Seed,State.Seed);
        for(int I=0;I<Trials;++I)
        {
            QuietRange();
            State.Seed=31007+I+(Wall?Trials:0);
            if(!IssueRocketStrike(0,{3},Target,Normal).Valid())continue;
            PlanSupport(0);
            Release();
            if(State.Projectiles.Num()!=1 || State.Units[3].Kit.Rounds!=7 || State.Units[3].Strike.Active())continue;
            auto P=State.Projectiles[0];
            if(P.RocketAim!=Target || !P.IsPlayerStrike() || P.bWallStrike!=Wall)continue;
            const int Steps=FMath::CeilToInt(P.Fuse*ClockHz);
            for(int J=0;J<Steps;++J)
            {
                if(!IntegrateProjectile(P,FixedStep,false))continue;
                const double Error=FVector::Dist2D(P.Position,Target);
                Near+=Error<=500.;
                Far+=Error<=1000.;
                WrongFloor+=Wall && (FMath::Abs(P.Position.Z-Target.Z)>66. || P.ImpactNormal.Dot(Normal)<.95);
                ++Arrived;
                break;
            }
        }
        UE_LOG(LogCombat,Display,TEXT("designation_accuracy %s samples=%d impacts=%d within5=%d within10=%d wrong_height=%d"),
            Wall?TEXT("wall"):TEXT("ground"),Trials,Arrived,Near,Far,WrongFloor);
        Verify(Arrived==Trials && WrongFloor==0,Wall?TEXT("upper-wall strikes make physical contact at height"):
            TEXT("designated ground strikes reach physical terrain"));
        Verify(FMath::Abs(double(Near)/Trials-.5)<.02 && FMath::Abs(double(Far)/Trials-.9)<.02,
            Wall?TEXT("wall designation actual 5 m and 10 m quantiles"):TEXT("ground designation actual 5 m and 10 m quantiles"));
    };
    Verify(FMath::Abs(FCombatThrow::DesignatedRadius(.5)-500.)<.01 &&
        FMath::Abs(FCombatThrow::DesignatedRadius(.9)-1000.)<.01,TEXT("manual dispersion is calibrated independently"));
    CheckPlayerAccuracy(false);

    auto* Facade=NewObject<UBoxComponent>(this);
    Facade->SetBoxExtent(FVector(14.,8500.,550.));
    Facade->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Facade->SetCollisionResponseToAllChannels(ECR_Ignore);
    Facade->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
    Facade->SetCanEverAffectNavigation(false);
    Facade->SetWorldLocation(FacePoint-FaceNormal*14.);
    Facade->RegisterComponent();
    QuietRange();
    Verify(!IssueRocketStrike(0,{3},FacePoint,FaceNormal).Valid(),TEXT("a vertical prop is not a building"));
    Facade->ComponentTags.Add(UCombatDestructionComponent::WallTag());
    Verify(!CheckRocketStrike(0,{3},FacePoint,FVector::UpVector).Valid() &&
        !CheckRocketStrike(0,{3},FacePoint+FVector(28.,0.,0.),-FaceNormal).Valid(),
        TEXT("no striking the roof or the back side through the building"));
    Verify(CheckRocketStrike(0,{3},FacePoint,FaceNormal).Valid() &&
        !CheckRocketStrike(0,{3},Mark+FVector(1200.,0.,0.)).Valid(),TEXT("the target face is allowed, the ground behind it is blocked"));
    CheckPlayerAccuracy(true);
    QuietRange();
    IssueRocketStrike(0,{3},FacePoint,FaceNormal);
    PlanSupport(0);
    const auto AimBefore=State.Units[3].Pending.End;
    State.Units[3].Suppression=82;
    State.Time+=.1f;
    TickOrdnance();
    State.Units[3].Suppression=0;
    State.Time+=2.f;
    PlanSupport(0);
    Verify(State.Units[3].Strike.OnWall() && State.Units[3].Pending.IsPlayerStrike() &&
        State.Units[3].Pending.End.Equals(AimBefore,.01),TEXT("retry preserves the picked floor and shot dispersion"));
    Facade->DestroyComponent();
    Release();
    Verify(!State.Units[3].Strike.Active() && Unspent() && State.Units[3].Strike.LastWallLost==State.Time,
        TEXT("destroyed target cancels at release instead of shooting the floor"));
    RangeCover->DestroyComponent();
    RangeFloor->DestroyComponent();

    FirePosition(true);
    PlanSupport(0);
    State.Units[0].Foot=RoutesRef().Ground(FMath::Lerp(State.Units[3].Foot,Q.Contacts[0].Last,.18));
    Release();
    Verify(Unspent() && State.Units[3].Action==EA::Retract,TEXT("cancel and retract if a friendly crosses the RPG ray"));
    FirePosition(false);
    PlanSupport(0);
    Q.Contacts[0].Last.Y+=1300.;
    Release();
    Verify(Unspent(),TEXT("do not fire at an abandoned position"));
    Arrange(90.f);
    auto& Stalled=State.Units[0];
    Stalled.Action=EA::Recover;
    Stalled.Move=FVector::ZeroVector;
    Stalled.RecordIncoming(7,State.Time,true);
    Stalled.Suppression=40.f;
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::ThrowSmoke,TEXT("screen a stalled exposed ally"));
    Stalled.bSheltered=true;
    Release();
    Verify(Unspent(),TEXT("cancel if stalled ally reaches protection"));
    Arrange(90.f);
    State.Units[3].Order.Kind=ECombatOrder::Attack;
    State.Units[3].Order.Anchor=Q.Contacts[0].Last;
    PlanSupport(0);
    Verify(State.Units[3].Action==EA::ThrowFrag,TEXT("attack order permits a frag on a confirmed defender"));
    Q.Contacts[0].bVisual=false;
    Release();
    Verify(Unspent(),TEXT("attack order alone cannot authorize blind support"));
    Arrange(420.f);
    Press();
    Release();
    Verify(State.Projectiles.Num()==1 && State.Units[3].Kit.Smokes==2,TEXT("support works in extended encounters"));
    ClearOrdnance();
    State.Units=Initial;
    HeavyWall->DestroyComponent();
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
        P.Release=State.Time;
        TArray<FVector> Future;
        const FVector Predicted=PreviewLanding(P,&Future);
        ReleaseProjectile(P);
        const int Steps=FMath::RoundToInt(P.Fuse*ClockHz);
        for(int I=1;I<Steps;++I)
        {
            State.Time=P.Release+float(I)*FixedStep;
            TickProjectiles();
        }
        Verify(State.Projectiles.Num()==1 && State.Smoke.IsEmpty() && State.Blasts.IsEmpty(),
            TEXT("first contact does not bypass the fuse"));
        const FVector FinalPoint=State.Projectiles.IsEmpty()?P.Start:State.Projectiles[0].Position;
        State.Time=P.Release+float(Steps)*FixedStep;
        TickProjectiles();
        const bool Correct=P.Kind==EP::Smoke ? State.Smoke.Num()==1 && State.Smoke[0].Origin.Equals(FinalPoint,1.) :
            State.Blasts.Num()==1 && State.Blasts[0].Origin.Equals(FinalPoint,1.);
        Verify(Future.Num()==10 && Future.Last().Equals(FinalPoint,1.) && Predicted.Equals(FinalPoint,1.),
            TEXT("the terrain-only preview includes bounces and the resting location at fuse time"));
        Verify(Correct && State.Projectiles.IsEmpty() && FVector::Dist(FinalPoint,P.End)>10.,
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
    Rocket.Release=State.Time;
    Verify(PreviewLanding(Rocket).Equals(Coarse.Position,.1) && Rocket.Position==Muzzle &&
        State.Projectiles.IsEmpty() && State.Blasts.IsEmpty(),TEXT("the spectator forecasts the panel without firing or moving a projectile"));
    ReleaseProjectile(Rocket);
    for(int I=0;I<12 && !State.Projectiles.IsEmpty();++I)
    {
        State.Time+=FixedStep;
        TickProjectiles();
    }
    Verify(State.Projectiles.IsEmpty() && State.Blasts.Num()==1 && State.Blasts[0].Origin.Equals(Coarse.Position,.1) &&
        State.Blasts[0].Normal.X<-.99,TEXT("RPG detonates once on the first blocking surface"));
    Panel->DestroyComponent();
    ClearOrdnance();
    State.Units[7].Foot=Muzzle+FVector(840.,0.,-100.);
    auto Intercepted=Rocket;
    Verify(IntegrateProjectile(Intercepted,.1f,false) && Intercepted.Position.X<Muzzle.X+840. &&
        Intercepted.Position.X>Muzzle.X+805.,TEXT("a character can intercept a rocket between frames"));
    State.Units=Initial;
    // Exercise authored terrain and real collision, including a tile boundary.
    ImpactGround->ResetGround();
    const FVector Paved=RoutesRef().Ground(FVector(3400.,0.,0.));
    const FVector Soil=RoutesRef().Ground(FVector(4200.,850.,0.));
    const FVector Outside=RoutesRef().Ground(FVector(4100.,0.,0.));
    auto Stamp=[&](FVector P,EP Kind,FVector N=FVector::UpVector)
    {
        FCombatBlast B{P+FVector(0.,0.,5.),State.Time,Kind,N};
        ImpactGround->Excavate(B,State.Seed);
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
    // Both fence ends have occurred in real viewport runs. Pin only
    // the first refuge. All later decisions, smoke and collisions are live.
    for(const auto StartPost:{FVector(-686.65,2405.314,0.),FVector(-483.,2280.,0.)})
    {
        State.Seed=326;
        ResetEncounter();
        BeginDeployment();
        RestoreDeployment();
        Verify(PlaceSoldier(3,FVector(-790.,1760.,10.),true)==ECombatPlacement::Clear,
            TEXT("upper wall approach uses a valid deployment"));
        StartEncounter();
        const FVector Upper(-650.167,-1117.5,540.572);
        const auto Order=IssueRocketStrike(0,{3},Upper,FVector::RightVector);
        Verify(Order.Valid(),TEXT("upper wall visible from the deployment square"));
        const auto& Grid=RoutesRef();
        const int FenceSlot=Grid.Cover.IndexOfByPredicate([&](const auto& Post){
            return FVector::Dist2D(Post.Foot,StartPost)<5.;
        });
        Verify(FenceSlot>=0,TEXT("find the alternate real fence post"));
        if(Order.Valid() && FenceSlot>=0)
        {
            auto& G=State.Units[3];
            const auto Fence=Grid.Cover[FenceSlot];
            const auto Watch=Fence.Foot-Fence.Normal*6000.;
            const int32 Spread=G.Strike.SpreadSeed;
            for(int32 Tick=0;Tick<ClockHz+ClockHz/10 && !State.bFinished;++Tick)StepSimulation();
            G.Position={FenceSlot,Fence.Foot,Fence.Foot,{Watch},false};
            G.Path={Fence.Foot}; G.FinalGoal=Fence.Foot; G.Step=0;
            SetAction(G,EA::GetCover);
            Verify(PlanCrossing(G) && G.Position.Slot==FenceSlot,
                TEXT("the alternate approach starts with a real protected bound"));
            bool Reached=false,Protected=true,Screened=false;
            while(State.SimFrame<42*ClockHz && G.Strike.Active() && !State.bFinished)
            {
                StepSimulation();
                Reached|=FVector::Dist2D(G.Foot,Fence.Foot)<3.;
                Screened|=G.Crossing.bRunning && !G.Crossing.Rays.IsEmpty();
                if(G.Crossing.bRunning)Protected&=G.Moving() && !G.Firing() && !G.Throwing();
            }
            UE_LOG(LogCombat,Display,TEXT("wall_approach slot=%d reached=%d time=%.2f travel=%.2f launch=%.3f stock=%d"),
                FenceSlot,Reached,State.Time,G.Travel*.01,G.Strike.LastLaunch,G.Kit.Rounds);
            Verify(Reached && Screened && Protected && !RoadAudit.Missing && !RoadAudit.OpenStops,
                TEXT("wait for actual screening and run continuously from the fence"));
            Verify(G.Strike.LastLaunch>0.f && G.Strike.SpreadSeed==Spread && G.Kit.Rounds==7 &&
                !G.Strike.Active(),TEXT("upper wall strike reaches a firing post and releases once"));
            for(int32 Tick=0;Tick<ClockHz/2 && !State.bFinished;++Tick)StepSimulation();
            Verify(State.Blasts.ContainsByPredicate([&](const auto& B){
                return B.Kind==EP::RPG && B.Owner==G.Id && B.Born>=G.Strike.LastLaunch &&
                    FMath::Abs(B.Normal.Z)<.3 && FMath::Abs(B.Origin.Y-Upper.Y)<25. &&
                    FMath::Abs(B.Origin.Z-Upper.Z)<70.;
            }),TEXT("upper wall strike impacts the selected storey"));
        }
    }
    UE_LOG(LogCombat,Display,TEXT("support_test cases=%d failures=%d"),Cases,Failures);
    return Failures==0;
}

FVector ACombatBattleSimulation::ProjectilePreviewTarget() const
{
    const bool Soil=ProjectileView==21 || ProjectileView==23;
    FVector Target=Soil?FVector(4200.,850.,0.):FVector(3400.,0.,0.);
    if(ProjectileView>=20 && ProjectileView<=23 && FParse::Param(FCommandLine::Get(),TEXT("BurstView")))
    {
        FParse::Value(FCommandLine::Get(),TEXT("BurstX="),Target.X);
        FParse::Value(FCommandLine::Get(),TEXT("BurstY="),Target.Y);
    }
    return RoutesRef().Ground(Target);
}

// Render-only fixture. The normal throw preparation, contact recheck,
// release socket, collision and effects run unchanged in the playable world.
void ACombatBattleSimulation::ProjectilePreviewTick()
{
    if(ProjectileView==25 || ProjectileView==26)return;
    if(ProjectileView==27)
    {
        // Three real canisters, staggered so a pooled slot changes owners
        // while another cloud is still active. No tactical smoke is injected.
        if(State.SimFrame==4)for(auto& Unit:State.Units)Unit.Action=ECombatAction::Look;
        // ProjectilePreviewTick is called at 5 Hz.
        constexpr int32 ReleaseTicks[]={5,7,10};
        for(int32 I=0;I<UE_ARRAY_COUNT(ReleaseTicks);++I)
        {
            if(State.SimFrame!=ReleaseTicks[I]*(ClockHz/5))continue;
            FCombatThrow Can;
            Can.Owner=3;
            Can.Kind=ECombatPayload::Smoke;
            Can.Release=State.Time;
            const FVector Point=RoutesRef().Ground(FVector(3400.+(I-1)*1590.,I==1?435.:-275.,0.));
            Can.Position=Can.Previous=Can.Start=Can.End=Point+FVector(0.,0.,Can.Radius());
            Can.bResting=true;
            Can.Fuse=.06f;
            ReleaseProjectile(Can);
        }
        return;
    }
    if(ProjectileView>=20 && ProjectileView<=24)
    {
        if(State.SimFrame==4)
        {
            for(auto& U:State.Units)U.Action=ECombatAction::Look;
        }
        const bool Frag=ProjectileView==22 || ProjectileView==23;
        if(State.SimFrame==ClockHz)
        {
            const FVector P=ProjectilePreviewTarget();
            FCombatThrow Round;
            Round.Owner=3;
            Round.Kind=Frag?ECombatPayload::Frag:ECombatPayload::RPG;
            Round.Release=State.Time;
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
        if(ProjectileView==24 && State.SimFrame==3*ClockHz)
        {
            FCombatThrow R;
            R.Kind=ECombatPayload::Frag;
            R.Owner=3;
            R.Position=RoutesRef().Ground(ProjectilePreviewTarget()+FVector(426.,52.,0.))+FVector(0.,0.,5.);
            Detonate(R);
        }
        if(FParse::Param(FCommandLine::Get(),TEXT("GroundReveal")) && State.SimFrame==int32(ClockHz*2.6f))
            State.Blasts.Reset();
        return;
    }
    const bool Rocket=ProjectileView==1 || ProjectileView==2 || ProjectileView==3 ||
        ProjectileView==6 || (ProjectileView>=8 && ProjectileView!=15);
    // Diagnostics only. Neither wind nor impact positions are changed in a normal match.
    if(State.SimFrame==4 && ProjectileView==12)State.Wind=-State.Wind;
    if(ProjectileView==14 && (State.SimFrame==3*ClockHz || State.SimFrame==4*ClockHz))
    {
        const bool Heavy=State.SimFrame==4*ClockHz;
        const FVector P=RoutesRef().Ground(FVector(Heavy?2540.:4240.,0.,0.));
        State.Blasts.Add({P+FVector(0,0,5),State.Time,Heavy?ECombatPayload::RPG:ECombatPayload::Frag,FVector::UpVector});
    }
    if(ProjectileView==16 && State.SimFrame==3*ClockHz)
    {
        for(auto& U:State.Units)if(U.Team==1){U.bDead=true;U.Health=0;}
    }
    auto& F=State.Units[3];
    const FVector Aim=RoutesRef().Ground(FVector(Rocket?3400.:-680.,0,0));
    if(State.SimFrame==4)
    {
        for(auto& U:State.Units)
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
    if(State.Time<2.6f)
    {
        auto& Q=State.Squads[0];
        Q.Contacts[0]={Aim,State.Time,7,true};
        Q.Contacts[1]={Aim+FVector(0,110.,0),State.Time,8,true};
    }
    if(State.SimFrame==ClockHz && ProjectileView==19)
    {
        // Snow-covered verge next to the town hall. Use the regular projectile sweep.
        FCombatThrow P;
        P.Owner=3;
        P.Kind=ECombatPayload::RPG;
        P.Release=State.Time;
        P.End=RoutesRef().Ground(FVector(1720.,-734.,0.))+FVector(0.,0.,P.Radius());
        P.Launch(FVector(1410.,320.,420.),0.f,0.);
        ReleaseProjectile(P);
        return;
    }
    if(State.SimFrame==ClockHz && ProjectileView==13)
    {
        // Fire from the street towards the actual facade of the town hall.
        FCombatThrow P;
        P.Owner=3;
        P.Kind=ECombatPayload::RPG;
        P.Release=State.Time;
        P.End=FVector(1100.,-2200.,170.);
        P.Launch(FVector(1100.,900.,170.),0.f,0.);
        ReleaseProjectile(P);
        return;
    }
    if(State.SimFrame==ClockHz)
    {
        if(!PrepareThrow(F,Rocket?ECombatPayload::RPG:ECombatPayload::Frag,Aim,ECombatRequest::Attack,7))
            UE_LOG(LogCombat,Error,TEXT("Projectile preview could not start"));
    }
}
#endif
