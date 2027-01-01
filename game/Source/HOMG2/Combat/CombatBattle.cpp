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
bool Motion(EA Action)
{
    return Action==EA::Evade||Action==EA::Crawl||Action==EA::Resupply||Action==EA::Move||Action==EA::Search||Action==EA::Bound||Action==EA::Flank
        ||Action==EA::GetCover||Action==EA::Rescue||Action==EA::Retreat
        ||Action==EA::Peek||Action==EA::Retract||Action==EA::Scatter||Action==EA::Engage||Action==EA::Drag;
}
}

const TCHAR* FCombatFighter::Label() const
{
    if(Body.HandOnly() && Firing())return Body.Weapon==EWeaponPosture::Raised?TEXT("举枪盲射"):TEXT("侧伸盲射");
    if(Body.Prone>.7f && Firing())return TEXT("卧射");
    if(Body.Prone>.7f && Action!=EA::Crawl && Action!=EA::Dive && Active())return TEXT("卧倒");
    switch(Action)
    {
        case EA::Dive:return TEXT("扑倒");
        case EA::Evade:return TEXT("躲雷");
        case EA::Crawl:return TEXT("匍匐");
        case EA::Resupply:return TEXT("补给");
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
        case EA::Engage:return bCQBSearch?TEXT("室内搜索"):Order.Attacking()?TEXT("清剿"):TEXT("突进");
        case EA::Look:return Pressure.bLocalDanger?TEXT("对峙"):Order.bClearing?TEXT("清剿"):TEXT("警戒");
        case EA::Hide:return TEXT("隐蔽");
        case EA::Peek:return TEXT("探身");
        case EA::Retract:return Position.bAdjusted && !Position.bReady?TEXT("靠近掩体边缘"):TEXT("缩回");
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
    const auto& Settings=State.Rules.Decisions;
    UE_LOG(LogCombat,Display,TEXT("tactical_rules sight=%.0f fov=%.2f treat=%.2f rescue=%.1f drag=%.0f ammo=%d/%d supply=%d"),
        Settings.SightCm,Settings.FullViewDegrees,State.Rules.TreatmentSeconds,State.Rules.RescueWindow,State.Rules.DragSpeed,
        State.Rules.Infantry.Weapon.Magazine,State.Rules.Heavy.Weapon.Magazine,State.Rules.Scenario.bRearSupply);
    bTrace=FParse::Param(FCommandLine::Get(),TEXT("CombatTrace"));
    FParse::Value(FCommandLine::Get(),TEXT("CombatSeed="),State.Seed);
    State.bCombined=FParse::Param(FCommandLine::Get(),TEXT("CombatCombinedArms"));
    SetupMap();
    RouteProvider=CreateRouteProvider();
    if(!RouteProvider)
    {
        UE_LOG(LogCombat,Error,TEXT("Combat map did not provide a route adapter"));
        SetActorTickEnabled(false);
        return;
    }
    RoutesRef().Build(GetWorld());
    State.Layout.Build(RoutesRef());
    State.Zones.SetNum(RoutesRef().ObjectiveCount());
    for(int I=0;I<State.Zones.Num();++I)State.Zones[I].Center=RoutesRef().ObjectiveCenter(I);
    State.BuildRoster();
    for(int I=0;I<State.Roster.Num();++I)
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
    if(FApp::IsUnattended() && FParse::Param(FCommandLine::Get(),TEXT("CombatTacticsTest")))
    {
        const bool Pass=RunTacticsTest();
        SetActorTickEnabled(false);
        FPlatformMisc::RequestExitWithStatus(false,Pass?0:1);
        return;
    }
    bPoseStudy=FApp::IsUnattended() && FParse::Param(FCommandLine::Get(),TEXT("CombatPoseStudy"));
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
    if(State.Units.Num()==FCombatRoster::Total && State.Roster[7].Team==1 && FParse::Param(FCommandLine::Get(),TEXT("CombatCQBProbe")))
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
        State.ResetCommand();
        State.Tactics.Rebuild(RoutesRef());

        UE_LOG(LogCombat,Display,TEXT("[CQB TEST] wall-separated pair %.2f %.2f -> %.2f %.2f range=%.1f direct=0"),
            A.X*.01,A.Y*.01,B.X*.01,B.Y*.01,Pair.Range*.01);
        return true;
    }
    UE_LOG(LogCombat,Error,TEXT("[CQB TEST] Could not find a wall-separated pair with reachable doorways"));
    return false;
}

void ACombatBattleSimulation::ResetEncounter()
{
    if(!RouteProvider || Figures.Num()!=State.Roster.Num())return;
    const auto& Scenario=State.Rules.Scenario;
    State.Wind=Scenario.Wind;
    State.bDeploying=false;
    State.PreviewId=INDEX_NONE;
    State.DeploymentHistory.Reset();
    State.Time=Remainder=NextSnapshot=State.Aftermath=0;
    State.Winner=-1; State.bFinished=false; State.SimFrame=0;
    ClearOrdnance();
    RoadAudit={};
    ImpactGround->ResetGround();
    for(const auto& Pair:State.OriginalCoverHeights)RoutesRef().Cover[Pair.Key].Foot.Z=Pair.Value;
    State.OriginalCoverHeights.Reset();
    if(Destruction->Restore())RoutesRef().RestoreGeometry();
    State.Units.Reset(State.Roster.Num());
    State.Shots.Reset();
    Witnesses.Reset();
    State.Rng().Initialize(State.Seed++);
    State.ResetCommand();
#if WITH_EDITOR
    for(auto& T:ProfileMs)T=0;
#endif
    State.Tactics.Rebuild(RoutesRef());
    for(int32 Id=0;Id<State.Roster.Num();++Id)
    {
        const auto& Slot=State.Roster[Id];
        const int32 Side=Slot.Team,I=Slot.Local;
        const FVector Desired=RoutesRef().SpawnPoint(Side,Slot.Local)+Slot.Offset;
        int Best=-1;double Value=1.e20;
        for(int J=0;J<RoutesRef().Nodes.Num();++J)
        {
            const auto& N=RoutesRef().Nodes[J]; if(N.bRoad || N.Nearby.IsEmpty()) continue;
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
        F.Id=Id;
        State.InitMind(F,Slot);
        F.PreviousFoot=F.Foot=RoutesRef().Nodes[Best].Foot;
        // Automatic deployments use the nearest connected shelter. Explicit
        // player placement is applied afterwards and is never teleported.
        TArray<int32> Nearby;
        State.Tactics.NearbyCover(Desired,State.Rules.Decisions.CoverSearchCm,Nearby);
        double PostCost=State.Rules.Decisions.CoverSearchCm;
        for(int IPost:Nearby)
        {
            const auto& Post=RoutesRef().Cover[IPost];
            const FVector P=Post.Foot;
            const double D=Range(P,Desired);
            if(D>=PostCost || Post.Surface.IsNone() || RoutesRef().Road(P))continue;
            if(State.Units.ContainsByPredicate([&](const auto& U){return Range(P,U.Foot)<610.;}))continue;
            const FVector Threat=P+State.Layout.Forward(Side)*6000.;
            const double Score=D+(RoutesRef().Sheltered(P,Threat)?0.:450.);
            if(Score>=PostCost || !RoutesRef().CanPass(RoutesRef().Nodes[Best].Foot,P))continue;
            F.PreviousFoot=F.Foot=P; PostCost=Score;
            F.LastCover={IPost,P,P,{P-Post.Normal*6000.},false};
        }
        F.Stamina=State.Rng().FRandRange(Scenario.StaminaMin,Scenario.StaminaMax);
        F.AimPoint=State.Layout.Middle;
        F.NextShot=Scenario.FirstShotSeconds+Scenario.SlotDelaySeconds*I;
        State.Units.Add(MoveTemp(F));
        auto* Fig=Figures[Id].Get();
        Fig->SetActorLocation(State.Units[Id].Foot);
        Fig->InitVisuals(Side,State.Units[Id].Kit.IsHeavy());
    }
    DeployVehicles();
    UE_LOG(LogCombat,Display,TEXT("Force squads=%d soldiers=%d vehicles=%d"),State.Squads.Num(),State.Units.Num(),State.Vehicles.Num());
    UE_LOG(LogTemp,Display,TEXT("Combat roster ready seed=%d slot0 ammo=%d frags=%d role=%d firstShot=%.3f"),
        State.Seed-1,State.Units[0].Ammo,State.Units[0].Kit.Frags,int32(State.Units[0].Kit.Role),State.Units[0].NextShot);
    UE_LOG(LogCombat,Display,TEXT("Round %d ready. %d soldiers. HandGrip=%d Muzzle=%d"),State.Seed-1,State.Units.Num(),
        Figures[0]->Body->DoesSocketExist(TEXT("HandGrip_R")),Figures[0]->Gun->DoesSocketExist(TEXT("Muzzle")));
    if(bTrace)for(int Team=0;Team<2;++Team)
        UE_LOG(LogCombat,Display,TEXT("smoke_stock %d %d"),Team,State.SmokeStock[Team]);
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
    return State.Zones.IsValidIndex(Zone) && RoutesRef().ContainsObjective(Zone,P);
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
    for(const auto& Vehicle:State.Vehicles)
    {
        if(Vehicle.Spec.Team!=From.Team)continue;
        FVector Line,Hull;
        FMath::SegmentDistToSegmentSafe(Start,End,Vehicle.Centre()-Vehicle.HullAxis(),Vehicle.Centre()+Vehicle.HullAxis(),Line,Hull);
        if(FVector::DistSquared(Line,Hull)<FMath::Square(Vehicle.Radius+8.))return false;
    }
    for(const auto& Ally:State.Units)
    {
        if (Ally.Team!=From.Team || Ally.Id==From.Id || Ally.bDead)continue;
        const FVector Head=Ally.Active()?Ally.Eye():Raised(Ally.Foot,41.);
        if (FMath::PointDistToSegmentSquared(Head,Start,End)<46.*46.)return false;
        if (FMath::PointDistToSegmentSquared(Head-FVector(0,0,49),Start,End)<48.*48.)return false;
    }
    return true;
}

bool ACombatBattleSimulation::ClearShot(const FCombatFighter& A,const FCombatFighter& B) const
{
    const FVector Start=A.Muzzle(),End=B.Eye()-FVector(0,0,7.);
    return VisibleLine(Start,End) && FriendlyClear(A,Start,End);
}

bool ACombatBattleSimulation::AssignPath(FCombatFighter& F,FVector Goal,bool Cautious)
{
    auto& Travel=F.Mind.Travel;
    if(State.Time<Travel.RetryRouteAt && State.Tactics.Revision==Travel.FailedRevision &&
       Range(Travel.FailedOrigin,F.Foot)<35. && Range(Travel.FailedGoal,Goal)<45.)
    {
        F.Path.Reset();
        return false;
    }
    TArray<FVector> Friends;
    for(const auto& Other:State.Units) if(Other.Team==F.Team && Other.Id!=F.Id && Other.Active())
    {
        Friends.Add(Other.Foot);
        if(Other.Position.Valid())Friends.Add(Other.Position.Hide);
        if(Other.Crossing.Busy())Friends.Add(Other.Crossing.Exit);
        else if(Other.HasRoute() && Range(Other.Foot,Other.Path[Other.Step])>400.)
            Friends.Add(Other.Path[Other.Step]);
    }
    if(State.Time<F.Mind.Travel.AvoidUntil)Friends.Add(F.Mind.Travel.Avoid);
    TOptional<FVector> Known;
    if (State.Time-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds)Known=F.Seen.Last;
    if (Range(F.Foot,Goal)>12. && Range(F.Foot,Goal)<(F.Order.Kind==ECombatOrder::Move?2600.:1640.) && RoutesRef().CanPass(F.Foot,Goal) &&
        (RoutesRef().Road(F.Foot) || !RoutesRef().CrossesRoad(F.Foot,Goal)) &&
        (!Cautious || Range(F.Foot,Goal)<720. || (!RoutesRef().Road((Goal+F.Foot)*.5) &&
        State.Tactics.PathRisk(F.Team,F.Foot,Goal,State.Time)<.8f)))
        F.Path={Goal};
    else F.Path=RoutesRef().TacticalPath(F.Foot,Goal,Friends,Known,INDEX_NONE,
        Cautious,{&State.Tactics,F.Team,State.Time});
    // A local refuge behind a fence end can be disconnected from the
    // graph by a few centimetres. Retrace its short entry only if both
    // edges are still clear. This is a route hint, never a stop or a pass.
    if(F.Path.IsEmpty() && F.AtCover() && F.Position.EntryBend.IsSet())
    {
        const FVector Turn=*F.Position.EntryBend;
        const FVector Bank=F.Pressure.LastShelter;
        if(RoutesRef().CanPass(F.Foot,Turn) && RoutesRef().CanPass(Turn,Bank))
        {
            F.Path=RoutesRef().TacticalPath(Bank,Goal,Friends,Known,INDEX_NONE,
                Cautious,{&State.Tactics,F.Team,State.Time});
            if(!F.Path.IsEmpty())
            {
                F.Path.Insert(Bank,0);
                F.Path.Insert(Turn,0);
                if(bTrace)UE_LOG(LogCombat,Display,TEXT("cover_rejoin %.3f %d from=%.2f,%.2f via=%.2f,%.2f"),
                    State.Time,F.Id,F.Foot.X*.01,F.Foot.Y*.01,Turn.X*.01,Turn.Y*.01);
            }
        }
    }
    // A route planner may return its nearest starting vertex behind us.
    // When the following edge is already open, skip that backward approach.
    if(F.Path.Num()>1 && Range(F.Foot,F.Path[0])<390. &&
       (F.Path[0]-F.Foot).Dot(F.Path[1]-F.Foot)<0. && RoutesRef().CanPass(F.Foot,F.Path[1]) &&
       !RoutesRef().CrossesRoad(F.Foot,F.Path[1]) &&
       (!Cautious || SafeLeg(F,F.Foot,F.Path[1],false)))F.Path.RemoveAt(0,1,EAllowShrinking::No);
    F.FinalGoal=Goal; F.Step=0; F.NextPlan=State.Time+State.Rng().FRandRange(3.8,6.3);
    if(!F.HasRoute())
    {
        Travel.FailedOrigin=F.Foot; Travel.FailedGoal=Goal;
        Travel.FailedRevision=State.Tactics.Revision;
        Travel.RetryRouteAt=F.NextPlan=State.Time+.75f;
        return false;
    }
    Travel.RetryRouteAt=0;
    return true;
}

bool ACombatBattleSimulation::FindCQBApproach(FCombatFighter& F,FVector Threat,FVector& Goal)
{
    struct FOpening { FVector Point; double Cost; };
    TArray<FOpening> Openings;
    for(const auto& N:RoutesRef().Nodes)
    {
        if(N.bRoad || N.Nearby.IsEmpty())continue;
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

void ACombatBattleSimulation::Walk(FCombatFighter& F,float Dt)
{
    if(F.Active() && F.Action==EA::Drag)
    {
        const FVector Previous=F.Foot;
        MoveEvacuation(F,Dt);
        if(!RoutesRef().Road(F.Foot) || Range(F.Foot,Previous)>.01)return;
        RecheckEvacuation(F,TEXT("road_blocked"));
        if(LeaveRoad(F,F.FinalGoal))RunCrossing(F,Dt);
        return;
    }
    if(F.Active() && (F.Crossing.Busy() || Motion(F.Action) || RoutesRef().Road(F.Foot)) &&
        CheckCrossing(F,Dt))return;
    if(!F.Active()||!Motion(F.Action)||!F.HasRoute()) {F.Move=FVector::ZeroVector;return;}
    const bool SideStep=F.Action==EA::Peek||F.Action==EA::Retract;
    const bool Escape=F.Action==EA::Evade;
    auto& Travel=F.Mind.Travel;
    const bool Priority=Escape || F.Action==EA::Rescue || SideStep;
    if(!Priority && State.Time<Travel.YieldUntil){F.Move=FVector::ZeroVector;return;}
    if(F.Order.Kind==ECombatOrder::Move && !F.Position.Valid() && State.Time-F.LastIncoming<.25f &&
       (F.Action==EA::Bound || F.Action==EA::Move || F.Action==EA::Flank))
    {
        F.Move=FVector::ZeroVector;
        F.Path.Reset();
        return;
    }
    if(!Escape && !SideStep && F.Pressure.Pinned(State.Time) &&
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
    const bool Hall=RoutesRef().IsIndoor(F.Foot);
    const bool Contact=F.Pressure.bLocalDanger;
    const bool Bound=F.Action==EA::Bound;
    const auto& MotionRules=State.Rules.Decisions;
    const float Pace=(SideStep?MotionRules.StrafeSpeed:Interior && !Bound?MotionRules.WalkSpeed:MotionRules.RunSpeed)*
        (.64f+.0036f*F.Health)*(.83f+.0017f*F.Stamina);
    double Speed=(Escape?MotionRules.RunSpeed:F.Action==EA::Crawl?92.:Pace*F.Kit.PaceScale);
    if(!Escape && F.Action!=EA::Crawl)Speed*=1.-.84*F.Body.Prone;
    for(const auto& O:State.Units)
    {
        if(O.Id==F.Id||!O.Active())continue;
        const FVector Offset=F.Foot-O.Foot;
        const double D=Offset.Size2D();
        const bool FormingUp=F.Order.Active() && O.Order.Active() && O.Team==F.Team &&
            FVector::DistSquared2D(F.Order.Anchor,O.Order.Anchor)<100.;
        const double Spacing=O.Team!=F.Team?540.:FormingUp?(Hall?190.:430.):Hall?280.:Contact?775.:740.;
        if(D>=Spacing||D<.1||SideStep||F.Action==EA::Rescue)continue;
        if (D<385. && !RoutesRef().Sees(Raised(F.Foot,118),Raised(O.Foot,118)))continue;
        const FVector Away=Offset.GetSafeNormal2D();
        const double Weight=1.-D/Spacing;
        if(!Priority && O.Team==F.Team && D<165. && Wish.Dot(Away)<-.55 &&
            (O.Action==EA::Drag || O.Action==EA::Rescue || (O.Moving() && F.Id>O.Id)))
        {
            Speed*=.52;
            if(O.Action==EA::Drag && O.Move.Dot(Wish)>0.)Travel.YieldUntil=State.Time+.18f;
        }
        Lateral+=Away*Weight*1.42;
        if(Wish.Dot(Away)<-.83 && D<177.)
            Lateral+=FVector(-Wish.Y,Wish.X,0.)*(Travel.Side<0?-.745:.745);
    }
    if((F.Position.Valid() || F.Order.Active()) && Range(F.Foot,F.FinalGoal)<266.) Lateral*=Range(F.Foot,F.FinalGoal)/266.;
    // Converge on the actual corner instead of circling it under the
    // repulsion of nearby teammates. Physical clearance still applies.
    Lateral*=FMath::Clamp((Range(F.Foot,Target)-48.)/105.,0.,1.);
    // Steering may space the squad out, but must never reverse a waypoint
    // or keep a soldier running sideways against a wall.
    const double Step=FMath::Min(Range(F.Foot,Target),Speed*Dt);
    const FVector Steer=(Wish+Lateral-Wish*Lateral.Dot(Wish)*.83).GetSafeNormal2D();
    FVector BlockingNormal=FVector::ZeroVector;
    auto Try=[&](FVector Heading)
    {
        FVector Next=RoutesRef().Ground(F.Foot+Heading*Step);
        // A slide around another body must not bypass the crossing reservation.
        if(RoutesRef().Road(Next))return false;
        if(!Escape && !SideStep && F.Pressure.Pinned(State.Time) && !F.Pressure.CanReachWhilePinned(Next))return false;
        int Near=0;
        FVector Centre=FVector::ZeroVector;
        for(const auto& Other:State.Units)
        {
            if(Other.Id==F.Id || !Other.Active())continue;
            if((Other.Crossing.bRunning || Other.Crossing.bWaiting) &&
                FMath::PointDistToSegmentSquared(Next,Other.Foot,Other.Crossing.Exit)<FMath::Square(Other.Crossing.bWaiting?440.:340.) &&
                FMath::PointDistToSegmentSquared(Next,Other.Foot,Other.Crossing.Exit)<
                FMath::PointDistToSegmentSquared(F.Foot,Other.Foot,Other.Crossing.Exit))return false;
            // Yield for the fraction of a second left in a neighbour's burst.
            // Reserve the line only while his trigger is held, never on reload.
            if(Other.Team==F.Team && Other.Firing() && Other.Burst>0)
            {
                FVector A=Other.Foot,B=Other.BurstTarget.Last;
                A.Z=B.Z=Next.Z;
                const double NewGap=FMath::PointDistToSegmentSquared(Next,A,B);
                if(NewGap<76.*76. && NewGap<FMath::PointDistToSegmentSquared(F.Foot,A,B))return false;
            }
            const bool Yield=Other.Team==F.Team && !SideStep &&
                (Other.Action==EA::Drag || Other.Action==EA::Rescue || Other.Crossing.bRunning);
            const bool SameOrder=F.Order.Active() && Other.Order.Active() && F.Order.Task==Other.Order.Task;
            const double Spacing=Hall?195.:SameOrder?365.:Contact?560.:525.;
            const double Limit=Other.Team==F.Team?(Priority || Yield?88.:
                F.Trapped>.58f?(Hall?120.:314.):Spacing):(Interior?235.:435.);
            if(!Priority && !Hall && Other.Team==F.Team && Range(Next,Other.Foot)<520. &&
               RoutesRef().Sees(Raised(Next,125),Raised(Other.Foot,125)))
            {
                Centre+=Other.Foot;
                ++Near;
            }
            if(Range(Next,Other.Foot)<Limit&&Range(Next,Other.Foot)<Range(F.Foot,Other.Foot))
            {
                // A separating wall should not block movement on the other side.
                if(RoutesRef().Sees(Raised(Next,125),Raised(Other.Foot,125)))
                {
                    if(Other.Team==F.Team)BlockingNormal=(F.Foot-Other.Foot).GetSafeNormal2D();
                    return false;
                }
            }
        }
        if(Near>=2 && Range(Next,Centre/Near)<Range(F.Foot,Centre/Near))
        {
            BlockingNormal=(F.Foot-Centre/Near).GetSafeNormal2D();
            return false;
        }
        for(const auto& V:State.Vehicles)
            if(V.Active() && Range(Next,V.Foot)<128. && Range(Next,V.Foot)<Range(F.Foot,V.Foot))return false;
        if (!RoutesRef().CanPass(F.Foot,Next) || !RoutesRef().CanPass(Next,Target))return false;
        F.Travel+=Range(Next,F.Foot); F.LastTransit=State.Time;
        if(!F.Order.Active() && (F.Action==EA::Search || F.Action==EA::Flank))
            Travel.RecordCourse(Next,State.Time);
        else
        {
            Travel.Course=FVector::ZeroVector;
            Travel.TurnSince=-1; Travel.SampleAt=-1000;
        }
        F.Move=(Next-F.Foot)/Dt; F.Move.Z=0;
        F.Foot=Next;
        return true;
    };
    if ((Wish.Dot(Steer)>.45 && Try(Steer)) || Try(Wish))F.Trapped=0;
    else
    {
        F.Move=FVector::ZeroVector;
        F.Trapped+=Dt;
        if(F.Trapped>.26f && !SideStep && !F.Pressure.Pinned(State.Time))
        {
            // Commit to a passing side for the duration of the obstruction.
            const bool Ally=!BlockingNormal.IsNearlyZero();
            const FVector Axis=Ally?-BlockingNormal:Wish;
            const FVector Right(-Axis.Y,Axis.X,0.);
            if(!Travel.Side)
                Travel.Side=RoutesRef().CanPass(F.Foot,F.Foot+Right*120.)?1:-1;
            // The tangent of the blocking body always increases separation.
            // A vector perpendicular to our goal may still point into the ally.
            const FVector Slide=(Right*Travel.Side-Axis*(Ally?.08:0.)).GetSafeNormal2D();
            if(F.Trapped<.92f && Try(Slide))return;
        }
        if(F.Trapped>(SideStep?.46f:1.05f))
        {
            Travel.Avoid=Target; Travel.AvoidUntil=State.Time+MotionRules.StallSeconds;
            Travel.Side=0; F.NextPlan=0; F.Path.Reset(); F.Trapped=0;
        }
    }
}

void ACombatBattleSimulation::Fire(FCombatFighter& F)
{
    FCombatWeaponSystem{State,RoutesRef(),*this,Witnesses,bTrace}.Fire(F);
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
        for(const auto& Squad:State.Squads) if(Squad.Helper>=0)CancelRescue(Squad.Id,TEXT("end"));
        for(auto& F:State.Units)
        {
            if(bTrace && F.Burst>0 && F.Burst<F.BurstSize)UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d end"),State.Time,F.Id);
            if(F.Burst>0)Witnesses.BurstInterrupted(F.Id);
            F.Move=FVector::ZeroVector;
            F.Burst=0;
            F.Order={};
            if (F.Active())SetAction(F,EA::Hold);
        }
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("road_audit steps=%d stops=%d fighting=%d unscreened=%d entries=%d recoveries=%d"),
            RoadAudit.Steps,RoadAudit.Stops,RoadAudit.Shots,RoadAudit.Clear,RoadAudit.Entries,RoadAudit.Recoveries);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("exposure_audit legs=%d screened=%d transit=%d stopped=%d sightlines=%d gaps=%d no_shelter=%d edge_legs=%d edge_steps=%d"),
            RoadAudit.Legs,RoadAudit.Screened,RoadAudit.OpenSteps,RoadAudit.OpenStops,
            RoadAudit.ScreenSteps,RoadAudit.Missing,RoadAudit.Unsafe,RoadAudit.EdgeLegs,RoadAudit.EdgeSteps);
        UE_LOG(LogCombat,Display,TEXT("end %.2f winner=%d elimination remaining %d %d"),State.Time,State.Winner,Blue,Red);
        Report();
    }
}

void ACombatBattleSimulation::StepSimulation()
{
    if (State.bFinished || State.bDeploying)return;
    State.Time=float(++State.SimFrame)*FixedStep;
#if WITH_EDITOR
    if(bPoseStudy){PoseStudy();return;}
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
            if(!F.bDead && State.Time-F.DownAt>F.BleedSeconds(State.Rules)+UE_KINDA_SMALL_NUMBER)
            {
                if(State.Squads[F.Squad].Casualty==F.Id)CancelRescue(F.Squad,TEXT("expired"));
                F.bDead=true;SetAction(F,EA::Lost);
            }
            continue;
        }
        const bool Resting=!F.Moving()&&!F.Firing();
        F.Stamina=FMath::Clamp(F.Stamina+Dt*(F.Moving()?-1.21f:Resting?5.3f:.85f),0.f,100.f);
        F.Suppression=FMath::Max(0.f,F.Suppression-Dt*(F.bSheltered?13.f:7.4f)*F.Mind.Nerve);
        const float Change=F.Suppression>42?-1.9f:(State.Time-F.LastIncoming>1.6f?2.6f:.52f);
        F.Organisation=FMath::Clamp(F.Organisation+Dt*Change,0.f,100.f);
    }
    const bool CommandTick=State.SimFrame%ThinkTicks==0 || State.SimFrame==MoveTicks;
#if WITH_EDITOR
    if(ProjectileView>=0 || bEvacTest)
    {
        if(CommandTick){if(ProjectileView>=0)ProjectilePreviewTick();else EvacuationTestTick();}
    }
    else
#endif
    {
        SCOPED_NAMED_EVENT(CombatThinking,FColor::Yellow);
#if WITH_EDITOR
        static const bool Profile=FParse::Param(FCommandLine::Get(),TEXT("CombatAIProfile"));
        double Stopwatch=Profile?FPlatformTime::Seconds():0.;
        auto Sample=[&](int I){if(Profile){const double T=FPlatformTime::Seconds();ProfileMs[I]+=(T-Stopwatch)*1000.;Stopwatch=T;}};
#endif
        if(!State.Projectiles.IsEmpty())State.Tactics.Locate(State);
        ReactToDanger();
        {SCOPED_NAMED_EVENT(CombatPerception,FColor::White);Sense();}
        {SCOPED_NAMED_EVENT(CombatInfluence,FColor::Red);State.Tactics.Refresh(State,RoutesRef());}
#if WITH_EDITOR
        Sample(0);
#endif
        if(CommandTick){SCOPED_NAMED_EVENT(CombatCoordination,FColor::Blue);CoordinateForces();}
#if WITH_EDITOR
        Sample(1);
#endif
        {SCOPED_NAMED_EVENT(CombatVehicles,FColor::Green);UpdateVehicles(Dt);}
#if WITH_EDITOR
        Sample(2);
#endif
        for(int J=0;J<State.Units.Num();++J)
        {
            auto& F=State.Units[(J+Frame)%State.Units.Num()];
            if(!F.Active() || State.Time<F.Mind.NextThink)continue;
            const bool Busy=F.Pressure.bLocalDanger || F.Exposing() || F.Action==EA::Retract ||
                State.Squads[F.Squad].Helper==F.Id || F.Mind.EvadeUntil>State.Time;
            const auto& Settings=State.Rules.Decisions;
            const float Period=1.f/((Busy || F.HasRoute() || F.Order.Active() || State.Time-F.LastThreat<4.5f)?
                Settings.ThinkHz:Settings.IdleThinkHz);
            F.Mind.NextThink=FMath::Max(F.Mind.NextThink,State.Time-Dt)+Period;
            Decide(F);
        }
#if WITH_EDITOR
        Sample(3);
        if(Profile && State.SimFrame%(ClockHz*10)==0)
        {
            UE_LOG(LogCombat,Display,TEXT("ai_profile %.0f last10s_ms sense=%.1f command=%.1f vehicles=%.1f decide=%.1f"),
                State.Time,ProfileMs[0],ProfileMs[1],ProfileMs[2],ProfileMs[3]);
            for(auto& T:ProfileMs)T=0;
        }
#endif
    }
    for(auto& F:State.Units)F.PreviousFoot=F.Foot;
    for(int J=0;J<State.Units.Num();++J) Walk(State.Units[(J+Frame)%State.Units.Num()],Dt);
    for (auto& F:State.Units)
    {
        UpdatePosture(F,Dt);
        if(bTrace && F.Active())AuditRoadStep(F);
    }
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
    PresentVehicles(Alpha);
    for(const auto& F:State.Units)Figures[F.Id]->Present(F,State.Time,Dt,Alpha);
    if(!IsRunningDedicatedServer() && !IsRunningCommandlet())Effects->Update(*this);
}
void ACombatBattleSimulation::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if(State.bDeploying)
    {
        PresentVehicles(1.f);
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
    for(const auto& V:State.Vehicles)
        UE_LOG(LogCombat,Display,TEXT("vehicle %.2f id=%d role=%d team=%d squad=%d hp=%.0f stores=%d x=%.1f y=%.1f travel=%.1f report=%.2f"),
            State.Time,V.Id,int32(V.Spec.Role),V.Spec.Team,V.Assigned,V.Health,V.Stores,V.Foot.X*.01,V.Foot.Y*.01,V.Travel*.01,V.LastReport);
    for(const auto& F:State.Units)if(F.Active())
    {
        const FVector Next=F.HasRoute()?F.Path[F.Step]:F.Foot;
        UE_LOG(LogCombat,Display,TEXT("posture %.2f %d squad=%d duty=%d phase=%d low=%.2f prone=%.2f lift=%.2f lean=%.2f brace=%.2f goal=%.1f,%.1f next=%.1f,%.1f team=%d ammo=%d spare=%d waiting=%d transit=%d"),
            State.Time,F.Id,F.Squad,int32(F.Assignment.Duty),int32(F.Assignment.Phase),F.Body.Fold,F.Body.Prone,F.Body.Lift,F.Body.Lean,F.Body.Brace,
            F.FinalGoal.X*.01,F.FinalGoal.Y*.01,Next.X*.01,Next.Y*.01,F.Team,F.Ammo,F.SpareMagazines,F.Crossing.bWaiting,F.Crossing.bRunning);
    }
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
    State.Tactics.Rebuild(Map);
    for(auto& Party:State.Parties){Party.NextPlan=0;Party.Entry=INDEX_NONE;}
    for(auto& V:State.Vehicles){V.Path.Reset();V.NextOrder=0;}
    Witnesses.Collapsed(Change.Collapsed,Blast.Born);
    auto Lost=[&](int Slot){return !Map.Cover.IsValidIndex(Slot) || Map.Cover[Slot].Surface.IsNone();};
    for(const auto& Q:State.Squads)
    {
        if(Q.Helper>=0 && Q.Evac.Slot>=0 && Lost(Q.Evac.Slot))RecheckEvacuation(State.Units[Q.Helper],TEXT("demolished"));
    }
    for(auto& F:State.Units)
    {
        if(Change.Collapsed.ContainsByPredicate([&](const FBox& Box){return Box.IsInsideOrOnXY(F.Foot);}))
        {
            if(F.HasRoute())Evidence.LostRoute.Add(F.Id);
            F.Foot=Map.Ground(F.Foot);
            F.PreviousFoot=F.Foot;
            F.Path.Reset();F.NextPlan=0;
        }
        const auto Missing=[&](const FCombatPosition& Post)
        {
            return Post.Valid() && ((Post.Slot!=FCombatPosition::LocalSlot && Lost(Post.Slot)) ||
                !Map.Sheltered(Post.Hide,Post.Watch.Last));
        };
        if(Missing(F.LastCover))F.LastCover={};
        if(Missing(F.Position))
        {
            Evidence.LostCover.Add(F.Id);
            if(F.Firing())
            {
                if(F.Burst>0 && F.Burst<F.BurstSize)
                {
                    if(bTrace)UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d uncovered"),State.Time,F.Id);
                    Witnesses.BurstInterrupted(F.Id);
                }
                F.Burst=0;
                F.Body.Weapon=EWeaponPosture::Ready;
                SetAction(F,EA::Look);
                F.Mind.NextThink=State.Time;
            }
            LetGo(F);
            F.bSheltered=false;
        }
        if(F.HasRoute() && Change.Bounds.ExpandBy(1600.).IsInsideOrOnXY(F.Foot) && !Map.CanPass(F.Foot,F.Path[F.Step]))
        {
            Evidence.LostRoute.Add(F.Id);
            F.Path.Reset();F.NextPlan=0;
        }
    }
    Witnesses.AttachGeometry(Blast,Evidence);
}


#if WITH_EDITOR
// An isolated camera/animation study. During normal play only the soldier
// brain chooses these poses. This never modifies the map or authored clips.
void ACombatBattleSimulation::PoseStudy()
{
    if(State.SimFrame%4)return;
    auto& F=State.Units[0];
    if(State.SimFrame==4)
    {
        F.Foot=RoutesRef().Ground(FVector(-1120,0,0));
        F.PreviousFoot=F.Foot;
        for(int I=1;I<Figures.Num();++I)Figures[I]->SetActorHiddenInGame(true);
    }
    const float T=State.Time;
    const bool Duck=T>1.8f && T<6.5f;
    const bool Over=T>2.45f && T<3.55f;
    const int Side=T>4.f && T<5.f?-1:T>5.45f && T<6.45f?1:0;
    const bool Running=T>=.5f && T<1.8f;
    const bool Prone=T>6.8f && T<10.4f;
    const bool Crawl=T>8.25f && T<9.85f;
    F.PreviousFoot=F.Foot;
    F.Move=FVector(Running?248.:Crawl?76.:0.,0,0);
    F.Foot=RoutesRef().Ground(F.Foot+F.Move/30.);
    F.AimPoint=F.Foot+FVector(8000,0,0);
    F.Mind.ProneUntil=Prone?11.f:0.f;
    F.Mind.DiveUntil=Prone?10.4f:0.f;
    F.Body.Weapon=Side?EWeaponPosture::AroundCorner:Over?EWeaponPosture::Raised:EWeaponPosture::Ready;
    if(Over || Side)F.Body.LeanSide=float(Side);
    F.Action=Running?EA::Bound:Crawl?EA::Crawl:Prone?EA::Aim:Over || Side?EA::BlindFire:Duck?EA::Recover:EA::Look;
    if(((F.Body.Lift>.98f && (Over || Side)) || (Prone && !Crawl)) && T>F.LastShot+.23f)F.LastShot=T;
    UpdatePosture(F,1.f/30.f);
}
#endif
