#include "Combat/CombatBattle.h"
#include "CombatMapData.h"
#include "Combat/CombatInfantry.h"
#include "Combat/CombatEffectsComponent.h"
#include "Combat/CombatGround.h"
#include "Combat/CombatDestruction.h"
#include "Engine/World.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Engine/StaticMeshActor.h"
#include "Kismet/GameplayStatics.h"

DEFINE_LOG_CATEGORY(LogCombat);
using EA=ECombatAction;
namespace
{

FVector Raised(FVector P,float Z){P.Z+=Z;return P;}
double Range(FVector A,FVector B){return FVector::Dist2D(A,B);}
int ForwardSign(int Team){return Team==0?1:-1;}
bool Motion(EA Action)
{
    return Action==EA::Move||Action==EA::Search||Action==EA::Bound||Action==EA::Flank
        ||Action==EA::GetCover||Action==EA::Rescue||Action==EA::Retreat
        ||Action==EA::Peek||Action==EA::Retract||Action==EA::Scatter||Action==EA::Engage||Action==EA::Drag;
}
}

const TCHAR* FCombatFighter::Label() const
{
    switch(Action)
    {
        case EA::ThrowFrag:return TEXT("投手雷");
        case EA::ThrowSmoke:return TEXT("投烟");
        case EA::Launch:return TEXT("发射RPG");
        case EA::BlindFire:return TEXT("盲射");
        case EA::Deploy:return TEXT("准备");
        case EA::Move:return TEXT("移动");
        case EA::Bound:return TEXT("跃进");
        case EA::Flank:return TEXT("迂回");
        case EA::GetCover:return TEXT("找掩体");
        case EA::Scatter:return TEXT("散开");
        case EA::Engage:return Order.Attacking()?TEXT("清剿"):TEXT("室内接敌");
        case EA::Look:return Pressure.bLocalDanger?TEXT("对峙"):Order.bClearing?TEXT("清剿"):TEXT("警戒");
        case EA::Hide:return TEXT("隐蔽");
        case EA::Peek:return TEXT("探身");
        case EA::Retract:return TEXT("缩回");
        case EA::CoverFire:return Kit.IsHeavy()?TEXT("压制"):TEXT("掩护");
        case EA::Shoot:return TEXT("射击");
        case EA::Aim:return TEXT("瞄准");
        case EA::Reload:return TEXT("换弹");
        case EA::Retreat:return TEXT("后撤");
        case EA::Recover:return TEXT("受压");
        case EA::Rescue:return TEXT("救援");
        case EA::Drag:return TEXT("拖回掩体");
        case EA::Dragged:return TEXT("转移中");
        case EA::Aid:return TEXT("急救");
        case EA::Bandage:return TEXT("包扎");
        case EA::Wounded:return TEXT("待救");
        case EA::Lost:return TEXT("阵亡");
        case EA::Search:return TEXT("搜索");
        case EA::Hold:return TEXT("驻守");
        default:return TEXT("警戒");
    }
}

ACombatBattleSimulation::ACombatBattleSimulation()
{
    Effects=CreateDefaultSubobject<UCombatEffectsComponent>(TEXT("OrdnanceEffects"));
    Destruction=CreateDefaultSubobject<UCombatDestructionComponent>(TEXT("Destruction"));
    ImpactGround=CreateDefaultSubobject<UCombatGroundComponent>(TEXT("ImpactGround"));
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.TickGroup=TG_PrePhysics;
    bReplicates=false;
}

ACombatInfantry* ACombatBattleSimulation::SpawnInfantry()
{
    return GetWorld()->SpawnActor<ACombatInfantry>();
}

void ACombatBattleSimulation::BeginPlay()
{
    Super::BeginPlay();
    const FString Problem=MapData?MapData->CheckMap():FString(TEXT("Missing map data"));
    if(!Problem.IsEmpty())
    {
        UE_LOG(LogCombat,Error,TEXT("Combat configuration rejected: %s"),*Problem);
        State.bFinished=true;
        SetActorTickEnabled(false);
        return;
    }
    State.Rules=MapData->CombatRules->Rules;
    State.Seed=State.Rules.Scenario.InitialSeed;
    bTrace=FParse::Param(FCommandLine::Get(),TEXT("CombatTrace"));
    FParse::Value(FCommandLine::Get(),TEXT("CombatSeed="),State.Seed);
    SetupMap();
    RouteProvider=CreateRouteProvider();
    if(!RouteProvider)
    {
        UE_LOG(LogCombat,Error,TEXT("Combat map did not provide a route adapter"));
        SetActorTickEnabled(false);
        return;
    }
    RoutesRef().Build(GetWorld());
    State.Zones[0].Center=RoutesRef().ObjectiveCenter(0);
    State.Zones[1].Center=RoutesRef().ObjectiveCenter(1);
    for(int I=0;I<FCombatRoster::Total;++I)
    {
        auto* Pawn=SpawnInfantry();
        if(!Pawn)
        {
            UE_LOG(LogCombat,Error,TEXT("Map failed to spawn combat infantry slot %d"),I);
            SetActorTickEnabled(false);
            return;
        }
        Figures.Add(Pawn);
        Pawn->Body->AddTickPrerequisiteActor(this);
    }
    ResetEncounter();
#if WITH_EDITOR
    bEvacTest=FParse::Param(FCommandLine::Get(),TEXT("CombatEvacTest"));
    if(FParse::Param(FCommandLine::Get(),TEXT("CombatDeploymentCheck")))
        FParse::Value(FCommandLine::Get(),TEXT("ProjectileView="),ProjectileView);
    FParse::Value(FCommandLine::Get(),TEXT("FractureScene="),FractureScene);
    if(FParse::Param(FCommandLine::Get(),TEXT("CombatFractureTest")))
    {
        const bool Passed=RunFractureTest();
        SetActorTickEnabled(false);
        FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);
        return;
    }
    if(FParse::Param(FCommandLine::Get(),TEXT("CombatSupportTest")))
    {
        const bool Passed=RunSupportTest();
        SetActorTickEnabled(false);
        FPlatformMisc::RequestExitWithStatus(false,Passed?0:1);
        return;
    }
#endif
    if(FParse::Param(FCommandLine::Get(),TEXT("CombatCQBProbe")))
        State.bCQBProbe=ConfigureCQBProbe();
}

bool ACombatBattleSimulation::ConfigureCQBProbe()
{
    // Place a deterministic pair on opposite sides of a real indoor wall.
    // The test only passes when collision denies the initial shot, the local
    // sound report triggers route following, and both subsequently reacquire
    // one another through a real doorway.
    struct FPair {int32 A,B; double Range;};
    TArray<FPair> Pairs;
    for(int32 A=0;A<RoutesRef().Nodes.Num();++A)
    {
        const auto& P=RoutesRef().Nodes[A];
        if(P.Nearby.IsEmpty() || !RoutesRef().IsIndoor(P.Foot))continue;
        for(int32 B=A+1;B<RoutesRef().Nodes.Num();++B)
        {
            const auto& Q=RoutesRef().Nodes[B];
            const double D=Range(P.Foot,Q.Foot);
            if(Q.Nearby.IsEmpty() || !RoutesRef().IsIndoor(Q.Foot) || D<540. || D>1070. ||
                FMath::Abs(P.Foot.Z-Q.Foot.Z)>120. ||
                RoutesRef().Sees(Raised(P.Foot,143.),Raised(Q.Foot,143.)))continue;
            Pairs.Add({A,B,D});
        }
    }
    Pairs.Sort([](const FPair& A,const FPair& B){return A.Range<B.Range;});
    for(const auto& Pair:Pairs)
    {
        const FVector A=RoutesRef().Nodes[Pair.A].Foot,B=RoutesRef().Nodes[Pair.B].Foot;
        TOptional<FVector> EnemyA=B,EnemyB=A;
        if(RoutesRef().Plan(State.Units[0].Foot,A,{},EnemyA,0,true).IsEmpty() ||
           RoutesRef().Plan(State.Units[7].Foot,B,{},EnemyB,0,true).IsEmpty())continue;
        for(auto& F:State.Units)
        {
            F.Path.Reset();F.Position={};F.Target=INDEX_NONE;F.bOverwatch=false;
            if(F.Id!=0 && F.Id!=7){F.Health=0;F.bDead=true;SetAction(F,EA::Lost);continue;}
            F.bDead=false;F.Health=100;F.Ammo=F.Kit.Capacity();F.Suppression=F.Organisation=0;
            F.Stamina=100;F.Seen={};F.CloseContact={};F.bCQBSearch=false;
            F.CQBGoal=FVector::ZeroVector;F.CQBGoalTarget=INDEX_NONE;
            F.Arrival=F.NextShot=F.LastIncoming=F.StopUntil=0;
            F.LastShot=0;F.RespondedAt=-1000;F.LastAction=0;F.LastTransit=0;
            F.LastCQBLog=-1000;F.Burst=F.BurstSize=0;
            F.Lane=F.Number=0;F.Group=F.Id==0?0:1;
            F.Foot=RoutesRef().Nodes[F.Id==0?Pair.A:Pair.B].Foot;
            F.AimPoint=F.Foot;F.FinalGoal=F.Foot;F.Step=0;
            F.bDressing=false;F.Crouch=0;
            F.NextPlan=F.NextCover=F.BoundUntil=0;
            SetAction(F,EA::Look);
            Figures[F.Id]->SetActorLocation(F.Foot);
            Figures[F.Id]->SetActorHiddenInGame(false);
        }
        State.Squads[0]=FCombatSquad();State.Squads[1]=FCombatSquad();
        State.Squads[0].MovingGroup=0;State.Squads[1].MovingGroup=1;
        UE_LOG(LogCombat,Display,TEXT("[CQB TEST] wall-separated pair %.2f %.2f -> %.2f %.2f range=%.1f direct=0"),
            A.X*.01,A.Y*.01,B.X*.01,B.Y*.01,Pair.Range*.01);
        return true;
    }
    UE_LOG(LogCombat,Error,TEXT("[CQB TEST] Could not find a wall-separated pair with reachable doorways"));
    return false;
}

void ACombatBattleSimulation::ResetEncounter()
{
    if(!RouteProvider || Figures.Num()!=FCombatRoster::Total)return;
    const auto& Scenario=State.Rules.Scenario;
    State.Wind=Scenario.Wind;
    State.bDeploying=false;
    State.PreviewId=INDEX_NONE;
    State.DeploymentHistory.Reset();
    State.Time=Remainder=NextSnapshot=State.Aftermath=0;
    State.Winner=-1; State.bFinished=false; State.SimFrame=0;
    ClearOrdnance();
    ImpactGround->ResetGround();
    for(const auto& Pair:State.OriginalCoverHeights)RoutesRef().Cover[Pair.Key].Foot.Z=Pair.Value;
    State.OriginalCoverHeights.Reset();
    if(Destruction->Restore())RoutesRef().RestoreGeometry();
    State.Units.Reset(FCombatRoster::Total);
    State.Shots.Reset();
    Witnesses.Reset();
    State.Rng().Initialize(State.Seed++);
    for(int Side=0;Side<2;++Side)
    {
        State.Squads[Side]=FCombatSquad();
        State.Squads[Side].MovingGroup=Side;
    }
    // Append the new heavy pair after the original roster, preserving existing
    // deployment IDs, spawn points, and the original initial stamina samples.
    for(int32 Id=0;Id<FCombatRoster::Total;++Id)
    {
        const int32 Side=FCombatRoster::TeamFor(Id),I=FCombatRoster::NumberFor(Id);
        const FVector Desired=RoutesRef().SpawnPoint(Side,I);
        int Best=-1;double Value=1.e20;
        for(int J=0;J<RoutesRef().Nodes.Num();++J)
        {
            const auto& N=RoutesRef().Nodes[J]; if(N.Nearby.IsEmpty()) continue;
            double D=Range(N.Foot,Desired);
            if (D>Value)continue;
            for(auto& Other:State.Units)
                if (Range(Other.Foot,N.Foot)<678.) D+=4400.;
            if(D<Value){Value=D;Best=J;}
        }
        if (!RoutesRef().Nodes.IsValidIndex(Best))
        {
            UE_LOG(LogCombat,Error,TEXT("No connected spawn at side %d slot %d"),Side,I);
            State.bFinished=true;return;
        }
        FCombatFighter F;
        F.Team=Side;F.Number=I;F.Id=Id;
        const auto SlotRole=(Side==0?Scenario.Blue:Scenario.Red)[I];
        F.Kit=FCombatLoadout::FromSpec(SlotRole,SlotRole==ECombatRole::Heavy?State.Rules.Heavy:State.Rules.Infantry);
        F.Ammo=F.Kit.Capacity();
        F.PreviousFoot=F.Foot=RoutesRef().Nodes[Best].Foot;
        F.Lane=I<4?0:1;
        F.Group=(I+Side)%2;
        F.Stamina=State.Rng().FRandRange(Scenario.StaminaMin,Scenario.StaminaMax);
        F.AimPoint=State.Zones[F.Lane].Center;
        F.NextShot=Scenario.FirstShotSeconds+Scenario.SlotDelaySeconds*I;
        State.Units.Add(F);
        auto* Fig=Figures[F.Id].Get();
        Fig->SetActorLocation(F.Foot);
        Fig->InitVisuals(Side,F.Kit.IsHeavy());
    }
    UE_LOG(LogTemp,Display,TEXT("Combat roster ready seed=%d slot0 ammo=%d frags=%d role=%d firstShot=%.3f"),
        State.Seed-1,State.Units[0].Ammo,State.Units[0].Kit.Frags,int32(State.Units[0].Kit.Role),State.Units[0].NextShot);
    UE_LOG(LogCombat,Display,TEXT("Round %d ready. %d soldiers. HandGrip=%d Muzzle=%d"),State.Seed-1,State.Units.Num(),
        Figures[0]->Body->DoesSocketExist(TEXT("HandGrip_R")),Figures[0]->Gun->DoesSocketExist(TEXT("Muzzle")));
    if(bTrace)for(const auto& F:State.Units)
        UE_LOG(LogCombat,Display,TEXT("kit %d %s %d %d %d %d"),F.Id,F.Kit.IsHeavy()?TEXT("heavy"):TEXT("infantry"),
            F.Ammo,F.Kit.Frags,F.Kit.Smokes,F.Kit.Rounds);
}

int32 ACombatBattleSimulation::CountActive(int Team) const
{
    int N=0;
    for(const auto& F:State.Units) if (F.Team==Team&&F.Active())++N;
    return N;
}

bool ACombatBattleSimulation::IsInside(int Zone,FVector P) const
{
    return RoutesRef().ContainsObjective(Zone,P);
}

bool ACombatBattleSimulation::HasIndoorPresence() const
{
    for(const auto& F:State.Units)
        if (!F.bDead && RoutesRef().IsIndoor(F.Foot)) return true;
    return false;
}

bool ACombatBattleSimulation::SpectatorCanSee(FVector A,FVector B) const
{
    return RouteProvider && Obscuration(A,B)<FCombatSmoke::BlockThreshold &&
        RoutesRef().Sees(A,B);
}

bool ACombatBattleSimulation::FriendlyClear(const FCombatFighter& From,FVector Start,FVector End) const
{
    for(const auto& Ally:State.Units)
    {
        if (Ally.Team!=From.Team || Ally.Id==From.Id || Ally.bDead)continue;
        const FVector Head=Raised(Ally.Foot,Ally.Active()?Ally.HeadHeight():41.);
        if (FMath::PointDistToSegmentSquared(Head,Start,End)<46.*46.)return false;
        if (FMath::PointDistToSegmentSquared(Head-FVector(0,0,49),Start,End)<48.*48.)return false;
    }
    return true;
}

bool ACombatBattleSimulation::ClearShot(const FCombatFighter& A,const FCombatFighter& B) const
{
    const FVector Start=Raised(A.Foot,A.HeadHeight()-8),End=Raised(B.Foot,B.HeadHeight()-7);
    return VisibleLine(Start,End) && FriendlyClear(A,Start,End);
}

void ACombatBattleSimulation::Sense()
{
    // Update the entire squad radio before anybody chooses a destination. Each
    // remembered contact freezes when line of sight is broken.
    if(State.Time<1.17f)return;
    for(auto& F:State.Units)
    {
        if (!F.Active())continue;
        auto& Q=State.Squads[F.Team];
        int Target=-1;
        bool bTargetVisible=false;
        FCombatContact Observation;
        double Best=1.e20;
        auto& Pressure=F.Pressure;
        if(!Pressure.Pinned(State.Time))Pressure.PinOrigin=F.Foot;
        for(const auto& E:State.Units)
        {
            if(E.Team==F.Team || !E.Active())continue;
            const double D=Range(F.Foot,E.Foot);
            const double MaxSight=(E.Moving()||State.Time-E.LastShot<2.f)?32500.:26500.;
            const bool bVisual=D<=MaxSight*(1.-F.Suppression*.0035) &&
                VisibleLine(Raised(F.Foot,F.HeadHeight()),Raised(E.Foot,E.HeadHeight()));
            // Nearby footsteps and rifle reports carry through an indoor
            // partition. They reveal a search area, never a clear firing lane.
            const bool bLocalAudio=!bVisual && D<1120. && FMath::Abs(F.Foot.Z-E.Foot.Z)<185. &&
                (E.Moving() || E.Firing() || State.Time-E.LastShot<1.55f);
            if (!bVisual&&!bLocalAudio)continue;
            FVector Reported=E.Foot;
            if(bLocalAudio)
            {
                constexpr double Error=175.;
                Reported.X=FMath::GridSnap(Reported.X,Error);
                Reported.Y=FMath::GridSnap(Reported.Y,Error);
            }
            // A vague sound cannot replace a teammate's recent visual fix.
            auto& Contact=Q.Contacts[E.Number];
            if(bVisual || !Contact.bVisual || State.Time-Contact.Stamp>8.f)
                Contact={Reported,State.Time,E.Id,bVisual};
            if(bVisual)
            {
                if(State.Time-Pressure.LastVisual>3.f && !F.Position.bReady)
                    Pressure.PauseUntil=State.Time+(F.Order.Kind==ECombatOrder::Move?3.f:1.6f);
                if(State.Time-E.LastShot<=.35f)
                    Q.ObservedFire[E.Number]={Reported,E.LastShot,E.Id,true};
                Pressure.LastVisual=State.Time;
                if(D<=FCombatPressure::CloseRange)Pressure.CloseUntil=State.Time+2.4f;
                if(D<=5000.)Pressure.LastBearing[E.Number]=State.Time;
            }
            // A visible immediate threat always wins. A sound behind a wall
            // must never lure a soldier away from an enemy in the open.
            const bool Close=bVisual && D<=FCombatPressure::CloseRange;
            const bool InArea=InAttackArea(F.Order,Reported);
            const double Priority=Close?0.:bVisual?50000.:100000.;
            const double Bias=Close?1.:InArea?.40:1.;
            const double Cost=Priority+D*Bias*(F.Target==E.Id?.83:1.)*(bVisual && State.Time-E.LastShot<1.3?.82:1.);
            if(Cost<Best){Target=E.Id;Best=Cost;bTargetVisible=bVisual;Observation={Reported,State.Time,E.Id,bVisual};}
        }
        // Remember bearings for one duck/peek cycle. The two threats need
        // not expose themselves on the very same simulation frame.
        for(int32 A=0;A<UE_ARRAY_COUNT(Q.Contacts);++A)
        {
            if(State.Time-Pressure.LastBearing[A]>1.6f)continue;
            const FVector ToA=(Q.Contacts[A].Last-F.Foot).GetSafeNormal2D();
            for(int32 B=0;B<A;++B)
            {
                if(State.Time-Pressure.LastBearing[B]>1.6f)continue;
                if(ToA.Dot((Q.Contacts[B].Last-F.Foot).GetSafeNormal2D())<-.12)
                    Pressure.CrossfireUntil=State.Time+2.2f;
            }
        }
        F.Target=Target;
        if(Target>=0)
        {
            const bool bContinueSearch=F.bCQBSearch &&
                F.CloseContact.Enemy==Target && !bTargetVisible;
            F.Seen=Observation;
            F.bCQBSearch=!bTargetVisible && Range(F.Foot,State.Units[Target].Foot)<1120. &&
                FMath::Abs(F.Foot.Z-State.Units[Target].Foot.Z)<185.;
            if(!bContinueSearch)
            {
                F.CloseContact=F.Seen;
                F.CQBGoal=FVector::ZeroVector;
                F.CQBGoalTarget=INDEX_NONE;
                if(F.bCQBSearch)F.LastCQBLog=-1000.f;
            }
            // Doorway approaches can take several seconds in a narrow interior.
            // Keep the sound cue alive while the reported enemy is still nearby.
            F.CQBUntil=F.bCQBSearch?State.Time+State.Rules.Decisions.SearchSeconds:0.f;
            if (State.Time-Q.Radio.Stamp>1.2f)
            {
                Q.ContactSince=State.Time;
                if(bTrace)
                {
                    if(F.bCQBSearch)
                    {
                        UE_LOG(LogCombat,Display,TEXT("t=%.1f heard %d->%d %.1f m visual=0 hall=1"),State.Time,F.Id,Target,Range(F.Seen.Last,F.Foot)/100.);
                    }
                    else
                    {
                        UE_LOG(LogCombat,Display,TEXT("t=%.1f contact %d->%d %.1f m visual=1"),State.Time,F.Id,Target,Range(F.Seen.Last,F.Foot)/100.);
                    }
                }
            }
            Q.Radio=F.Seen;
            F.LastThreat=State.Time;
        }
        else if(F.bCQBSearch && State.Time<=F.CQBUntil && F.CloseContact.Enemy>=0 &&
                State.Units.IsValidIndex(F.CloseContact.Enemy) && State.Units[F.CloseContact.Enemy].Active())
        {
            F.Target=F.CloseContact.Enemy;
            F.Seen=F.CloseContact;
        }
        else F.bCQBSearch=false;
    }
    for(auto& F:State.Units)
    {
        if(!F.Active())continue;
        const auto& Q=State.Squads[F.Team];
        F.Order.bClearing=false;
        if(F.Order.Attacking())
        {
            // Clear only reports inside this order's fixed perimeter. A contact
            // moving beyond it never moves the group or its assigned slots.
            const FCombatContact* Report=nullptr;
            for(const auto& C:Q.Contacts)
            {
                if(State.Time-C.Stamp>3.f || !InAttackArea(F.Order,C.Last))continue;
                if(!Report || C.Stamp>Report->Stamp)Report=&C;
            }
            if(Report)
            {
                F.Order.bClearing=true;
                if(F.Target<0 && State.Time-F.Pressure.LastVisual>1.f && State.Time-F.LastIncoming>2.5f)
                    F.Seen=*Report;
            }
        }
        if(F.Target<0 && State.Time-F.Seen.Stamp>.6f && State.Time-Q.Radio.Stamp<1.3f)
        {
            double Best=1.e20;
            for (const auto& C:Q.Contacts)
            {
                if(State.Time-C.Stamp>1.4f || (F.Order.bClearing && !InAttackArea(F.Order,C.Last)))continue;
                const double Cost=Range(F.Foot,C.Last)*(InAttackArea(F.Order,C.Last)?.48:1.)+(State.Time-C.Stamp)*1450.;
                if(Cost<Best){Best=Cost;F.Seen=C;}
            }
            if(F.Seen.Enemy>=0 && State.Units.IsValidIndex(F.Seen.Enemy) && !F.Seen.bVisual &&
               Range(F.Foot,F.Seen.Last)<1120. &&
               FMath::Abs(F.Foot.Z-F.Seen.Last.Z)<185.)
            {
                F.Target=F.Seen.Enemy;
                F.CloseContact=F.Seen;
                F.bCQBSearch=true;
                F.CQBUntil=State.Time+State.Rules.Decisions.SearchSeconds;
            }
        }
        // Radio traffic on another street is intelligence, not a reason to
        // keep returning to the same wall. Recheck only our next short leg.
        auto& Risk=F.Pressure;
        Risk.bLocalDanger=Risk.Pinned(State.Time) || State.Time-F.LastIncoming<2.5f ||
            State.Time-Risk.LastVisual<(F.Order.Kind==ECombatOrder::Move?4.5f:3.f) || F.bCQBSearch;
        if(!Risk.bLocalDanger)
        {
            const FVector Next=F.HasRoute()?F.Foot+(F.Path[F.Step]-F.Foot).GetClampedToMaxSize(350.):F.Foot;
            for(const auto& C:Q.Contacts)
            {
                if(!C.bVisual || State.Time-C.Stamp>2.5f || Range(F.Foot,C.Last)>7800.)continue;
                if(!VisibleLine(Raised(Next,132.),Raised(C.Last,145.)))continue;
                Risk.bLocalDanger=true;
                if(F.Target<0)F.Seen=C;
                break;
            }
        }
        F.bSheltered=State.Time-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds && RoutesRef().Sheltered(F.Foot,F.Seen.Last);
    }
}

void ACombatBattleSimulation::Command(int Side)
{
    auto& Q=State.Squads[Side];
    int N=0, Busy=0;
    float Morale=0;
    for (const auto& F:State.Units)
    {
        if (F.Team!=Side||!F.Active())continue;
        ++N;Morale+=F.Organisation;
        if (F.Stamina<20||F.Suppression>55)++Busy;
    }
    if (!N)return;
    Q.Cohesion=FMath::Clamp(Morale/N-(FCombatRoster::SquadSize-N)*3.5f,0.f,100.f);
    // Keep up to two productive distant firing positions manned. The rest of
    // the section manoeuvres. Release them on contact loss or suppression.
    int32 SupportCount=0;
    const int32 MaxSupport=N>=6?2:(N>=4?1:0);
    for(auto& F:State.Units)
    {
        if(F.Team!=Side || !F.bOverwatch)continue;
        if(!F.Active() || F.Id==Q.Helper || !F.Position.Valid() || State.Time-F.LastShot>9.f ||
           State.Time-F.SupportSince>64.f || F.Suppression>64 || SupportCount>=MaxSupport)
        {
            F.bOverwatch=false;
            F.ReserveUntil=State.Time+12.f;
        }
        else ++SupportCount;
    }
    // Offer the first sustained support position to the machine gunner.
    for(bool Heavy:{true,false})for(auto& F:State.Units)
    {
        if(SupportCount>=MaxSupport)break;
        if(F.Kit.IsHeavy()!=Heavy || F.Order.Active())continue;
        if(F.Team!=Side || !F.Active() || F.bOverwatch || F.Id==Q.Helper || F.ReserveUntil>State.Time ||
            !F.Position.bReady || State.Time-F.LastShot>1.f || F.LastShot<F.Arrival ||
            Range(F.Foot,F.BurstTarget.Last)<(Heavy?4800.:9000.))continue;
        F.bOverwatch=true;
        F.SupportSince=State.Time;
        ++SupportCount;
    }
    if (Q.bWithdrawing && State.Time>Q.RallyUntil)
    {
        Q.bWithdrawing=false;
        for(auto& F:State.Units)if(F.Team==Side)F.NextPlan=0;
    }
    if(!Q.bWithdrawing && State.Time>Q.NextWithdrawal && (Q.Cohesion<42||Busy>=4))
    {
        Q.bWithdrawing=true;Q.RallyUntil=State.Time+5.8f;Q.NextWithdrawal=State.Time+29;
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("t=%.1f team=%d rally %.0f"),State.Time,Side,Q.Cohesion);
    }
    if(State.Time>=Q.SwitchAfter)
    {
        const int Other=1-Q.MovingGroup;
        if(State.Time-Q.LastSupport[Other]<State.Rules.Decisions.FireWindow || State.Time-Q.Radio.Stamp>2.f || State.Time>Q.SwitchAfter+1.2f)
        {
            Q.MovingGroup=Other;
            Q.SwitchAfter=State.Time+3.8f;
        }
    }
    AssignRescue(Side);
    if(!State.bCQBProbe)PlanSupport(Side);
    if(State.Time>=Q.NextCoordination)
    {
        Q.NextCoordination=State.Time+.8f;
        CoordinateSearch(Side);
    }
}

FVector ACombatBattleSimulation::Destination(FCombatFighter& F) const
{
    if(F.Order.Active())return F.Order.Slot;
    return F.SearchUntil>0?F.SearchPoint:F.Foot;
}

bool ACombatBattleSimulation::HasUnfinishedTask(const FCombatFighter& F) const
{
    return F.Order.Active()?!(F.Order.bArrived || AtOrderedPosition(F)):
        F.SearchUntil>0 && Range(F.SearchPoint,F.Foot)>155.;
}

void ACombatBattleSimulation::LetGo(FCombatFighter& F)
{
    F.Position={};
    F.Path.Reset();
    F.NextPlan=0;
    F.NextCover=State.Time;
}

bool ACombatBattleSimulation::TakeCover(FCombatFighter& F,FVector Goal,ECoverMove Order)
{
    const bool Advance=Order==ECoverMove::Advance;
    const bool Back=Order==ECoverMove::Withdraw;
    const FVector Threat=F.Seen.Last;
    const double Left=Range(F.Foot,Goal);
    const bool Interior=RoutesRef().IsIndoor(F.Foot);
    const bool OnPoint=!HasUnfinishedTask(F);
    const bool MoveOrder=F.Order.Kind==ECombatOrder::Move;
    const bool Pinned=F.Pressure.Pinned(State.Time);
    const bool Distant=Range(F.Foot,Threat)>6000.;
    const bool InRoad=RoutesRef().Road(F.Foot);
    const double Reach=Pinned?275.:Advance?(MoveOrder?695.:Interior?740.:Distant?3020.:1350.):
        Back?1160.:Interior?680.:MoveOrder?1200.:Distant?2060.:1560.;
    struct FChoice
    {
        int32 Slot;
        double Cost;
        bool bDirect;
        FVector Peek;
        bool bCanFire;
    };
    TArray<FChoice> Choices;
    for(int J=0;J<RoutesRef().Cover.Num();++J)
    {
        const auto& N=RoutesRef().Cover[J];
        if(N.Surface.IsNone())continue;
        const FVector P=N.Foot;
        const double D=Range(P,F.Foot);
        if(!Pinned && !Back && State.Time<F.AvoidUntil && Range(P,F.BlockedAt)<(Interior?210.:340.))continue;
        const bool Returning=State.Time-F.Pressure.LeftShelter<13.f &&
            Range(P,F.Pressure.LastShelter)<(Interior?210.:450.);
        if(Returning && !Back && !Pinned && (Advance || (!F.bIncomingHit && State.Time-F.LastIncoming>1.f)))continue;
        if(D>Reach || (J==F.Position.Slot) || (D<230. && (Advance||Back)))continue;
        const double Progress=Left-Range(P,Goal);
        const double Gain=Range(P,Threat)-Range(F.Foot,Threat);
        const bool AtGoal=F.Order.Active()?Range(P,Goal)<(Interior?190.:355.) &&
            (!F.Order.Attacking() || InAttackArea(F.Order,P)):Range(P,Goal)<340.;
        // A defensive relocation must actually break contact, not advance
        // through a threat on the way to a flank or a different doorway.
        if(Pinned && (Advance || !F.Pressure.CanReachWhilePinned(P) || Gain< -20. ||
           (State.Time<F.Pressure.CrossfireUntil && D>175.)))continue;
        if(!Advance && !Back && !Pinned && Gain< -(MoveOrder?185.:445.) && Range(P,Threat)<4250.)continue;
        if(!Advance && !Back && Distant && !Pinned && !OnPoint && State.Time-F.LastIncoming>2.f &&
           Progress< -165.)continue;
        if(!Advance && !Back && Distant && F.AtCover() && D>640. && State.Time-F.LastIncoming>1.f)continue;
        if (Advance && Progress<(AtGoal?40.:MoveOrder?115.:Interior?110.:Distant?565.:255.))continue;
        if(Advance && !AtGoal && D>650. && !RoutesRef().IsIndoor(P) &&
           Progress<D*.45)continue;
        // Keep the two approaches distinct when a clear alternative exists.
        if (!F.Order.Active() && Advance && !AtGoal && !OnPoint && ((F.Lane==0 && P.Y>690.) ||
            (F.Lane==1 && P.Y< -520.)))continue;
        if (!Back && !Advance && !AtGoal && !Pinned && Progress< -565. && State.Time-F.LastIncoming>1.f)continue;
        if (Back && Gain<230.)continue;
        if (!Back && OnPoint && !AtGoal && D>640.)continue;
        if (!Back && F.Order.bArrived && Range(P,F.Order.Slot)>710.)continue;
        if (!Back && F.Order.Attacking() && OnPoint && !InAttackArea(F.Order,P) && State.Time-F.LastIncoming>1.5f)continue;
        if(!Interior && !AtGoal && Range(P,Threat)<1800. && Gain<0.) continue;
        if (Range(P,Threat)<(RoutesRef().IsIndoor(P)?535.:960.) && Gain<85.)continue;
        if (N.Normal.Dot((P-Threat).GetSafeNormal2D())<.06)continue;
        double Spacing=0.;
        bool Taken=false;
        for(const auto& O:State.Units)
        {
            if(O.Id==F.Id || !O.Active() || O.Team!=F.Team)continue;
            const double Limit=RoutesRef().IsIndoor(P)?221.:AtGoal?376.:594.;
            const double Gap=O.Position.Valid()?FMath::Min(Range(P,O.Position.Hide),Range(P,O.Position.Fire)):
                O.HasRoute()?Range(P,O.FinalGoal):Range(P,O.Foot);
            if(Gap<Limit || Range(P,O.Foot)<Limit*.62){Taken=true;break;}
            Spacing+=FMath::Max(0.,Limit*1.58-Gap)*.9;
        }
        const auto& Evac=State.Squads[F.Team].Evac;
        if(Evac.Slot>=0 && (Range(P,Evac.PatientSpot)<170. || Range(P,Evac.MedicSpot)<170.))continue;
        if(Taken || !RoutesRef().Sheltered(P,Threat))continue;
        const bool Direct=RoutesRef().CanPass(F.Foot,P);
        if(Pinned && !Direct)continue;
        // Never scatter across a road to change walls. A planned crossing
        // belongs to a supported advance or an evacuation.
        if(!Advance && !Back && !InRoad && D>390. &&
           (RoutesRef().Road((P+F.Foot)*.5) || RoutesRef().Road(FMath::Lerp(F.Foot,P,.33))))continue;
        double Cost=D*(Advance?(Distant?.52:.78):1.)+(Direct?0.:600.)+Spacing;
        if (Back)Cost-=Gain*.86;
        else if (Advance)Cost-=Progress*(Distant?1.13:.92);
        else Cost-=Progress*(Distant && !MoveOrder?.57:.17);
        if(!Advance && !Back && D>560.)Cost+=(D-560.)*.5;
        if(Advance && AtGoal)Cost-=545.;
        if(!F.Order.Active() && !Back && ((F.Lane==0 && P.Y>450.)||(F.Lane==1 && P.Y< -430.)))Cost+=940.;
        Choices.Add({J,Cost,Direct,P,false});
    }
    Choices.Sort([](const FChoice& A,const FChoice& B){return A.Cost<B.Cost;});
    if (Choices.Num()>32)Choices.SetNum(32,EAllowShrinking::No);
    // Prefer a nearby firing solution. A blind wall is still useful under fire.
    for(auto& C:Choices)
    {
        if (Back)break;
        C.bCanFire=RoutesRef().FireStep(C.Slot,Threat,C.Peek);
        if (C.bCanFire)
        {
            C.Cost-=Advance?485.:Pinned?45.:650.;
            for (const auto& Ally:State.Units)
                if (Ally.Team==F.Team && Ally.Id!=F.Id && Ally.Active() && Ally.Position.Valid() &&
                    Range(C.Peek,Ally.Position.Fire)<(Interior?171.:334.)) C.Cost+=1800.;
        }
    }
    Choices.Sort([](const FChoice& A,const FChoice& B){return A.Cost<B.Cost;});
    for(const auto& C:Choices)
    {
        // A soldier already securing an area changes cover to gain a firing
        // lane, never just to approach the last known enemy location.
        if(OnPoint && F.Order.bClearing && !Back && !C.bCanFire && !Pinned &&
           State.Time-F.LastIncoming>1.5f)continue;
        const auto& N=RoutesRef().Cover[C.Slot];
        const double D=Range(F.Foot,N.Foot);
        if(!C.bDirect)
        {
            if(!AssignPath(F,N.Foot,true))continue;
            double Detour=0.;
            FVector Prev=F.Foot;
            for(const FVector& P:F.Path){Detour+=Range(Prev,P);Prev=P;}
            if (Detour>FMath::Min(Reach+60.,D*1.42+155.) || Range(Prev,N.Foot)>10.){F.Path.Reset();continue;}
        }
        else
        {
            F.Path={N.Foot};F.Step=0;
            F.FinalGoal=N.Foot;
        }
        bool Safe=true;
        FVector From=F.Foot;
        for(const FVector& To:F.Path)
        {
            if(!SafeLeg(F,From,To,!Advance)){Safe=false;break;}
            From=To;
        }
        if(!Safe){F.Path.Reset();continue;}
        if(!Back && F.AtCover())F.Pressure.LeaveShelter(F.Position.Hide,State.Time);
        if(!Advance && State.Time-F.Pressure.LeftShelter<8.f && Range(N.Foot,F.Pressure.LastShelter)<530.)
            F.Pressure.RegroupUntil=State.Time+12.f;
        F.Position={C.Slot,N.Foot,C.Peek,F.Seen,false};
        F.NextPlan=State.Time+FMath::Max(2.2f,float(D/(Advance?160.:240.))+1.55f);
        F.BoundUntil=0;
        F.NextCover=State.Time+1.4f;
        if(Back) F.RetreatUntil=State.Time+5.6f;
        SetAction(F,Back?EA::Retreat:Advance?EA::Bound:EA::GetCover);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("reserve %.2f %d %d %.2f %.2f %.1f %d %s %s"),
            State.Time,F.Id,C.Slot,N.Foot.X*.01,N.Foot.Y*.01,D*.01,C.bCanFire,*N.Surface.ToString(),F.Label());
        return true;
    }
    F.NextCover=State.Time+State.Rng().FRandRange(.62f,1.12f);
    return false;
}

bool ACombatBattleSimulation::StartPeek(FCombatFighter& F)
{
    auto& P=F.Position;
    const auto& Q=State.Squads[F.Team];
    double Best=1.e20;
    bool Found=false;
    for (const auto& C:Q.Contacts)
    {
        const float Age=State.Time-C.Stamp;
        if(C.Enemy<0 || !C.bVisual || Age>8.f)continue;
        const bool Screened=Obscuration(Raised(P.Hide,145.),Raised(C.Last,146.))>=FCombatSmoke::BlockThreshold;
        if(Age>4.3f && !Screened)continue;
        // Do not use an invisible enemy's current location as a target.
        const double D=Range(P.Hide,C.Last);
        const bool Close=D<=FCombatPressure::CloseRange && Age<1.f;
        const double Value=D*.17+Age*720.-(F.Target==C.Enemy?640.:0.)
            -(Close?10000.:InAttackArea(F.Order,C.Last)?2050.:0.);
        if (Value>=Best || D<130. || !RoutesRef().Sheltered(P.Hide,C.Last))continue;
        FVector Step;
        if (!RoutesRef().FireStep(P.Slot,C.Last,Step))continue;
        bool Occupied=false;
        for (const auto& O:State.Units)
        {
            if(O.Id==F.Id || !O.Active())continue;
            if (Range(O.Foot,Step)<(RoutesRef().IsIndoor(Step)?112.:210.) ||
                (O.Team==F.Team && O.Position.Valid() && Range(O.Position.Fire,Step)<(RoutesRef().IsIndoor(Step)?172.:306.)))
            { Occupied=true;break; }
        }
        if(Occupied||!FriendlyClear(F,Raised(Step,145),Raised(C.Last,146)))continue;
        P.Fire=Step;P.Watch=C;Best=Value;Found=true;
    }
    if(!Found)return false;
    F.AimPoint=P.Watch.Last;
    F.Path={P.Fire}; F.Step=0; F.FinalGoal=P.Fire;
    F.ExposeUntil=State.Time+1.85f;
    SetAction(F,EA::Peek);
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("peek %.2f %d %d %.2f %.2f %.2f"),State.Time,F.Id,P.Slot,
        Range(P.Hide,P.Fire)*.01,P.Watch.Last.X*.01,P.Watch.Last.Y*.01);
    return true;
}

void ACombatBattleSimulation::PullBack(FCombatFighter& F)
{
    F.Burst=0;
    F.bDirectRoomFire=F.bDefensiveFire=false;
    F.NextShot=State.Time+State.Rng().FRandRange(F.Kit.Weapon.PauseMin,F.Kit.Weapon.PauseMax)+F.Suppression*.014f;
    if(!F.Position.Valid())
    {
        F.Path.Reset();
        SetAction(F,EA::Look);
        return;
    }
    F.Path={F.Position.Hide}; F.Step=0; F.FinalGoal=F.Position.Hide;
    F.TuckUntil=State.Time+.38f;
    F.ExposeUntil=State.Time+1.8f;
    SetAction(F,EA::Retract);
}

bool ACombatBattleSimulation::HandleCover(FCombatFighter& F,FVector Goal)
{
    auto& P=F.Position;
    auto& Q=State.Squads[F.Team];
    if(!P.Valid())return false;
    if(F.Firing()) return true;
    if(F.Action==EA::Retract)
    {
        if(!F.AtCover() || State.Time<F.TuckUntil)
        {
            if(State.Time<F.ExposeUntil) return true;
            LetGo(F);return false;
        }
        F.Foot=P.Hide;
        const bool Protected=RoutesRef().Sheltered(F.Foot,P.Watch.Last);
        if(!Protected)
        {
            // A newly raised crater rim can expose a previously safe stance.
            // Give up this slot and seek another before the next peek.
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("cover_lost %.2f %d %d"),State.Time,F.Id,P.Slot);
            F.bSheltered=false;
            F.BlockedAt=P.Hide;
            F.AvoidUntil=State.Time+3.f;
            LetGo(F);
            SetAction(F,EA::Look);
            return false;
        }
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("tucked %.2f %d %d %d %.2f"),
            State.Time,F.Id,P.Slot,Protected,F.Crouch);
        SetAction(F,EA::Hide);
    }
    if(F.Exposing())
    {
        F.AimPoint=P.Watch.Last;
        if (State.Time>=F.ExposeUntil || F.Suppression>69 || State.Time-P.Watch.Stamp>8.6f)
        {
            PullBack(F);return true;
        }
        if(F.Action==EA::Peek)
        {
            if(Range(F.Foot,P.Fire)>10. || F.Crouch>.04f)return true;
            SetAction(F,EA::Aim);
            F.AimFrom=State.Time;
            return true;
        }
        if(State.Time-F.AimFrom<.17f+.0015f*F.Suppression)return true;
        // A new visual can replace the last observation only while the original
        // hide point still protects against the new direction.
        if(F.Target>=0 && F.Seen.bVisual && ClearShot(F,State.Units[F.Target]) && RoutesRef().Sheltered(P.Hide,F.Seen.Last))
        {
            P.Watch=F.Seen;
            F.AimPoint=P.Watch.Last;
        }
        const FVector Start=Raised(F.Foot,145.), End=Raised(P.Watch.Last,146.);
        if(F.Ammo<F.Kit.MinBurst() || !RoutesRef().Sees(Start,End) || !FriendlyClear(F,Start,End) ||
            !RoutesRef().Sheltered(P.Hide,P.Watch.Last))
        {
            PullBack(F);return true;
        }
        F.BurstTarget=P.Watch;
        StartBurst(F,!F.Kit.IsHeavy() && F.Target==P.Watch.Enemy && F.Group==Q.MovingGroup?EA::Shoot:EA::CoverFire);
        return true;
    }
    if(!F.AtCover())
    {
        if(!F.HasRoute() || State.Time>=F.NextPlan)
        {
            F.BlockedAt=P.Hide;
            F.AvoidUntil=State.Time+6.5f;
            LetGo(F);
            F.NextCover=State.Time+.45f;
            return false;
        }
        return true;
    }
    if(!P.bReady)
    {
        F.Foot=P.Hide;
        P.bReady=true;
        F.Arrival=State.Time;
        F.Path.Reset();
        F.TuckUntil=State.Time+State.Rng().FRandRange(.44f,1.08f);
        F.NextBound=State.Time+(F.Order.Kind==ECombatOrder::Move?
            State.Rng().FRandRange(5.2f,8.4f):State.Rng().FRandRange(3.1f,5.4f));
        if (F.Action==EA::Retreat)F.NextBound=State.Time+6.f;
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("arrived %.2f %d %d %d"),State.Time,F.Id,P.Slot,RoutesRef().Sheltered(F.Foot,P.Watch.Last));
    }
    if (State.Time<F.TuckUntil){SetAction(F,EA::Hide);return true;}
    if(F.Ammo<F.Kit.MinBurst() || (F.bDressing && State.Time-F.LastHit>1.5f) || F.Suppression>58 || F.Stamina<12)
        return false;
    const bool Here=!HasUnfinishedTask(F);
    const bool Disengaged=!F.Pressure.bLocalDanger && State.Time-F.LastShot>3.3f && State.Time-F.LastIncoming>3.f;
    const bool Unsafe=State.Time-F.Seen.Stamp<1.8f && !F.bSheltered &&
        (State.Time-F.LastIncoming<1.f || (F.Target>=0 && State.Time-F.Arrival>2.4f));
    if(Unsafe && State.Time>=F.NextCover && TakeCover(F,Goal,ECoverMove::Scatter))return true;
    // A ready heavy covering a teammate can use a squad sighting without
    // crossing the street for a personal view. Use the existing protected
    // firing step and retain all normal exposure and withdrawal checks.
    if(F.Kit.Rounds>1 && !F.bDressing && !F.Pressure.Pinned(State.Time) &&
       State.Time>=F.NextShot && State.Time>=F.NextThrow && F.Suppression<38 && F.Health>=22 &&
       F.Stamina>=19.f && Q.Helper!=F.Id && !Q.bWithdrawing &&
       State.Time-Q.Radio.Stamp<4.2f && StartPeek(F))return true;
    if(!Here && !F.bOverwatch && !Q.bWithdrawing)
    {
        if(Disengaged && State.Time>=F.Pressure.PauseUntil && State.Time>=F.Pressure.RegroupUntil && State.Time>=F.NextBound)
        {
            F.Pressure.LeaveShelter(F.Position.Hide,State.Time);
            LetGo(F);
            return false;
        }
        if(!Disengaged && TryCoveredAdvance(F,Goal))return true;
    }
    if(State.Time>=F.NextShot && State.Time-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds && F.Suppression<50)
    {
        if(StartPeek(F))return true;
        // A nearby low wall can block the barrel even when the eyes clear
        // it. A failed peek must not lock the last pair in this slot forever.
        if(F.Target>=0 && F.Seen.bVisual && State.Time-F.LastShot>9.f &&
           State.Time-F.LastIncoming>4.f && State.Time-F.Arrival>6.f && F.Suppression<18.f &&
           VisibleLine(Raised(F.Foot,145.),Raised(F.Seen.Last,State.Units[F.Target].HeadHeight()-7.)))
        {
            LetGo(F);
            F.NextCover=State.Time+1.4f;
            return false;
        }
        if(Here && F.Order.bClearing && InAttackArea(F.Order,F.Seen.Last) &&
           F.Seen.bVisual && State.Time>=F.NextCover && CanBound(F) &&
           TakeCover(F,Goal,ECoverMove::Scatter))return true;
        F.NextShot=State.Time+State.Rng().FRandRange(.33f,.73f);
    }
    SetAction(F,Here && Disengaged?GuardAction(F):EA::Hide);
    return true;
}

bool ACombatBattleSimulation::AssignPath(FCombatFighter& F,FVector Goal,bool Cautious)
{
    TArray<FVector> Friends;
    for(const auto& Other:State.Units) if(Other.Team==F.Team && Other.Id!=F.Id && Other.Active())
    {
        Friends.Add(Other.Foot);
        if(Other.Position.Valid())Friends.Add(Other.Position.Hide);
    }
    TOptional<FVector> Known;
    if (State.Time-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds)Known=F.Seen.Last;
    if (Range(F.Foot,Goal)>12. && Range(F.Foot,Goal)<(F.Order.Kind==ECombatOrder::Move?2600.:1640.) && RoutesRef().CanPass(F.Foot,Goal) &&
        (!Cautious || Range(F.Foot,Goal)<720. || !RoutesRef().Road((Goal+F.Foot)*.5)))
        F.Path={Goal};
    else F.Path=RoutesRef().Plan(F.Foot,Goal,Friends,Known,F.Order.Active()?F.Order.Objective:F.Lane,Cautious);
    F.FinalGoal=Goal; F.Step=0; F.NextPlan=State.Time+State.Rng().FRandRange(3.8,6.3);
    return F.HasRoute();
}

bool ACombatBattleSimulation::FindCQBApproach(FCombatFighter& F,FVector Threat,FVector& Goal)
{
    struct FOpening { FVector Point; double Cost; };
    TArray<FOpening> Openings;
    for(const auto& N:RoutesRef().Nodes)
    {
        if(N.Nearby.IsEmpty())continue;
        const double From=Range(F.Foot,N.Foot),To=Range(N.Foot,Threat);
        if(From>1450. || To<195. || To>1130. || FMath::Abs(N.Foot.Z-Threat.Z)>150.)continue;
        if(!RoutesRef().Sees(Raised(N.Foot,145.),Raised(Threat,147.)))continue;
        bool Occupied=false;
        for(const auto& Ally:State.Units)
            if(Ally.Team==F.Team && Ally.Id!=F.Id && Ally.Active() && Range(Ally.Foot,N.Foot)<245.)
            {Occupied=true;break;}
        if(Occupied)continue;
        Openings.Add({N.Foot,From+To*.42});
    }
    Openings.Sort([](const auto& A,const auto& B){return A.Cost<B.Cost;});
    if(Openings.Num()>12)Openings.SetNum(12,EAllowShrinking::No);
    for(const auto& Candidate:Openings)
    {
        if(AssignPath(F,Candidate.Point,true))
        {
            Goal=Candidate.Point;
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("opening %.2f %d target %.2f %.2f -> %.2f %.2f"),
                State.Time,F.Id,Threat.X*.01,Threat.Y*.01,Goal.X*.01,Goal.Y*.01);
            return true;
        }
    }
    return false;
}

void ACombatBattleSimulation::SetAction(FCombatFighter& F,EA Action)
{
    if (F.Action==Action)return;
    F.Action=Action; F.LastAction=State.Time;
    if (!Motion(Action))F.Move=FVector::ZeroVector;
}

void ACombatBattleSimulation::Decide(FCombatFighter& F)
{
    if (!F.Active())return;
    auto& Q=State.Squads[F.Team];
    if (State.Time<1.17f)return;
    if(F.Throwing())return;
    const int Sign=ForwardSign(F.Team);
    const bool Contact=F.Target>=0&&State.Units[F.Target].Active();
    const bool Recent=State.Time-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds;
    const bool Pinned=F.Pressure.Pinned(State.Time);
    const bool Alert=State.Time-F.LastIncoming<2.5f;
    if(F.Order.Active())
    {
        if(AtOrderedPosition(F))F.Order.bArrived=true;
        else if(Range(F.Foot,F.Order.Slot)>710. || (F.Order.Attacking() && !InAttackArea(F.Order,F.Foot)) ||
                (F.Order.Kind==ECombatOrder::Move && !F.Pressure.bLocalDanger && !Alert && State.Time-F.LastShot>4.f))
            F.Order.bArrived=false;
    }
    FVector Goal=Destination(F);
    const bool CloseAudio=F.bCQBSearch && State.Time<=F.CQBUntil && Contact &&
        F.CloseContact.Enemy==F.Target && !F.CloseContact.bVisual &&
        Range(F.Foot,F.CloseContact.Last)<1120. &&
        FMath::Abs(F.Foot.Z-F.CloseContact.Last.Z)<185.;
    // A bandaged last survivor may check a doorway after a long lull.
    // Nearby footsteps alone must not send two wounded fighters into an
    // endless retreat loop. A visual, incoming fire or a move order wins.
    const bool QuietSearch=CloseAudio && !F.Order.Active() && F.Health<27.f &&
        State.Time-F.LastIncoming>20.f && State.Time-F.LastShot>20.f && State.Time-F.Pressure.LastVisual>6.f &&
        F.Suppression<12.f && F.Stamina>38.f && CountActive(F.Team)==1;
    const bool CanPursueCQB=CloseAudio && !Pinned && !Alert && F.Order.Kind!=ECombatOrder::Move &&
        (RoutesRef().IsCloseQuartersArea(F.Foot) || RoutesRef().IsCloseQuartersArea(F.CloseContact.Last) ||
         InAttackArea(F.Order,F.CloseContact.Last)) &&
        (!F.Order.Attacking() || InAttackArea(F.Order,F.CloseContact.Last)) &&
        (F.Health>=27. || QuietSearch) && F.Stamina>=12. &&
        F.Suppression<58. && F.Ammo>=F.Kit.MinBurst() && !F.bDressing && Q.Helper!=F.Id;
    if(CanPursueCQB)Goal=F.CloseContact.Last;
    F.AimPoint=Recent?F.Seen.Last:F.Foot+FVector(Sign*1200,0,0);
    const bool Here=!HasUnfinishedTask(F);
    const bool FirstContact=Recent && F.RespondedAt<Q.ContactSince;
    if(F.Action==EA::Recover && State.Time<F.StopUntil)return;
    if(Q.Helper==F.Id && (F.Action==EA::Drag || F.Action==EA::Aid))
    {
        Rescue(F);
        return;
    }
    if (F.Action==EA::Retract || F.Exposing())
    {
        if (F.Position.Valid())
        {
            F.AimPoint=F.Position.Watch.Last;
            if(HandleCover(F,Goal))return;
        }
    }
    // A defensive burst has no cover slot to drive its action state. Let
    // the fixed-rate firing loop finish it or interrupt it for a crossing ally.
    if(F.Firing() && F.Burst>0 && !F.Position.Valid())return;
    if (FirstContact)
    {
        F.RespondedAt=State.Time;
        F.NextCover=0; F.BoundUntil=0;
        if(!F.Position.Valid())F.Path.Reset();
        if(CanPursueCQB && F.Position.Valid())LetGo(F);
    }
    if(F.Action==EA::Reload||F.Action==EA::Bandage)
    {
        if(State.Time<F.ActionEnd && (!FirstContact || F.AtCover()))return;
        if(State.Time>=F.ActionEnd)
        {
            if(F.Action==EA::Reload) F.Ammo=F.Kit.Capacity();
            else { F.Health=FMath::Min(96.f,F.Health+10); F.bDressing=false; F.bBandaged=true; }
        }
        SetAction(F,EA::Look);
    }
    if(Q.Helper==F.Id && Rescue(F))return;
    // Close contact interrupts even a previously approved bound. Finish only
    // a very short move into real protection, never the old march route.
    if(F.Position.Valid() && !F.AtCover())
    {
        const double Left=Range(F.Foot,F.Position.Hide);
        const bool ExposedBound=F.Action==EA::Bound &&
            (F.Suppression>35 || (Alert && (F.bIncomingHit || F.Order.Kind==ECombatOrder::Move)));
        const bool SaferAhead=ExposedBound && F.Suppression<50 && Left<780. &&
            RoutesRef().Sheltered(F.Position.Hide,F.Seen.Last);
        if((Pinned && (Left>275. || !F.Pressure.CanReachWhilePinned(F.Position.Hide) ||
            !SafeLeg(F,F.Foot,F.Position.Hide,true))) ||
           (ExposedBound && !SaferAhead && Left>335.))
        {
            LetGo(F);
            F.BoundUntil=0;
        }
    }
    if(Pinned && F.AtCover() && Contact && F.Seen.bVisual && !F.bSheltered)LetGo(F);
    if (Recent && !CanPursueCQB && !Pinned && !F.bSheltered && State.Time>F.RetreatUntil+5.5f && (F.AtCover()||!F.Position.Valid()) &&
        ((Q.bWithdrawing && Q.MovingGroup==F.Group) || F.Health<26 || F.Suppression>State.Rules.Decisions.RetreatSuppression)
        && (!Here||F.Suppression>65) && TakeCover(F,Goal,ECoverMove::Withdraw))return;
    if (!CanPursueCQB && HandleCover(F,Goal))return;
    if(CanPursueCQB)
    {
        if(F.Position.Valid())LetGo(F);
        const bool bEnteringCQB=F.Action!=EA::Engage;
        F.bOverwatch=false;
        const auto& Enemy=State.Units[F.Target];
        const bool bCanSeeEnemy=VisibleLine(Raised(F.Foot,F.HeadHeight()),Raised(Enemy.Foot,Enemy.HeadHeight()));
        if(!bCanSeeEnemy && F.CQBGoalTarget!=F.Target && Range(F.Foot,Goal)<1200.)
        {
            FVector Opening;
            if(FindCQBApproach(F,F.CloseContact.Last,Opening))
            {
                F.CQBGoal=Opening;
                F.CQBGoalTarget=F.Target;
                Goal=Opening;
                F.LastCQBLog=State.Time;
                if(bTrace)UE_LOG(LogCombat,Display,TEXT("heard %.2f %d %d %.2f %.2f"),
                    State.Time,F.Id,F.Target,Enemy.Foot.X*.01,Enemy.Foot.Y*.01);
            }
            else
            {
                F.Path.Reset();
                F.AimPoint=F.Seen.Last;
                SetAction(F,EA::Engage);
                return;
            }
        }
        if(bCanSeeEnemy && Range(F.Foot,Enemy.Foot)<340.)
        {
            F.Path.Reset();
            SetAction(F,EA::Engage);
            if(bTrace && bEnteringCQB)
                UE_LOG(LogCombat,Display,TEXT("cqb %.2f %d %d %.2f %.2f halt"),State.Time,F.Id,F.Target,Goal.X*.01,Goal.Y*.01);
            return;
        }
        if(F.CQBGoalTarget==F.Target)Goal=F.CQBGoal;
        if(!F.HasRoute() || Range(F.FinalGoal,Goal)>425. ||
           (State.Time>=F.NextPlan && Range(F.Foot,Goal)>490.) || State.Time-F.LastTransit>2.75f)
        {
            FVector CurrentGoal=Goal;
            if(!bCanSeeEnemy && Range(F.Foot,CurrentGoal)<55.)
            {
                F.Path.Reset();
                SetAction(F,EA::Engage);
                return;
            }
            if(!AssignPath(F,CurrentGoal,true))
            {
                F.Path.Reset();
                SetAction(F,EA::Engage);
                if(bTrace && bEnteringCQB)
                    UE_LOG(LogCombat,Display,TEXT("cqb %.2f %d %d %.2f %.2f blocked"),State.Time,F.Id,F.Target,Goal.X*.01,Goal.Y*.01);
                return;
            }
        }
        SetAction(F,EA::Engage);
        if(bTrace && bEnteringCQB)
            UE_LOG(LogCombat,Display,TEXT("cqb %.2f %d %d %.2f %.2f move"),State.Time,F.Id,F.Target,Goal.X*.01,Goal.Y*.01);
        return;
    }
    if(Here && F.Order.bClearing && !F.Position.Valid() && !F.Pressure.bLocalDanger &&
       InAttackArea(F.Order,F.Seen.Last) && State.Time>=F.NextCover && CanBound(F) &&
       TakeCover(F,Goal,ECoverMove::Scatter))return;
    if((F.Pressure.bLocalDanger || Alert || Pinned || State.Time<F.Pressure.PauseUntil || State.Time<F.Pressure.HoldUntil) &&
       HoldUnderFire(F,Goal))return;
    if(F.BoundUntil>0 && !F.Position.Valid())
    {
        if(F.Action==EA::Bound && F.HasRoute() && State.Time<F.BoundUntil)return;
        F.Path.Reset();
        F.BoundUntil=0;
        F.Pressure.HoldUntil=State.Time+(F.Order.Kind==ECombatOrder::Move?2.2f:1.f);
        if(!Here){SetAction(F,EA::Look);return;}
    }
    const bool CanRest=F.AtCover() || (!F.Pressure.bLocalDanger && !Alert);
    if (CanRest && F.Ammo<F.Kit.MinBurst())
    {
        F.ActionEnd=State.Time+F.Kit.Weapon.ReloadSeconds;
        SetAction(F,EA::Reload);return;
    }
    if (F.bDressing && CanRest && State.Time-F.LastHit>1.5f)
    {
        F.ActionEnd=State.Time+2.55f; SetAction(F,EA::Bandage);return;
    }
    if (CanRest && (F.Suppression>58 || F.Stamina<12 || State.Time<F.StopUntil ||
        (F.Action==EA::Recover&&(F.Stamina<29||F.Suppression>36))))
    {
        SetAction(F,EA::Recover);return;
    }
    if(F.AtCover())
    {
        SetAction(F,EA::Hide);return;
    }
    if(F.Order.Active() && Here && (!F.Order.bArrived || Range(F.Foot,F.Order.Slot)<720.))
    {
        F.Path.Reset();
        SetAction(F,GuardAction(F));
        return;
    }
    if(!F.Order.Active() && Here && !Contact && !Alert)
    {
        F.Path.Reset();
        SetAction(F,EA::Look);
        return;
    }
    if(!F.HasRoute()||Range(Goal,F.FinalGoal)>65.||State.Time>=F.NextPlan||State.Time-F.LastTransit>2.1f)
    {
        if(!AssignPath(F,Goal,Recent || F.Order.Kind==ECombatOrder::Move))
        {
            SetAction(F,Here?EA::Hold:EA::Look);return;
        }
    }
    const bool Detour=F.HasRoute()&&(F.Path[F.Step]-F.Foot).GetSafeNormal2D().Dot((Goal-F.Foot).GetSafeNormal2D())<.48;
    SetAction(F,Detour?EA::Flank:F.Order.Active()?EA::Move:EA::Search);
}

void ACombatBattleSimulation::Walk(FCombatFighter& F,float Dt)
{
    if(F.Active() && F.Action==EA::Drag){MoveEvacuation(F,Dt);return;}
    if(!F.Active()||!Motion(F.Action)||!F.HasRoute()) {F.Move=FVector::ZeroVector;return;}
    const bool SideStep=F.Action==EA::Peek||F.Action==EA::Retract;
    if(F.Order.Kind==ECombatOrder::Move && !F.Position.Valid() && State.Time-F.LastIncoming<.25f &&
       (F.Action==EA::Bound || F.Action==EA::Move || F.Action==EA::Flank))
    {
        F.Move=FVector::ZeroVector;
        F.Path.Reset();
        return;
    }
    if(!SideStep && F.Pressure.Pinned(State.Time) &&
       (!F.Position.Valid() || !F.Pressure.CanReachWhilePinned(F.Position.Hide)))
    {
        F.Move=FVector::ZeroVector;
        F.Path.Reset();
        return;
    }
    while (F.HasRoute() && Range(F.Foot,F.Path[F.Step])<(F.Position.Valid()?2.95:19.))
    {
        if(F.Path.IsValidIndex(F.Step+1)&&!RoutesRef().CanPass(F.Foot,F.Path[F.Step+1])) break;
        ++F.Step;
    }
    if(!F.HasRoute()){F.Move=FVector::ZeroVector;return;}
    const FVector Target=F.Path[F.Step];
    const FVector Wish=(Target-F.Foot).GetSafeNormal2D();
    FVector Lateral(0,0,0);
    const bool Interior=RoutesRef().IsCloseQuartersArea(F.Foot);
    const bool Contact=F.Pressure.bLocalDanger;
    const bool Bound=F.Action==EA::Bound;
    const float Pace=(SideStep?294.f:Interior?201.f:Bound?(F.Order.Kind==ECombatOrder::Move?239.f:365.f):
        Contact?428.f:396.f)*
        (.64f+.0036f*F.Health)*(.83f+.0017f*F.Stamina);
    double Speed=Pace*F.Kit.PaceScale;
    for(const auto& O:State.Units)
    {
        if(O.Id==F.Id||!O.Active())continue;
        const FVector Offset=F.Foot-O.Foot;
        const double D=Offset.Size2D();
        const bool FormingUp=F.Order.Active() && O.Order.Active() && O.Team==F.Team &&
            FVector::DistSquared2D(F.Order.Anchor,O.Order.Anchor)<100.;
        const double Spacing=O.Team!=F.Team?750.:FormingUp?(Interior?157.:355.):Interior?215.:Contact?763.:524.;
        if(D>=Spacing||D<.1||SideStep||F.Action==EA::Rescue)continue;
        if (D<385. && !RoutesRef().Sees(Raised(F.Foot,118),Raised(O.Foot,118)))continue;
        const FVector Away=Offset.GetSafeNormal2D();
        const double Weight=1.-D/Spacing;
        if (Wish.Dot(Away)<-.5 && D<105. && O.Moving() && F.Id>O.Id)Speed*=.39;
        Lateral+=Away*Weight*1.42;
        if(Wish.Dot(Away)<-.83 && D<177.)
            Lateral+=FVector(-Wish.Y,Wish.X,0.)*.745;
    }
    if((F.Position.Valid() || F.Order.Active()) && Range(F.Foot,F.FinalGoal)<266.) Lateral*=Range(F.Foot,F.FinalGoal)/266.;
    if(F.Position.Valid() && Range(F.Foot,Target)<48.)Lateral=FVector::ZeroVector;
    // Steering may space the squad out, but must never reverse a waypoint
    // or keep a soldier running sideways against a wall.
    const double Step=FMath::Min(Range(F.Foot,Target),Speed*Dt);
    const FVector Steer=(Wish+Lateral-Wish*Lateral.Dot(Wish)*.83).GetSafeNormal2D();
    auto Try=[&](FVector Heading)
    {
        FVector Next=RoutesRef().Ground(F.Foot+Heading*Step);
        if(!SideStep && F.Pressure.Pinned(State.Time) && !F.Pressure.CanReachWhilePinned(Next))return false;
        for(const auto& Other:State.Units)
        {
            if(Other.Id==F.Id || !Other.Active())continue;
            // Yield for the fraction of a second left in a neighbour's burst.
            // Reserve the line only while his trigger is held, never on reload.
            if(Other.Team==F.Team && Other.Firing() && Other.Burst>0)
            {
                FVector A=Other.Foot,B=Other.BurstTarget.Last;
                A.Z=B.Z=Next.Z;
                const double NewGap=FMath::PointDistToSegmentSquared(Next,A,B);
                if(NewGap<76.*76. && NewGap<FMath::PointDistToSegmentSquared(F.Foot,A,B))return false;
            }
            const double Limit=Other.Team==F.Team?(Interior?106.:SideStep||F.Action==EA::Rescue?123.:Contact?267.:175.):(Interior?439.:780.);
            if(Range(Next,Other.Foot)<Limit&&Range(Next,Other.Foot)<Range(F.Foot,Other.Foot))
            {
                // A separating wall should not block movement on the other side.
                if(RoutesRef().Sees(Raised(Next,125),Raised(Other.Foot,125)))return false;
            }
        }
        if (!RoutesRef().CanPass(F.Foot,Next) || !RoutesRef().CanPass(Next,Target))return false;
        F.Travel+=Range(Next,F.Foot); F.LastTransit=State.Time;
        F.Move=(Next-F.Foot)/Dt; F.Move.Z=0;
        F.Foot=Next;
        return true;
    };
    if ((Wish.Dot(Steer)>.45 && Try(Steer)) || Try(Wish))F.Trapped=0;
    else
    {
        F.Move=FVector::ZeroVector;
        F.Trapped+=Dt;
        if (F.Trapped>.42f)
        {
            const FVector Right(-Wish.Y,Wish.X,0.);
            if(!SideStep && !F.Pressure.Pinned(State.Time) && F.Trapped<.75f && (Try(Right)||Try(-Right)))return;
            else {F.NextPlan=0;F.Path.Reset();F.Trapped=0;}
        }
    }
}

void ACombatBattleSimulation::UpdatePosture(FCombatFighter& F,float Dt)
{
    // Keep the exact stance that gave a stationary defender a clear shot.
    // Standing up during trigger delay can otherwise move the muzzle into
    // a window frame and abort every burst before its first round.
    if(F.Active() && F.Firing() && F.bDefensiveFire)return;
    float Want=0.f;
    if (F.Active() && !F.Exposing() && !F.Throwing())
    {
        if(F.Action==EA::Drag)Want=.78f;
        else if(F.AtCover() || F.Action==EA::Aid || F.Action==EA::Bandage ||
           F.Action==EA::Recover || F.Action==EA::Retract)Want=1.f;
        // Use the full-height locomotion clips for bounds and sprints. A
        // path corner or one blocked step must not trigger a squat.
        else if(!F.Moving() && State.Time-F.LastTransit>.18f && State.Time-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds)Want=.80f;
    }
    F.Crouch=FMath::FInterpConstantTo(F.Crouch,Want,Dt,Want>F.Crouch?4.6f:3.9f);
}

void ACombatBattleSimulation::Fire(FCombatFighter& F)
{
    FCombatWeaponSystem{State,RoutesRef(),*this,Witnesses,bTrace}.Fire(F);
}

void FCombatWeaponSystem::Fire(FCombatFighter& F)
{
    // The fixed weapon clock, independent of the decision tick and the renderer,
    // owns the trigger. An enemy ducking after the first shot leaves rounds
    // hitting the last visible position. They cannot hit through the wall.
    if(!F.Active() || !F.Firing() || State.Time+.001f<F.NextShot)return;
    if(F.Burst<=0 || F.Ammo<=0){Host.PullBack(F);return;}
    if(F.Position.Valid())F.bDirectRoomFire=F.bDefensiveFire=false;
    auto& E=State.Units[F.BurstTarget.Enemy];
    // A direct room-distance response is permitted only while both fighters
    // remain inside and close. Stop as soon as either crosses the doorway.
    // This prevents a short interior contact from spilling into exposed street fire.
    const bool CoverLost=F.Position.Valid() && !Routes.Sheltered(F.Position.Hide,F.Position.Watch.Last);
    if(CoverLost || (!F.Position.Valid() && F.bDirectRoomFire &&
       (Range(F.Foot,E.Foot)>FCombatPressure::CloseRange || !Routes.IsIndoor(F.Foot) || !Routes.IsIndoor(E.Foot))))
    {
        if(Trace && F.Burst<F.BurstSize)UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d uncovered"),State.Time,F.Id);
        if(F.Burst<F.BurstSize)Events.BurstInterrupted(F.Id);
        Host.PullBack(F);
        return;
    }
    const FVector From=Raised(F.Foot,F.Position.Valid()?145.:F.HeadHeight()-8.);
    FVector Aim=Raised(F.BurstTarget.Last,146.);
    const float Haze=Host.Obscuration(From,Aim);
    const bool Blind=Haze>=FCombatSmoke::BlockThreshold;
    const bool Visible=!Blind && E.Active() && Range(F.BurstTarget.Last,E.Foot)<285. && Host.ClearShot(F,E);
    if(Blind && F.Action!=EA::BlindFire)Host.SetAction(F,EA::BlindFire);
    if(Visible)
    {
        F.BurstTarget.Last=E.Foot;
        F.AimPoint=E.Foot;
        Aim=Raised(E.Foot,E.HeadHeight()-7.);
    }
    // Recheck the initial range after the staggered trigger delay. A target
    // can have left the emergency band before the first shot was due.
    const bool LostWindow=F.bDefensiveFire && F.Burst==F.BurstSize && !F.Pressure.Pinned(State.Time) &&
        (Routes.Road(F.Foot) || (State.Time-F.LastTransit<1.6f && Range(F.Foot,Aim)>2800.));
    if(LostWindow || (F.bDefensiveFire && (!Visible || F.Moving())) || !Host.FriendlyClear(F,From,Aim))
    {
        if(Trace && F.Burst<F.BurstSize)UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d %s"),State.Time,F.Id,
            F.bDefensiveFire && !Visible?TEXT("lost_sight"):TEXT("crossing"));
        if (F.Burst<F.BurstSize)Events.BurstInterrupted(F.Id);
        Host.PullBack(F);
        return;
    }
    --F.Burst;--F.Ammo;++F.Shots;
    F.Stamina=FMath::Max(0.f,F.Stamina-.31f);
    F.LastShot=State.Time;
    F.NextShot=float(State.SimFrame+F.Kit.Weapon.ShotTicks)*ACombatBattleSimulation::FixedStep;
    State.Squads[F.Team].LastSupport[F.Group]=State.Time;
    const double Distance=Range(F.Foot,Aim)*.01;
    const float Accuracy=FMath::Lerp(1.f,.14f,Haze);
    const float Probability=FMath::Clamp((.038f+.183f/(1.f+float(Distance)*.023f))
        *(.41f+.0059f*F.Organisation)*(1.f-F.Suppression*.0074f)
        *(E.Moving()?.69f:1.f)*(E.bSheltered?.72f:1.f),.011f,.35f)
        *F.Kit.Weapon.SpreadScale*Accuracy;
    bool Hit=Visible && State.Rng().FRand()<Probability;
    FVector To=Aim;
    if (!Hit)
    {
        const float Radius=FMath::Clamp(float(Distance)*.72f,42.f,179.f)*(1.f+Haze*1.25f);
        To+=FVector(State.Rng().FRandRange(-Radius,Radius),State.Rng().FRandRange(-Radius,Radius),
            State.Rng().FRandRange(-Radius*.84f,Radius*.65f));
    }
    FHitResult Block;
    const bool bWallStopped=!Routes.Sees(From,To,&Block);
    if(bWallStopped){To=Block.ImpactPoint;Hit=false;}
    // With no visual, only the dispersed ray can intersect a body. Never snap
    // the aim point to the hidden actor or score against an old coordinate.
    if(Blind && E.Active() && !bWallStopped)
    {
        const FVector Center=Raised(E.Foot,E.HeadHeight()*.76);
        Hit=FMath::PointDistToSegmentSquared(Center,From,To)<38.*38. &&
            Routes.Sees(From,Center) && Host.FriendlyClear(F,From,To);
    }
    if(Trace && Haze>.001f)
        UE_LOG(LogCombat,Display,TEXT("smoke_fire %.3f %d %d %.9f %.3f %d %d %.2f %.2f %.2f %.2f %d"),
            State.Time,F.Id,E.Id,Haze,Accuracy,Visible,Hit,Aim.X*.01,Aim.Y*.01,F.BurstTarget.Last.X*.01,F.BurstTarget.Last.Y*.01,Blind);
    State.Shots.Add({F.Id,From,To,State.Time});
    Events.Fired(F,State.Shots.Last(),Hit,Block);
    if(E.Active() && (Hit || FVector::Dist2D(To,E.Foot)<F.Kit.Weapon.NearMissCm))
    {
        E.RecordIncoming(F.Id,State.Time,Hit);
        E.Suppression=FMath::Min(100.f,E.Suppression+(Hit?16.f:6.4f)*F.Kit.Weapon.SuppressionScale*(E.bSheltered?.58f:1.f));
        E.Organisation=FMath::Max(0.f,E.Organisation-(Hit?12.f:1.45f));
        if (State.Time-E.Seen.Stamp>1.25f)
        {
            auto& Q=State.Squads[E.Team];
            if (State.Time-Q.Radio.Stamp>1.2f)Q.ContactSince=State.Time;
            // An incoming round through smoke supplies no precise counter-spot.
            const bool Spotted=Hit && Host.VisibleLine(Raised(E.Foot,E.HeadHeight()),From);
            FVector Reported=F.Foot;
            if(!Spotted && Haze>.001f)
            {
                Reported.X=FMath::GridSnap(Reported.X,740.);
                Reported.Y=FMath::GridSnap(Reported.Y,740.);
            }
            E.Seen=Q.Radio={Reported,State.Time,F.Id,Spotted};
            auto& Contact=Q.Contacts[F.Number];
            if(Spotted || !Contact.bVisual || State.Time-Contact.Stamp>8.f)Contact=E.Seen;
        }
    }
    if(Hit)ApplyWound(E,State.Rng().FRandRange(22.f,41.f),F.Foot,F.Id);
    FCombatWitness Evidence{ECombatWitnessKind::Shot,State.Time,F.Id,E.Id,From,To,
        Hit?FCombatWitness::Bit(E.Id):0u,Hit && !E.Active()?FCombatWitness::Bit(E.Id):0u};
    Evidence.Sight=Visible?ECombatSight::Visual:Blind?ECombatSight::Blind:ECombatSight::LastPosition;
    Evidence.bWallStopped=bWallStopped;
    Events.Add(Evidence);
    if(Trace)UE_LOG(LogCombat,Display,TEXT("shot %.3f %d %d %.1f %d %.1f %d %d %d %d %d %d %d %.2f %.2f %.2f %.2f %d %d %.2f %.2f %d %d %d %d %.2f"),
        State.Time,F.Id,E.Id,Distance,Hit,E.Health,F.Group,F.BurstSize-F.Burst,F.BurstSize,F.Position.Slot,
        Routes.Road(F.Foot),Routes.Sheltered(F.Position.Hide,F.Position.Watch.Last),Visible,
        F.Foot.X*.01,F.Foot.Y*.01,E.Foot.X*.01,E.Foot.Y*.01,
        Routes.IsIndoor(F.Foot)&&Routes.IsIndoor(E.Foot),bWallStopped,To.X*.01,To.Y*.01,F.bDirectRoomFire,F.bDefensiveFire,F.Moving(),F.Pressure.Pinned(State.Time),State.Time-F.LastTransit);
}

void ACombatBattleSimulation::ResolveElimination()
{
    const int Blue=CountActive(0), Red=CountActive(1);
    if (!Blue || !Red)
    {
        State.bFinished=true;
        State.Shots.Reset();
        ClearOrdnance();
        if(bTrace)for(const auto& F:State.Units)
            UE_LOG(LogCombat,Display,TEXT("inventory_end %.2f %d %d %d %d"),State.Time,F.Id,
                F.Kit.Frags,F.Kit.Smokes,F.Kit.Rounds);
        State.Winner=Blue?0:Red?1:INDEX_NONE;
        for(int Side=0;Side<2;++Side) if(State.Squads[Side].Helper>=0)CancelRescue(Side,TEXT("end"));
        for(auto& F:State.Units)
        {
            if(bTrace && F.Burst>0 && F.Burst<F.BurstSize)UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d end"),State.Time,F.Id);
            if(F.Burst>0)Witnesses.BurstInterrupted(F.Id);
            F.Move=FVector::ZeroVector;
            F.Burst=0;
            F.Order={};
            if (F.Active())SetAction(F,EA::Hold);
        }
        UE_LOG(LogCombat,Display,TEXT("end %.2f winner=%d elimination remaining %d %d"),State.Time,State.Winner,Blue,Red);
        Report();
    }
}

void ACombatBattleSimulation::StepSimulation()
{
    if (State.bFinished || State.bDeploying)return;
    State.Time=float(++State.SimFrame)*FixedStep;
#if WITH_EDITOR
    if(FractureScene>0)
    {
        FracturePreview();
        Destruction->Animate(State.Time);
        return;
    }
#endif
    TickProjectiles();
    if(State.SimFrame%2==0)Destruction->Animate(State.Time);
    constexpr int32 MoveTicks=ClockHz/30;
    const int32 ThinkTicks=MoveTicks*State.Rules.Decisions.MovementSteps;
    constexpr float Dt=MoveTicks*FixedStep;
    const int Frame=State.SimFrame/MoveTicks;
    if(State.SimFrame%MoveTicks!=0)
    {
        for(int J=0;J<State.Units.Num();++J) Fire(State.Units[(J+Frame)%State.Units.Num()]);
        ResolveElimination();
        return;
    }
    TickOrdnance();
    State.Shots.RemoveAll([this](const auto& S){return State.Time-S.At>.165f;});
    for(auto& F:State.Units)
    {
        if (!F.Active())
        {
            // Allow treatment on the last tick, including float rounding at the deadline.
            if(!F.bDead && State.Time-F.DownAt>State.Rules.RescueWindow+UE_KINDA_SMALL_NUMBER)
            {
                if(State.Squads[F.Team].Casualty==F.Id)CancelRescue(F.Team,TEXT("expired"));
                F.bDead=true;SetAction(F,EA::Lost);
            }
            continue;
        }
        const bool Resting=!F.Moving()&&!F.Firing();
        F.Stamina=FMath::Clamp(F.Stamina+Dt*(F.Moving()?-1.21f:Resting?5.3f:.85f),0.f,100.f);
        F.Suppression=FMath::Max(0.f,F.Suppression-Dt*(F.bSheltered?13.f:7.4f));
        const float Change=F.Suppression>42?-1.9f:(State.Time-F.LastIncoming>1.6f?2.6f:.52f);
        F.Organisation=FMath::Clamp(F.Organisation+Dt*Change,0.f,100.f);
    }
    if (State.SimFrame%ThinkTicks==0 || State.SimFrame==MoveTicks)
    {
#if WITH_EDITOR
        if(ProjectileView>=0)ProjectilePreviewTick();
        else if(bEvacTest)EvacuationTestTick();
        else
#endif
        {
            Sense();Command(0);Command(1);
            for(int J=0;J<State.Units.Num();++J) Decide(State.Units[(J+State.SimFrame/ThinkTicks)%State.Units.Num()]);
        }
    }
    for(auto& F:State.Units)F.PreviousFoot=F.Foot;
    for(int J=0;J<State.Units.Num();++J) Walk(State.Units[(J+Frame)%State.Units.Num()],Dt);
    for (auto& F:State.Units)UpdatePosture(F,Dt);
    for(int J=0;J<State.Units.Num();++J) Fire(State.Units[(J+Frame)%State.Units.Num()]);
    ResolveElimination();
    if (bTrace && State.Time>=NextSnapshot)
    {
        Report();NextSnapshot+=1.f;
    }
}
void ACombatBattleSimulation::Present(float Dt)
{
    for(const auto& Q:State.Squads)
    {
        if(Q.Helper<0 || Q.Casualty<0)continue;
        auto& H=State.Units[Q.Helper];
        if(H.Action==EA::Drag || H.Action==EA::Aid)
            H.AimPoint=Figures[Q.Casualty]->DragAnchor();
    }
    // Display the interval between completed movement samples. Use the
    // fractional tick too, so the mesh moves smoothly even above 120 FPS.
    constexpr int32 MoveTicks=ClockHz/30;
    const float Alpha=State.bFinished?1.f:FMath::Clamp((float(State.SimFrame%MoveTicks)+Remainder/FixedStep)/MoveTicks,0.f,1.f);
    for(const auto& F:State.Units)Figures[F.Id]->Present(F,State.Time,Dt,Alpha);
    if(!IsRunningDedicatedServer() && !IsRunningCommandlet())Effects->Update(*this);
}
void ACombatBattleSimulation::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if(State.bDeploying)
    {
        // Only idle animation advances. Never accumulate a backlog for the first live frame.
        State.DeploymentIdle+=DeltaSeconds;
        for(const auto& F:State.Units)Figures[F.Id]->Present(F,State.DeploymentIdle,DeltaSeconds,1.f);
        return;
    }
    if(State.bFinished)
    {
        constexpr float LastFX=FMath::Max(FCombatSmoke::Lifetime,FCombatBlast::MaximumLifetime);
        State.Aftermath=FMath::Min(State.Aftermath+DeltaSeconds,LastFX+1.f);
        Destruction->Animate(EffectsTime());
        if(!State.bFastForward)Present(DeltaSeconds);
        return;
    }
    Remainder+=FMath::Min(.25f,DeltaSeconds);
    while(Remainder>=FixedStep)
    {
        StepSimulation(); Remainder-=FixedStep;
    }
    if(!State.bFastForward)Present(DeltaSeconds);
}
void ACombatBattleSimulation::Report() const
{
    if(!bTrace)return;
    for(const auto& F:State.Units)
        UE_LOG(LogCombat,Display,TEXT("unit %.2f %d %.2f %.2f %.2f %d %d %.1f %.1f %.1f %d %.1f %d %d %d %d %d %s %d %d %d %.2f %d"),
          State.Time,F.Id,F.Foot.X/100.,F.Foot.Y/100.,F.Foot.Z/100.,F.Lane,F.Group,F.Health,F.Suppression,
          F.Stamina,F.Shots,F.Travel/100.,F.Target,F.Rescues,IsInside(0,F.Foot),IsInside(1,F.Foot),F.HasRoute(),F.Label(),F.Position.Slot,F.AtCover(),RoutesRef().Road(F.Foot),F.Crouch,State.Time-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds);
}

void ACombatBattleSimulation::DamageSurroundings(const FCombatBlast& Blast)
{
    const auto Change=Destruction->Strike(Blast,State.Seed-1,State.Units);
    if(!Change.Changed())return;
    FCombatStageChange Evidence;
    Evidence.Bounds=Change.Bounds;
    Evidence.Openings=Change.Openings.Num();
    Evidence.Collapsed=Change.Collapsed.Num();
    if(!Change.Openings.IsEmpty())
    {
        Evidence.Aperture=Change.Openings[0].Position;
        Evidence.Normal=Change.Openings[0].Normal;
    }
    auto& Map=RoutesRef();
    Map.RefreshGeometry(Change);
    Witnesses.Collapsed(Change.Collapsed,Blast.Born);
    auto Lost=[&](int Slot){return !Map.Cover.IsValidIndex(Slot) || Map.Cover[Slot].Surface.IsNone();};
    for(int Team=0;Team<2;++Team)
    {
        const auto& Q=State.Squads[Team];
        if(Q.Helper>=0 && Q.Evac.Slot>=0 && Lost(Q.Evac.Slot))CancelRescue(Team,TEXT("demolished"));
    }
    for(auto& F:State.Units)
    {
        if(Change.Collapsed.ContainsByPredicate([&](const FBox& Box){return Box.IsInsideOrOnXY(F.Foot);}))
        {
            if(F.HasRoute())Evidence.LostRoute|=FCombatWitness::Bit(F.Id);
            F.Foot=Map.Ground(F.Foot);
            F.PreviousFoot=F.Foot;
            F.Path.Reset();F.NextPlan=0;
        }
        if(F.Position.Valid() && Lost(F.Position.Slot))
        {
            Evidence.LostCover|=FCombatWitness::Bit(F.Id);
            LetGo(F);
            F.bSheltered=false;
        }
        if(F.HasRoute() && Change.Bounds.ExpandBy(1600.).IsInsideOrOnXY(F.Foot) && !Map.CanPass(F.Foot,F.Path[F.Step]))
        {
            Evidence.LostRoute|=FCombatWitness::Bit(F.Id);
            F.Path.Reset();F.NextPlan=0;
        }
    }
    Witnesses.AttachGeometry(Blast,Evidence);
}

