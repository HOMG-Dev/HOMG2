#include "Combat/CombatBattle.h"
#include "Combat/CombatInfantry.h"
#include "Combat/CombatEffectsComponent.h"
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
constexpr float ThinkTime=.2f;
constexpr float ReloadSeconds=2.35f;
constexpr float MemorySeconds=9.f;
constexpr float FireWindow=3.5f;
constexpr float CQBSearchSeconds=6.5f;
FVector Raised(FVector P,float Z){P.Z+=Z;return P;}
double Range(FVector A,FVector B){return FVector::Dist2D(A,B);}
int ForwardSign(int Team){return Team==0?1:-1;}
bool Motion(EA Action)
{
    return Action==EA::Move||Action==EA::Bound||Action==EA::Flank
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
        case EA::Launch:return TEXT("榴弹");
        case EA::BlindFire:return TEXT("盲射");
        case EA::Deploy:return TEXT("准备");
        case EA::Move:return TEXT("移动");
        case EA::Bound:return TEXT("跃进");
        case EA::Flank:return TEXT("迂回");
        case EA::GetCover:return TEXT("找掩体");
        case EA::Scatter:return TEXT("散开");
        case EA::Engage:return TEXT("室内接敌");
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
        case EA::Capture:return TEXT("占领");
        case EA::Hold:return TEXT("驻守");
        default:return TEXT("警戒");
    }
}

ACombatBattleSimulation::ACombatBattleSimulation()
{
    Effects=CreateDefaultSubobject<UCombatEffectsComponent>(TEXT("OrdnanceEffects"));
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
    bTrace=FParse::Param(FCommandLine::Get(),TEXT("CombatTrace"));
    FParse::Value(FCommandLine::Get(),TEXT("CombatSeed="),Seed);
    SetupMap();
    RouteProvider=CreateRouteProvider();
    if(!RouteProvider)
    {
        UE_LOG(LogCombat,Error,TEXT("Combat map did not provide a route adapter"));
        SetActorTickEnabled(false);
        return;
    }
    RoutesRef().Build(GetWorld());
    Zones[0].Center=RoutesRef().ObjectiveCenter(0);
    Zones[1].Center=RoutesRef().ObjectiveCenter(1);
    for(int I=0;I<14;++I)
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
    if(FParse::Param(FCommandLine::Get(),TEXT("CombatSupportTest")))
    {
        RunSupportTest();
        SetActorTickEnabled(false);
        FPlatformMisc::RequestExit(false);
        return;
    }
#endif
    if(FParse::Param(FCommandLine::Get(),TEXT("CombatCQBProbe")))
        bCQBProbe=ConfigureCQBProbe();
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
        if(RoutesRef().Plan(Units[0].Foot,A,{},EnemyA,0,true).IsEmpty() ||
           RoutesRef().Plan(Units[7].Foot,B,{},EnemyB,0,true).IsEmpty())continue;
        for(auto& F:Units)
        {
            F.Path.Reset();F.Position={};F.Target=INDEX_NONE;F.bOverwatch=false;
            if(F.Id!=0 && F.Id!=7){F.Health=0;F.bDead=true;SetAction(F,EA::Lost);continue;}
            F.bDead=false;F.Health=100;F.Ammo=F.Kit.Capacity();F.Suppression=F.Organisation=0;
            F.Stamina=100;F.Seen={};F.CloseContact={};F.bCQBSearch=false;
            F.CQBGoal=FVector::ZeroVector;F.CQBGoalTarget=INDEX_NONE;
            F.Arrival=F.NextShot=F.LastIncoming=F.StopUntil=0;
            F.LastShot=0;F.RespondedAt=-1000;F.LastAction=0;F.LastTransit=0;
            F.LastCQBLog=-1000;F.Burst=F.BurstSize=0;
            F.Lane=F.Number=0;F.Group=F.Id==0?0:1;F.Approach=-1;
            F.Foot=RoutesRef().Nodes[F.Id==0?Pair.A:Pair.B].Foot;
            F.AimPoint=F.Foot;F.FinalGoal=F.Foot;F.Step=0;
            F.bDressing=false;F.Crouch=0;
            F.NextPlan=F.NextCover=F.BoundUntil=0;
            SetAction(F,EA::Look);
            Figures[F.Id]->SetActorLocation(F.Foot);
            Figures[F.Id]->SetActorHiddenInGame(false);
        }
        Squads[0]=FCombatSquad();Squads[1]=FCombatSquad();
        Squads[0].MovingGroup=0;Squads[1].MovingGroup=1;
        UE_LOG(LogCombat,Display,TEXT("[CQB TEST] wall-separated pair %.2f %.2f -> %.2f %.2f range=%.1f direct=0"),
            A.X*.01,A.Y*.01,B.X*.01,B.Y*.01,Pair.Range*.01);
        return true;
    }
    UE_LOG(LogCombat,Error,TEXT("[CQB TEST] Could not find a wall-separated pair with reachable doorways"));
    return false;
}

void ACombatBattleSimulation::ResetEncounter()
{
    bDeploying=false;
    PreviewId=INDEX_NONE;
    DeploymentHistory.Reset();
    Time=Remainder=NextSnapshot=0;
    Winner=-1; bFinished=false; SimFrame=0;
    Score[0]=Score[1]=0;
    ClearOrdnance();
    Units.Reset(14);
    Shots.Reset();
    Random.Initialize(Seed++);
    for (auto& Z:Zones)
    {
        Z.Owner=-1; Z.Count[0]=Z.Count[1]=0; Z.Progress=0;
    }
    for(int Side=0;Side<2;++Side)
    {
        Squads[Side]=FCombatSquad();
        Squads[Side].MovingGroup=Side;
        // Ask the map for deployment targets, then snap each target to its
        // nearest connected walkable sample and preserve team spacing.
        for(int I=0;I<7;++I)
        {
            const FVector Desired=RoutesRef().SpawnPoint(Side,I);
            int Best=-1;double Value=1.e20;
            for(int J=0;J<RoutesRef().Nodes.Num();++J)
            {
                const auto& N=RoutesRef().Nodes[J]; if(N.Nearby.IsEmpty()) continue;
                double D=Range(N.Foot,Desired);
                if (D>Value)continue;
                for(auto& Other:Units)
                    if (Range(Other.Foot,N.Foot)<678.) D+=4400.;
                if(D<Value){Value=D;Best=J;}
            }
            if (!RoutesRef().Nodes.IsValidIndex(Best))
            {
                UE_LOG(LogCombat,Error,TEXT("No connected spawn at side %d slot %d"),Side,I);
                bFinished=true;return;
            }
            FCombatFighter F;
            F.Team=Side;F.Number=I;F.Id=Side*7+I;
            F.Kit=FCombatLoadout::For(I==3?ECombatRole::Heavy:ECombatRole::Infantry);
            F.Ammo=F.Kit.Capacity();
            F.PreviousFoot=F.Foot=RoutesRef().Nodes[Best].Foot;
            F.Lane=I<4?0:1;
            F.Approach=(I==0||I==2||I==6)?I:-1;
            F.Group=(I+Side)%2;
            F.Stamina=Random.FRandRange(94,100);
            F.AimPoint=Zones[F.Lane].Center;
            F.NextShot=1.5f+.09f*I;
            Units.Add(F);
            auto* Fig=Figures[F.Id].Get();
            Fig->SetActorLocation(F.Foot);
            Fig->InitVisuals(Side,F.Kit.IsHeavy());
        }
    }
    UE_LOG(LogCombat,Display,TEXT("Round %d ready. %d soldiers. HandGrip=%d Muzzle=%d"),Seed-1,Units.Num(),
        Figures[0]->Body->DoesSocketExist(TEXT("HandGrip_R")),Figures[0]->Gun->DoesSocketExist(TEXT("Muzzle")));
    if(bTrace)for(const auto& F:Units)
        UE_LOG(LogCombat,Display,TEXT("kit %d %s %d %d %d %d"),F.Id,F.Kit.IsHeavy()?TEXT("heavy"):TEXT("infantry"),
            F.Ammo,F.Kit.Frags,F.Kit.Smokes,F.Kit.Rounds);
}

int32 ACombatBattleSimulation::CountActive(int Team) const
{
    int N=0;
    for(const auto& F:Units) if (F.Team==Team&&F.Active())++N;
    return N;
}

bool ACombatBattleSimulation::IsInside(int Zone,FVector P) const
{
    return RoutesRef().ContainsObjective(Zone,P);
}

bool ACombatBattleSimulation::HasIndoorPresence() const
{
    for(const auto& F:Units)
        if (!F.bDead && RoutesRef().IsIndoor(F.Foot)) return true;
    return false;
}

bool ACombatBattleSimulation::FriendlyClear(const FCombatFighter& From,FVector Start,FVector End) const
{
    for(const auto& Ally:Units)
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
    if(Time<1.17f)return;
    for(auto& F:Units)
    {
        if (!F.Active())continue;
        auto& Q=Squads[F.Team];
        int Target=-1;
        bool bTargetVisible=false;
        FCombatContact Observation;
        double Best=1.e20;
        for(const auto& E:Units)
        {
            if(E.Team==F.Team || !E.Active())continue;
            const double D=Range(F.Foot,E.Foot);
            const double MaxSight=(E.Moving()||Time-E.LastShot<2.f)?32500.:26500.;
            const bool bVisual=D<=MaxSight*(1.-F.Suppression*.0035) &&
                VisibleLine(Raised(F.Foot,F.HeadHeight()),Raised(E.Foot,E.HeadHeight()));
            // Nearby footsteps and rifle reports carry through an indoor
            // partition. They reveal a search area, never a clear firing lane.
            const bool bLocalAudio=!bVisual && D<1120. && FMath::Abs(F.Foot.Z-E.Foot.Z)<185. &&
                (E.Moving() || E.Firing() || Time-E.LastShot<1.55f);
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
            if(bVisual || !Contact.bVisual || Time-Contact.Stamp>8.f)
                Contact={Reported,Time,E.Id,bVisual};
            const double Cost=D*(F.Target==E.Id?.72:1.)*(Time-E.LastShot<1.3?.78:1.)*
                (IsInside(F.Lane,E.Foot)?.79:1.);
            if(Cost<Best){Target=E.Id;Best=Cost;bTargetVisible=bVisual;Observation={Reported,Time,E.Id,bVisual};}
        }
        F.Target=Target;
        if(Target>=0)
        {
            const bool bContinueSearch=F.bCQBSearch &&
                F.CloseContact.Enemy==Target && !bTargetVisible;
            F.Seen=Observation;
            F.bCQBSearch=!bTargetVisible && Range(F.Foot,Units[Target].Foot)<1120. &&
                FMath::Abs(F.Foot.Z-Units[Target].Foot.Z)<185.;
            if(!bContinueSearch)
            {
                F.CloseContact=F.Seen;
                F.CQBGoal=FVector::ZeroVector;
                F.CQBGoalTarget=INDEX_NONE;
                if(F.bCQBSearch)F.LastCQBLog=-1000.f;
            }
            // Doorway approaches can take several seconds in a narrow interior.
            // Keep the sound cue alive while the reported enemy is still nearby.
            F.CQBUntil=F.bCQBSearch?Time+CQBSearchSeconds:0.f;
            if (Time-Q.Radio.Stamp>1.2f)
            {
                Q.ContactSince=Time;
                if(bTrace)
                {
                    if(F.bCQBSearch)
                    {
                        UE_LOG(LogCombat,Display,TEXT("t=%.1f heard %d->%d %.1f m visual=0 hall=1"),Time,F.Id,Target,Range(F.Seen.Last,F.Foot)/100.);
                    }
                    else
                    {
                        UE_LOG(LogCombat,Display,TEXT("t=%.1f contact %d->%d %.1f m visual=1"),Time,F.Id,Target,Range(F.Seen.Last,F.Foot)/100.);
                    }
                }
            }
            Q.Radio=F.Seen;
            F.LastThreat=Time;
        }
        else if(F.bCQBSearch && Time<=F.CQBUntil && F.CloseContact.Enemy>=0 &&
                Units.IsValidIndex(F.CloseContact.Enemy) && Units[F.CloseContact.Enemy].Active())
        {
            F.Target=F.CloseContact.Enemy;
            F.Seen=F.CloseContact;
        }
        else F.bCQBSearch=false;
    }
    for(auto& F:Units)
    {
        if(!F.Active())continue;
        const auto& Q=Squads[F.Team];
        if(F.Target<0 && Time-F.Seen.Stamp>.6f && Time-Q.Radio.Stamp<1.3f)
        {
            double Best=1.e20;
            for (const auto& C:Q.Contacts)
            {
                if(Time-C.Stamp>1.4f)continue;
                const double Cost=Range(F.Foot,C.Last)+(Time-C.Stamp)*1450.;
                if(Cost<Best){Best=Cost;F.Seen=C;}
            }
            if(F.Seen.Enemy>=0 && Units.IsValidIndex(F.Seen.Enemy) && !F.Seen.bVisual &&
               Range(F.Foot,F.Seen.Last)<1120. &&
               FMath::Abs(F.Foot.Z-F.Seen.Last.Z)<185.)
            {
                F.Target=F.Seen.Enemy;
                F.CloseContact=F.Seen;
                F.bCQBSearch=true;
                F.CQBUntil=Time+CQBSearchSeconds;
            }
        }
        F.bSheltered=Time-F.Seen.Stamp<MemorySeconds && RoutesRef().Sheltered(F.Foot,F.Seen.Last);
    }
}

void ACombatBattleSimulation::Command(int Side)
{
    auto& Q=Squads[Side];
    int N=0, Busy=0, Assigned[2]={0,0};
    float Morale=0;
    for (const auto& F:Units)
    {
        if (F.Team!=Side||!F.Active())continue;
        ++N;Morale+=F.Organisation; ++Assigned[F.Lane];
        if (F.Stamina<20||F.Suppression>55)++Busy;
    }
    if (!N)return;
    Q.Cohesion=FMath::Clamp(Morale/N-(7-N)*3.5f,0.f,100.f);
    // Keep up to two productive distant firing positions manned. The rest of
    // the section manoeuvres. A blocked line, losses or an overdue unsupported
    // objective free these soldiers for a new assignment.
    int32 SupportCount=0;
    const int32 MaxSupport=N>=6?2:(N>=4?1:0);
    for(auto& F:Units)
    {
        if(F.Team!=Side || !F.bOverwatch)continue;
        if(!F.Active() || F.Id==Q.Helper || !F.Position.Valid() || Time-F.LastShot>9.f ||
           Time-F.SupportSince>64.f || F.Suppression>64 || SupportCount>=MaxSupport)
        {
            F.bOverwatch=false;
            F.ReserveUntil=Time+12.f;
        }
        else ++SupportCount;
    }
    // Offer the first sustained support position to the machine gunner.
    for(bool Heavy:{true,false})for(auto& F:Units)
    {
        if(SupportCount>=MaxSupport)break;
        if(F.Kit.IsHeavy()!=Heavy)continue;
        if(F.Team!=Side || !F.Active() || F.bOverwatch || F.Id==Q.Helper || F.ReserveUntil>Time ||
            !F.Position.bReady || Time-F.LastShot>1.f || F.LastShot<F.Arrival ||
            Range(F.Foot,Zones[F.Lane].Center)<(Heavy?3600.:6400.) || Range(F.Foot,F.BurstTarget.Last)<(Heavy?4800.:9000.))continue;
        F.bOverwatch=true;
        F.SupportSince=Time;
        ++SupportCount;
    }
    if (Q.bWithdrawing && Time>Q.RallyUntil)
    {
        Q.bWithdrawing=false;
        for(auto& F:Units)if(F.Team==Side)F.NextPlan=0;
    }
    if(!Q.bWithdrawing && Time>Q.NextWithdrawal && (Q.Cohesion<42||Busy>=4))
    {
        Q.bWithdrawing=true;Q.RallyUntil=Time+5.8f;Q.NextWithdrawal=Time+29;
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("t=%.1f team=%d rally %.0f"),Time,Side,Q.Cohesion);
    }
    if(Time>=Q.SwitchAfter)
    {
        const int Other=1-Q.MovingGroup;
        if(Time-Q.LastSupport[Other]<FireWindow || Time-Q.Radio.Stamp>2.f || Time>Q.SwitchAfter+1.2f)
        {
            Q.MovingGroup=Other;
            Q.SwitchAfter=Time+3.8f;
        }
    }
    AssignRescue(Side);
    if(!bCQBProbe)PlanSupport(Side);
    if (Time<Q.ReassignAfter || N<2)return;
    Q.ReassignAfter=Time+6.f;
    // Keep at least one defender at a held point. Reallocate excess strength to the other.
    for (int Lane=0;Lane<2;++Lane)
    {
        const int Opp=1-Lane;
        const bool Need=Assigned[Lane]==0 || (Zones[Lane].Owner!=Side && Zones[Opp].Owner==Side && Assigned[Opp]>=3)
            || (Zones[Lane].Count[1-Side]>Zones[Lane].Count[Side]+1 && Assigned[Opp]>Assigned[Lane]);
        if (!Need || Assigned[Opp]<2)continue;
        int Id=-1;double Best=1.e20;
        for(auto& F:Units)
        {
            if(F.Team!=Side||!F.Active()||F.Lane!=Opp||F.Id==Q.Helper||F.bOverwatch||F.Exposing()||F.Throwing())continue;
            const double D=Range(F.Foot,Zones[Lane].Center)+F.Suppression*7+(IsInside(Opp,F.Foot)?2700.:0.);
            if (D<Best){Best=D;Id=F.Id;}
        }
        if(Id>=0)
        {
            auto& Moved=Units[Id];
            Moved.Lane=Lane;Moved.Approach=-1;Moved.NextPlan=0;Moved.NextBound=Time;
            if(!Moved.Position.Valid()) Moved.Path.Reset();
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("t=%.1f ordered %d to zone %d"),Time,Id,Lane);
            break;
        }
    }
}

FVector ACombatBattleSimulation::Destination(FCombatFighter& F) const
{
    const double S=F.Team==0?1.:-1.;
    const int Inside=Zones[F.Lane].Count[F.Team];
    if(!IsInside(F.Lane,F.Foot) && (Inside>=2 || (Inside>=1 && Zones[F.Lane].Count[1-F.Team]>0)) &&
       Time-F.Seen.Stamp<MemorySeconds)
    {
        // The doorway is a choke point. Screen it from separate flanks when
        // a teammate is already fighting inside, instead of feeding a queue.
        return RoutesRef().Ground(RoutesRef().DoorScreenPoint(F.Team,F.Lane,F.Number));
    }
    if(F.Approach>=0)
    {
        const FVector Rally=RoutesRef().Ground(RoutesRef().RallyPoint(F.Team,F.Approach));
        if (F.Foot.X*S<Rally.X*S-120. && Range(Rally,F.Foot)>550. && Time<63.f)
            return Rally;
        F.Approach=-1;
    }
    return AssignedPoint(F);
}

FVector ACombatBattleSimulation::AssignedPoint(const FCombatFighter& F) const
{
    return RoutesRef().Ground(RoutesRef().AssignedPoint(F.Team,F.Lane,F.Number));
}

void ACombatBattleSimulation::LetGo(FCombatFighter& F)
{
    F.Position={};
    F.Path.Reset();
    F.NextPlan=0;
    F.NextCover=Time;
}

bool ACombatBattleSimulation::TakeCover(FCombatFighter& F,FVector Goal,ECoverMove Order)
{
    const bool Advance=Order==ECoverMove::Advance;
    const bool Back=Order==ECoverMove::Withdraw;
    const FVector Threat=F.Seen.Last;
    const double Left=Range(F.Foot,Goal);
    const bool Interior=RoutesRef().IsIndoor(F.Foot);
    const bool OnPoint=IsInside(F.Lane,F.Foot);
    const double Reach=Interior ? 1280. : (Advance?4100.:Back?2430.:2540.);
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
        const FVector P=N.Foot;
        const double D=Range(P,F.Foot);
        if(Time<F.AvoidUntil && Range(P,F.BlockedAt)<(Interior?390.:630.))continue;
        if(D>Reach || (J==F.Position.Slot) || (D<230. && (Advance||Back)))continue;
        const double Progress=Left-Range(P,Goal);
        const double Gain=Range(P,Threat)-Range(F.Foot,Threat);
        const bool AtGoal=IsInside(F.Lane,P);
        if (Advance && Progress<(AtGoal?50.:F.Lane==0 && Left<2700.?260.:710.))continue;
        // Keep the two approaches distinct when a clear alternative exists.
        if (Advance && !AtGoal && !OnPoint && ((F.Lane==0 && P.Y>690.) ||
            (F.Lane==1 && P.Y< -520.)))continue;
        if (!Back && !Advance && !AtGoal && Progress< -425. && Time-F.LastIncoming>1.f)continue;
        if (Back && Gain<230.)continue;
        if (!Back && OnPoint && !AtGoal && D>640.)continue;
        if (F.Lane==1 && RoutesRef().IsIndoor(P))continue;
        if(!Interior && !AtGoal && Range(P,Threat)<1800. && Gain<0.) continue;
        if (Range(P,Threat)<(RoutesRef().IsIndoor(P)?535.:960.) && Gain<85.)continue;
        if (AtGoal && !OnPoint && Zones[F.Lane].Count[F.Team]>=2)continue;
        if (N.Normal.Dot((P-Threat).GetSafeNormal2D())<.06)continue;
        double Spacing=0.;
        bool Taken=false;
        for(const auto& O:Units)
        {
            if(O.Id==F.Id || !O.Active() || O.Team!=F.Team)continue;
            const double Limit=RoutesRef().IsIndoor(P)?221.:AtGoal?376.:594.;
            const double Gap=O.Position.Valid()?FMath::Min(Range(P,O.Position.Hide),Range(P,O.Position.Fire)):
                O.HasRoute()?Range(P,O.FinalGoal):Range(P,O.Foot);
            if(Gap<Limit || Range(P,O.Foot)<Limit*.62){Taken=true;break;}
            Spacing+=FMath::Max(0.,Limit*1.58-Gap)*.9;
        }
        const auto& Evac=Squads[F.Team].Evac;
        if(Evac.Slot>=0 && (Range(P,Evac.PatientSpot)<170. || Range(P,Evac.MedicSpot)<170.))continue;
        if(Taken || !RoutesRef().Sheltered(P,Threat))continue;
        const bool Direct=RoutesRef().CanPass(F.Foot,P);
        double Cost=D*(Advance?.42:1.)+(Direct?0.:600.)+Spacing;
        if (Back)Cost-=Gain*.86;
        else if (Advance)Cost-=Progress*1.07;
        else Cost-=Progress*.17;
        if(!Back && AtGoal)Cost-=725.;
        if(!Back && ((F.Lane==0 && P.Y>450.)||(F.Lane==1 && P.Y< -430.)))Cost+=318.;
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
            C.Cost-=Advance?660.:1090.;
            for (const auto& Ally:Units)
                if (Ally.Team==F.Team && Ally.Id!=F.Id && Ally.Active() && Ally.Position.Valid() &&
                    Range(C.Peek,Ally.Position.Fire)<(Interior?171.:334.)) C.Cost+=1800.;
        }
    }
    Choices.Sort([](const FChoice& A,const FChoice& B){return A.Cost<B.Cost;});
    for(const auto& C:Choices)
    {
        const auto& N=RoutesRef().Cover[C.Slot];
        const double D=Range(F.Foot,N.Foot);
        if(!C.bDirect)
        {
            if(!AssignPath(F,N.Foot,true))continue;
            double Detour=0.;
            FVector Prev=F.Foot;
            for(const FVector& P:F.Path){Detour+=Range(Prev,P);Prev=P;}
            if (Detour>D*(Advance?1.42:1.68)+320. || Range(Prev,N.Foot)>10.){F.Path.Reset();continue;}
        }
        else
        {
            F.Path={N.Foot};F.Step=0;
            F.FinalGoal=N.Foot;
        }
        F.Position={C.Slot,N.Foot,C.Peek,F.Seen,false};
        F.NextPlan=Time+FMath::Max(2.2f,float(D/264.)+1.55f);
        F.BoundUntil=0;
        F.NextCover=Time+1.4f;
        if(Back) F.RetreatUntil=Time+5.6f;
        SetAction(F,Back?EA::Retreat:Advance?EA::Bound:EA::GetCover);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("reserve %.2f %d %d %.2f %.2f %.1f %d %s %s"),
            Time,F.Id,C.Slot,N.Foot.X*.01,N.Foot.Y*.01,D*.01,C.bCanFire,*N.Surface.ToString(),F.Label());
        return true;
    }
    F.NextCover=Time+Random.FRandRange(.62f,1.12f);
    return false;
}

bool ACombatBattleSimulation::StartPeek(FCombatFighter& F)
{
    auto& P=F.Position;
    const auto& Q=Squads[F.Team];
    double Best=1.e20;
    bool Found=false;
    for (const auto& C:Q.Contacts)
    {
        const float Age=Time-C.Stamp;
        if(C.Enemy<0 || !C.bVisual || Age>8.f)continue;
        const bool Screened=Obscuration(Raised(P.Hide,145.),Raised(C.Last,146.))>=FCombatSmoke::BlockThreshold;
        if(Age>4.3f && !Screened)continue;
        // Do not use an invisible enemy's current location as a target.
        const double D=Range(P.Hide,C.Last);
        const double Value=D*.17+Age*720.-(F.Target==C.Enemy?800.:0.);
        if (Value>=Best || D<415. || !RoutesRef().Sheltered(P.Hide,C.Last))continue;
        FVector Step;
        if (!RoutesRef().FireStep(P.Slot,C.Last,Step))continue;
        bool Occupied=false;
        for (const auto& O:Units)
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
    F.ExposeUntil=Time+1.85f;
    SetAction(F,EA::Peek);
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("peek %.2f %d %d %.2f %.2f %.2f"),Time,F.Id,P.Slot,
        Range(P.Hide,P.Fire)*.01,P.Watch.Last.X*.01,P.Watch.Last.Y*.01);
    return true;
}

void ACombatBattleSimulation::PullBack(FCombatFighter& F)
{
    F.Burst=0;
    F.bDirectRoomFire=false;
    if(!F.Position.Valid())
    {
        F.Path.Reset();
        F.NextShot=Time+(F.Kit.IsHeavy()?Random.FRandRange(1.35f,2.28f):Random.FRandRange(1.65f,3.48f))+F.Suppression*.014f;
        SetAction(F,EA::Engage);
        return;
    }
    F.Path={F.Position.Hide}; F.Step=0; F.FinalGoal=F.Position.Hide;
    F.TuckUntil=Time+.38f;
    F.NextShot=Time+(F.Kit.IsHeavy()?Random.FRandRange(1.35f,2.28f):Random.FRandRange(1.65f,3.48f))+F.Suppression*.014f;
    F.ExposeUntil=Time+1.8f;
    SetAction(F,EA::Retract);
}

bool ACombatBattleSimulation::HandleCover(FCombatFighter& F,FVector Goal)
{
    auto& P=F.Position;
    auto& Q=Squads[F.Team];
    if(!P.Valid())return false;
    if(F.Firing()) return true;
    if(F.Action==EA::Retract)
    {
        if(!F.AtCover() || Time<F.TuckUntil)
        {
            if(Time<F.ExposeUntil) return true;
            LetGo(F);return false;
        }
        F.Foot=P.Hide;
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("tucked %.2f %d %d %d %.2f"),
            Time,F.Id,P.Slot,RoutesRef().Sheltered(F.Foot,P.Watch.Last),F.Crouch);
        SetAction(F,EA::Hide);
    }
    if(F.Exposing())
    {
        F.AimPoint=P.Watch.Last;
        if (Time>=F.ExposeUntil || F.Suppression>69 || Time-P.Watch.Stamp>8.6f)
        {
            PullBack(F);return true;
        }
        if(F.Action==EA::Peek)
        {
            if(Range(F.Foot,P.Fire)>10. || F.Crouch>.04f)return true;
            SetAction(F,EA::Aim);
            F.AimFrom=Time;
            return true;
        }
        if(Time-F.AimFrom<.17f+.0015f*F.Suppression)return true;
        // A new visual can replace the last observation only while the original
        // hide point still protects against the new direction.
        if(F.Target>=0 && F.Seen.bVisual && ClearShot(F,Units[F.Target]) && RoutesRef().Sheltered(P.Hide,F.Seen.Last))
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
        if(!F.HasRoute() || Time>=F.NextPlan)
        {
            F.BlockedAt=P.Hide;
            F.AvoidUntil=Time+6.5f;
            LetGo(F);
            F.NextCover=Time+.45f;
            return false;
        }
        return true;
    }
    if(!P.bReady)
    {
        F.Foot=P.Hide;
        P.bReady=true;
        F.Arrival=Time;
        F.Path.Reset();
        F.TuckUntil=Time+Random.FRandRange(.44f,1.08f);
        F.NextBound=Time+Random.FRandRange(2.75f,6.2f);
        if (F.Action==EA::Retreat)F.NextBound=Time+6.f;
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("arrived %.2f %d %d %d"),Time,F.Id,P.Slot,RoutesRef().Sheltered(F.Foot,P.Watch.Last));
    }
    if (Time<F.TuckUntil){SetAction(F,EA::Hide);return true;}
    if(F.Ammo<F.Kit.MinBurst() || (F.bDressing && Time-F.LastHit>1.5f) || F.Suppression>58 || F.Stamina<12)
        return false;
    const bool Here=IsInside(F.Lane,F.Foot);
    const bool Screened=Time>=Q.ScreenFrom && Time<Q.ScreenUntil && Q.ScreenGroup==F.Group &&
        Obscuration(Raised(F.Foot,120),Raised(F.Seen.Last,145))>.35f;
    const bool Supported=Time-Q.LastSupport[1-F.Group]<FireWindow;
    const bool InTurn=Screened || (F.Group==Q.MovingGroup && (Supported||Time-F.LastThreat>2.4f));
    const bool UnderFire=Time-F.LastIncoming<1.25f && F.Suppression>25;
    const bool Unsafe=Time-F.Seen.Stamp<1.8f && !F.bSheltered && (F.Target>=0||UnderFire);
    if(Unsafe && Time>=F.NextCover && Time<F.NextBound &&
        TakeCover(F,Goal,ECoverMove::Scatter))return true;
    const bool Disengaged=Time-F.Seen.Stamp>MemorySeconds;
    const bool Screen=Zones[F.Lane].Count[F.Team]>0 && Range(F.Foot,Goal)<830. && Time-F.LastShot<5.5f;
    if(!Here && !UnderFire && !F.bOverwatch && !Screen &&
        (Disengaged || (Time>F.NextBound-(Screened?1.8f:0.f) && (InTurn||Time>F.NextBound+4.f))) &&
        F.Suppression<45 && !Q.bWithdrawing)
    {
        if(Screened && bTrace)UE_LOG(LogCombat,Display,TEXT("screen_move %.2f %d"),Time,F.Id);
        if (!Disengaged && TakeCover(F,Goal,ECoverMove::Advance))return true;
        LetGo(F);
        F.BoundUntil=Time+6.5f;
        F.BoundDistance=FMath::Max(160.f,float(Range(F.Foot,Goal))-1800.f);
        F.NextCover=Time+.7f;
        return false;
    }
    if(Time>=F.NextShot && !Disengaged && F.Suppression<50)
    {
        if(StartPeek(F))return true;
        if(F.bCQBSearch && F.Health>=27. && F.Stamina>=12. && F.Suppression<58. &&
           F.Ammo>=F.Kit.MinBurst() && !F.bDressing && Time-F.CloseContact.Stamp<1.4f)
        {
            LetGo(F);
            return false;
        }
        F.NextShot=Time+Random.FRandRange(.33f,.73f);
    }
    SetAction(F,Here && Disengaged?(Zones[F.Lane].Owner==F.Team?EA::Hold:EA::Capture):EA::Hide);
    return true;
}

bool ACombatBattleSimulation::AssignPath(FCombatFighter& F,FVector Goal,bool Cautious)
{
    TArray<FVector> Friends;
    for(const auto& Other:Units) if(Other.Team==F.Team && Other.Id!=F.Id && Other.Active())
    {
        Friends.Add(Other.Foot);
        if(Other.Position.Valid())Friends.Add(Other.Position.Hide);
    }
    TOptional<FVector> Known;
    if (Time-F.Seen.Stamp<MemorySeconds)Known=F.Seen.Last;
    if (Range(F.Foot,Goal)>12. && Range(F.Foot,Goal)<1640. && RoutesRef().CanPass(F.Foot,Goal) &&
        (!Cautious || Range(F.Foot,Goal)<720. || !RoutesRef().Road((Goal+F.Foot)*.5)))
        F.Path={Goal};
    else F.Path=RoutesRef().Plan(F.Foot,Goal,Friends,Known,F.Lane,Cautious);
    F.FinalGoal=Goal; F.Step=0; F.NextPlan=Time+Random.FRandRange(3.8,6.3);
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
        for(const auto& Ally:Units)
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
                Time,F.Id,Threat.X*.01,Threat.Y*.01,Goal.X*.01,Goal.Y*.01);
            return true;
        }
    }
    return false;
}

void ACombatBattleSimulation::SetAction(FCombatFighter& F,EA Action)
{
    if (F.Action==Action)return;
    F.Action=Action; F.LastAction=Time;
    if (!Motion(Action))F.Move=FVector::ZeroVector;
}

void ACombatBattleSimulation::Decide(FCombatFighter& F)
{
    if (!F.Active())return;
    auto& Q=Squads[F.Team];
    if (Time<1.17f)return;
    if(F.Throwing())return;
    const int Sign=ForwardSign(F.Team);
    const bool Contact=F.Target>=0&&Units[F.Target].Active();
    const bool Recent=Time-F.Seen.Stamp<MemorySeconds;
    FVector Goal=Destination(F);
    const bool CloseAudio=F.bCQBSearch && Time<=F.CQBUntil && Contact &&
        F.CloseContact.Enemy==F.Target && !F.CloseContact.bVisual &&
        Range(F.Foot,F.CloseContact.Last)<1120. &&
        FMath::Abs(F.Foot.Z-F.CloseContact.Last.Z)<185.;
    const bool CanPursueCQB=CloseAudio && F.Health>=27. && F.Stamina>=12. &&
        F.Suppression<58. && F.Ammo>=F.Kit.MinBurst() && !F.bDressing && Q.Helper!=F.Id;
    if(CloseAudio)Goal=F.CloseContact.Last;
    F.AimPoint=Recent?F.Seen.Last:F.Foot+FVector(Sign*1200,0,0);
    const bool Here=IsInside(F.Lane,F.Foot);
    const bool Alert=Time-F.LastIncoming<1.7f;
    const bool FirstContact=Recent && F.RespondedAt<Q.ContactSince;
    if(F.Action==EA::Recover && Time<F.StopUntil)return;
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
    // A close-quarters burst has no cover slot to drive its action state. Let
    // the fixed-rate firing loop finish it or interrupt it for a crossing ally.
    if(F.Firing() && F.Burst>0 && !F.Position.Valid())return;
    if (FirstContact)
    {
        F.RespondedAt=Time;
        F.NextCover=0; F.BoundUntil=0;
        F.Path.Reset();
        if(F.Position.Valid() && (!F.AtCover()||CloseAudio))LetGo(F);
    }
    if(F.Action==EA::Reload||F.Action==EA::Bandage)
    {
        if(Time<F.ActionEnd && (!FirstContact || F.AtCover()))return;
        if(Time>=F.ActionEnd)
        {
            if(F.Action==EA::Reload) F.Ammo=F.Kit.Capacity();
            else { F.Health=FMath::Min(96.f,F.Health+10); F.bDressing=false; F.bBandaged=true; }
        }
        SetAction(F,EA::Look);
    }
    if(Q.Helper==F.Id && Rescue(F))return;
    if (Recent && Time>F.RetreatUntil+5.5f && (F.AtCover()||!F.Position.Valid()) &&
        ((Q.bWithdrawing && Q.MovingGroup==F.Group) || F.Health<26 || F.Suppression>66)
        && (!Here||F.Suppression>65) && TakeCover(F,Goal,ECoverMove::Withdraw))return;
    if (!CanPursueCQB && HandleCover(F,Goal))return;
    // Fire a short response at a visible room-distance target when no nearby
    // surveyed cover slot is available.
    if(!CanPursueCQB && !F.Position.Valid() && !F.Firing() && F.Target>=0 &&
       F.Target<Units.Num() && RoutesRef().IsIndoor(F.Foot) && RoutesRef().IsIndoor(Units[F.Target].Foot) &&
       F.Health>=27. && F.Stamina>=12. && F.Suppression<58. && F.Ammo>=F.Kit.MinBurst() &&
       !F.bDressing && Q.Helper!=F.Id && Time>=F.NextShot &&
       Range(F.Foot,Units[F.Target].Foot)<1450. &&
       F.Seen.bVisual && ClearShot(F,Units[F.Target]))
    {
        F.BurstTarget=F.Seen;
        F.AimPoint=F.Seen.Last;
        StartBurst(F,EA::Shoot);
        return;
    }
    if(CanPursueCQB)
    {
        if(F.Position.Valid())LetGo(F);
        const bool bEnteringCQB=F.Action!=EA::Engage;
        F.bOverwatch=false;
        const auto& Enemy=Units[F.Target];
        const bool bCanSeeEnemy=VisibleLine(Raised(F.Foot,F.HeadHeight()),Raised(Enemy.Foot,Enemy.HeadHeight()));
        if(!bCanSeeEnemy && F.CQBGoalTarget!=F.Target && Range(F.Foot,Goal)<1200.)
        {
            FVector Opening;
            if(FindCQBApproach(F,F.CloseContact.Last,Opening))
            {
                F.CQBGoal=Opening;
                F.CQBGoalTarget=F.Target;
                Goal=Opening;
                F.LastCQBLog=Time;
                if(bTrace)UE_LOG(LogCombat,Display,TEXT("heard %.2f %d %d %.2f %.2f"),
                    Time,F.Id,F.Target,Enemy.Foot.X*.01,Enemy.Foot.Y*.01);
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
                UE_LOG(LogCombat,Display,TEXT("cqb %.2f %d %d %.2f %.2f halt"),Time,F.Id,F.Target,Goal.X*.01,Goal.Y*.01);
            return;
        }
        if(!F.HasRoute() || Range(F.FinalGoal,Goal)>425. ||
           (Time>=F.NextPlan && Range(F.Foot,Goal)>490.) || Time-F.LastTransit>2.75f)
        {
            FVector CurrentGoal=Goal;
            if(!bCanSeeEnemy && F.CQBGoalTarget==F.Target)
                CurrentGoal=F.CloseContact.Last;
            if(!bCanSeeEnemy && Range(F.Foot,CurrentGoal)<560.)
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
                    UE_LOG(LogCombat,Display,TEXT("cqb %.2f %d %d %.2f %.2f blocked"),Time,F.Id,F.Target,Goal.X*.01,Goal.Y*.01);
                return;
            }
        }
        SetAction(F,EA::Engage);
        if(bTrace && bEnteringCQB)
            UE_LOG(LogCombat,Display,TEXT("cqb %.2f %d %d %.2f %.2f move"),Time,F.Id,F.Target,Goal.X*.01,Goal.Y*.01);
        return;
    }
    const bool Crossing=Time<F.BoundUntil && !Here && Range(F.Foot,Goal)>F.BoundDistance && !Alert;
    if (Recent && !F.Position.Valid() && !Crossing &&
        (Time>=F.NextCover || FirstContact || (Alert && Time-F.LastCheck>.6f)))
    {
        F.LastCheck=Time;
        if(TakeCover(F,Goal,ECoverMove::Scatter))return;
        // No safe destination is currently available. Leave the road and the
        // squad centre before attempting a new search, never stand and shoot.
        if(FirstContact || (Alert && F.Action!=EA::Scatter) || RoutesRef().Road(F.Foot))
        {
            const FVector Toward=(F.Seen.Last-F.Foot).GetSafeNormal2D();
            FVector Side(-Toward.Y,Toward.X,0);
            Side*=F.Number%2?1.:-1.;
            double Best=-1.e20;
            FVector Pick=F.Foot;
            for(const auto& N:RoutesRef().Nodes)
            {
                const double D=Range(N.Foot,F.Foot);
                if(N.bRoad || N.Nearby.IsEmpty() || D<335. || D>1240.) continue;
                double Value=(N.Foot-F.Foot).Dot(Side)*.49+(N.CoverMask?231.:0.);
                for(const auto& O:Units)
                    if(O.Id!=F.Id && O.Team==F.Team && O.Active())
                        Value-=FMath::Max(0.,837.-Range(N.Foot,O.Position.Valid()?O.Position.Hide:O.Foot))*2.;
                if(Value>Best && RoutesRef().CanPass(F.Foot,N.Foot)) { Best=Value;Pick=N.Foot; }
            }
            if(Range(Pick,F.Foot)>10. && AssignPath(F,Pick,true))
            {
                F.NextCover=Time+1.2f;
                SetAction(F,EA::Scatter);return;
            }
        }
    }
    if(F.Action==EA::Scatter && F.HasRoute() && Time<F.NextCover)return;
    if (Recent && !F.Position.Valid() && !Crossing && Time>=F.BoundUntil)
    {
        F.BoundUntil=Time+5.2f;
        F.BoundDistance=FMath::Max(160.f,float(Range(F.Foot,Goal))-1580.f);
    }
    const bool CanRest=F.AtCover()||(!Recent&&!RoutesRef().Road(F.Foot));
    if (CanRest && F.Ammo<F.Kit.MinBurst())
    {
        F.ActionEnd=Time+(F.Kit.IsHeavy()?4.2f:ReloadSeconds);
        SetAction(F,EA::Reload);return;
    }
    if (F.bDressing && CanRest && Time-F.LastHit>1.5f)
    {
        F.ActionEnd=Time+2.55f; SetAction(F,EA::Bandage);return;
    }
    if (CanRest && (F.Suppression>58 || F.Stamina<12 || Time<F.StopUntil ||
        (F.Action==EA::Recover&&(F.Stamina<29||F.Suppression>36))))
    {
        SetAction(F,EA::Recover);return;
    }
    if(F.AtCover())
    {
        SetAction(F,EA::Hide);return;
    }
    if(Here && Range(F.Foot,Goal)<156. && !Contact && !Alert)
    {
        SetAction(F,Zones[F.Lane].Owner==F.Team?EA::Hold:EA::Capture);
        return;
    }
    if(!F.HasRoute()||Range(Goal,F.FinalGoal)>65.||Time>=F.NextPlan||Time-F.LastTransit>2.1f)
    {
        if(!AssignPath(F,Goal,Recent))
        {
            SetAction(F,Here?EA::Hold:EA::Look);return;
        }
    }
    const bool Detour=F.HasRoute()&&(F.Path[F.Step]-F.Foot).GetSafeNormal2D().Dot((Goal-F.Foot).GetSafeNormal2D())<.48;
    SetAction(F,Recent?EA::Bound:Detour?EA::Flank:EA::Move);
}

void ACombatBattleSimulation::Walk(FCombatFighter& F,float Dt)
{
    if(F.Active() && F.Action==EA::Drag){MoveEvacuation(F,Dt);return;}
    if(!F.Active()||!Motion(F.Action)||!F.HasRoute()) {F.Move=FVector::ZeroVector;return;}
    const bool SideStep=F.Action==EA::Peek||F.Action==EA::Retract;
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
    const bool Contact=Time-F.Seen.Stamp<MemorySeconds;
    const float Pace=(SideStep?294.f:Interior?201.f:Contact?532.f:396.f)*
        (.64f+.0036f*F.Health)*(.83f+.0017f*F.Stamina);
    double Speed=Pace*(F.Kit.IsHeavy()?.86:1.);
    for(const auto& O:Units)
    {
        if(O.Id==F.Id||!O.Active())continue;
        const FVector Offset=F.Foot-O.Foot;
        const double D=Offset.Size2D();
        const double Spacing=O.Team!=F.Team?750.:(Interior?215.:Contact?763.:524.);
        if(D>=Spacing||D<.1||SideStep||F.Action==EA::Rescue)continue;
        if (D<385. && !RoutesRef().Sees(Raised(F.Foot,118),Raised(O.Foot,118)))continue;
        const FVector Away=Offset.GetSafeNormal2D();
        const double Weight=1.-D/Spacing;
        if (Wish.Dot(Away)<-.5 && D<105. && O.Moving() && F.Id>O.Id)Speed*=.39;
        Lateral+=Away*Weight*1.42;
        if(Wish.Dot(Away)<-.83 && D<177.)
            Lateral+=FVector(-Wish.Y,Wish.X,0.)*.745;
    }
    if(F.Position.Valid() && Range(F.Foot,F.FinalGoal)<266.) Lateral*=Range(F.Foot,F.FinalGoal)/266.;
    if(F.Position.Valid() && Range(F.Foot,Target)<48.)Lateral=FVector::ZeroVector;
    const double Step=FMath::Min(Range(F.Foot,Target),Speed*Dt);
    const FVector Steer=(Wish+Lateral-Wish*Lateral.Dot(Wish)*.83).GetSafeNormal2D();
    auto Try=[&](FVector Heading)
    {
        FVector Next=RoutesRef().Ground(F.Foot+Heading*Step);
        for(const auto& Other:Units)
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
        F.Travel+=Range(Next,F.Foot); F.LastTransit=Time;
        F.Move=(Next-F.Foot)/Dt; F.Move.Z=0;
        F.Foot=Next;
        return true;
    };
    if (Try(Steer)||Try(Wish))F.Trapped=0;
    else
    {
        F.Move=FVector::ZeroVector;
        F.Trapped+=Dt;
        if (F.Trapped>.42f)
        {
            const FVector Right(-Wish.Y,Wish.X,0.);
            if(!SideStep && (Try(Right)||Try(-Right)))F.Trapped=.26f;
            else {F.NextPlan=0;F.Path.Reset();F.Trapped=0;}
        }
    }
}

void ACombatBattleSimulation::UpdatePosture(FCombatFighter& F,float Dt)
{
    float Want=0.f;
    if (F.Active() && !F.Exposing() && !F.Throwing())
    {
        if(F.Action==EA::Drag)Want=.78f;
        else if(F.AtCover() || F.Action==EA::Aid || F.Action==EA::Bandage ||
           F.Action==EA::Recover || F.Action==EA::Retract)Want=1.f;
        // Use the full-height locomotion clips for bounds and sprints. A
        // path corner or one blocked step must not trigger a squat.
        else if(!F.Moving() && Time-F.LastTransit>.18f && Time-F.Seen.Stamp<MemorySeconds)Want=.80f;
    }
    F.Crouch=FMath::FInterpConstantTo(F.Crouch,Want,Dt,Want>F.Crouch?4.6f:3.9f);
}

void ACombatBattleSimulation::Fire(FCombatFighter& F)
{
    // The fixed weapon clock, independent of the decision tick and the renderer,
    // owns the trigger. An enemy ducking after the first shot leaves rounds
    // hitting the last visible position. They cannot hit through the wall.
    if(!F.Active() || !F.Firing() || Time+.001f<F.NextShot)return;
    if(F.Burst<=0 || F.Ammo<=0){PullBack(F);return;}
    if(F.Position.Valid())F.bDirectRoomFire=false;
    auto& E=Units[F.BurstTarget.Enemy];
    // A direct room-distance response is permitted only while both fighters
    // remain inside and close. Stop as soon as either crosses the doorway.
    // This prevents a short interior contact from spilling into exposed street fire.
    if(!F.Position.Valid() &&
       F.bDirectRoomFire &&
       (Range(F.Foot,E.Foot)>1450. || !RoutesRef().IsIndoor(F.Foot) || !RoutesRef().IsIndoor(E.Foot)))
    {
        if(bTrace && F.Burst<F.BurstSize)UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d uncovered"),Time,F.Id);
        if(F.Burst<F.BurstSize && !bFastForward)Figures[F.Id]->StopReport();
        PullBack(F);
        return;
    }
    const FVector From=Raised(F.Foot,145.);
    FVector Aim=Raised(F.BurstTarget.Last,146.);
    const float Haze=Obscuration(From,Aim);
    const bool Blind=Haze>=FCombatSmoke::BlockThreshold;
    const bool Visible=!Blind && E.Active() && Range(F.BurstTarget.Last,E.Foot)<285. && ClearShot(F,E);
    if(Blind && F.Action!=EA::BlindFire)SetAction(F,EA::BlindFire);
    if(Visible)
    {
        F.BurstTarget.Last=E.Foot;
        F.AimPoint=E.Foot;
        Aim=Raised(E.Foot,E.HeadHeight()-7.);
    }
    if(!FriendlyClear(F,From,Aim))
    {
        if(bTrace && F.Burst<F.BurstSize)UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d crossing"),Time,F.Id);
        if (F.Burst<F.BurstSize && !bFastForward)Figures[F.Id]->StopReport();
        PullBack(F);
        return;
    }
    --F.Burst;--F.Ammo;++F.Shots;
    F.Stamina=FMath::Max(0.f,F.Stamina-.31f);
    F.LastShot=Time;
    F.NextShot=float(SimFrame+RoundTicks)*FixedStep;
    Squads[F.Team].LastSupport[F.Group]=Time;
    const double Distance=Range(F.Foot,Aim)*.01;
    const float Accuracy=FMath::Lerp(1.f,.14f,Haze);
    const float Probability=FMath::Clamp((.038f+.183f/(1.f+float(Distance)*.023f))
        *(.41f+.0059f*F.Organisation)*(1.f-F.Suppression*.0074f)
        *(E.Moving()?.69f:1.f)*(E.bSheltered?.72f:1.f),.011f,.35f)
        *(F.Kit.IsHeavy()?.73f:1.f)*Accuracy;
    bool Hit=Visible && Random.FRand()<Probability;
    FVector To=Aim;
    if (!Hit)
    {
        const float Radius=FMath::Clamp(float(Distance)*.72f,42.f,179.f)*(1.f+Haze*1.25f);
        To+=FVector(Random.FRandRange(-Radius,Radius),Random.FRandRange(-Radius,Radius),
            Random.FRandRange(-Radius*.84f,Radius*.65f));
    }
    FHitResult Block;
    const bool bWallStopped=!RoutesRef().Sees(From,To,&Block);
    if(bWallStopped){To=Block.ImpactPoint;Hit=false;}
    // With no visual, only the dispersed ray can intersect a body. Never snap
    // the aim point to the hidden actor or score against an old coordinate.
    if(Blind && E.Active() && !bWallStopped)
    {
        const FVector Center=Raised(E.Foot,E.HeadHeight()*.76);
        Hit=FMath::PointDistToSegmentSquared(Center,From,To)<38.*38. &&
            RoutesRef().Sees(From,Center) && FriendlyClear(F,From,To);
    }
    if(bTrace && Haze>.001f)
        UE_LOG(LogCombat,Display,TEXT("smoke_fire %.3f %d %d %.3f %.3f %d %d %.2f %.2f %.2f %.2f"),
            Time,F.Id,E.Id,Haze,Accuracy,Visible,Hit,Aim.X*.01,Aim.Y*.01,F.BurstTarget.Last.X*.01,F.BurstTarget.Last.Y*.01);
    Shots.Add({F.Id,From,To,Time});
    if (!IsRunningDedicatedServer() && !IsRunningCommandlet() && !bFastForward)
        Figures[F.Id]->Discharge(To,(F.Shots+F.Id)%3,F.Burst==F.BurstSize-1?F.BurstSize:0);
    if(E.Active() && (Hit || FVector::Dist2D(To,E.Foot)<(F.Kit.IsHeavy()?440.:330.)))
    {
        E.RecordIncoming(F.Id,Time,Hit);
        E.Suppression=FMath::Min(100.f,E.Suppression+(Hit?16.f:6.4f)*(F.Kit.IsHeavy()?1.38f:1.f)*(E.bSheltered?.58f:1.f));
        E.Organisation=FMath::Max(0.f,E.Organisation-(Hit?12.f:1.45f));
        if (Time-E.Seen.Stamp>1.25f)
        {
            auto& Q=Squads[E.Team];
            if (Time-Q.Radio.Stamp>1.2f)Q.ContactSince=Time;
            // An incoming round through smoke supplies no precise counter-spot.
            const bool Spotted=Hit && VisibleLine(Raised(E.Foot,E.HeadHeight()),From);
            FVector Reported=F.Foot;
            if(!Spotted && Haze>.001f)
            {
                Reported.X=FMath::GridSnap(Reported.X,740.);
                Reported.Y=FMath::GridSnap(Reported.Y,740.);
            }
            E.Seen=Q.Radio={Reported,Time,F.Id,Spotted};
            auto& Contact=Q.Contacts[F.Number];
            if(Spotted || !Contact.bVisual || Time-Contact.Stamp>8.f)Contact=E.Seen;
        }
    }
    if(Hit)ApplyWound(E,Random.FRandRange(22.f,41.f),F.Foot,F.Id);
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("shot %.3f %d %d %.1f %d %.1f %d %d %d %d %d %d %d %.2f %.2f %.2f %.2f %d %d %.2f %.2f %d"),
        Time,F.Id,E.Id,Distance,Hit,E.Health,F.Group,F.BurstSize-F.Burst,F.BurstSize,F.Position.Slot,
        RoutesRef().Road(F.Foot),RoutesRef().Sheltered(F.Position.Hide,F.Position.Watch.Last),Visible,
        F.Foot.X*.01,F.Foot.Y*.01,E.Foot.X*.01,E.Foot.Y*.01,
        RoutesRef().IsIndoor(F.Foot)&&RoutesRef().IsIndoor(E.Foot),bWallStopped,To.X*.01,To.Y*.01,F.bDirectRoomFire);
}

void ACombatBattleSimulation::ResolveZones(float Dt)
{
    for(int I=0;I<2;++I)
    {
        auto& Z=Zones[I];
        Z.Count[0]=Z.Count[1]=0;
        for(const auto& U:Units)if(U.Active()&&IsInside(I,U.Foot))++Z.Count[U.Team];
        const int Diff=Z.Count[0]-Z.Count[1];
        const int Old=Z.Owner;
        if (Diff!=0)
        {
            float Strength=FMath::Min(2.25f,1.f+.41f*(FMath::Abs(Diff)-1));
            Z.Progress=FMath::Clamp(Z.Progress+(Diff>0?1.f:-1.f)*Dt*Strength/6.f,-1.f,1.f);
            if (Z.Progress>=1)Z.Owner=0;
            else if (Z.Progress<=-1)Z.Owner=1;
            else if((Z.Owner==0&&Z.Progress<=0)||(Z.Owner==1&&Z.Progress>=0))Z.Owner=-1;
        }
        if(Old!=Z.Owner)UE_LOG(LogCombat,Display,TEXT("t=%.1f zone %d owner=%d"),Time,I,Z.Owner);
        if (Z.Owner>=0 && Z.Count[1-Z.Owner]==0)Score[Z.Owner]+=Dt;
    }
    const int Blue=CountActive(0), Red=CountActive(1);
    if (!Blue||!Red||Time>=Duration)
    {
        bFinished=true;
        ClearOrdnance();
        if(bTrace)for(const auto& F:Units)
            UE_LOG(LogCombat,Display,TEXT("inventory_end %.2f %d %d %d %d"),Time,F.Id,
                F.Kit.Frags,F.Kit.Smokes,F.Kit.Rounds);
        Winner=(!Red&&Blue)?0:(!Blue&&Red)?1:FMath::Abs(Score[0]-Score[1])<.1f?-1:(Score[0]>Score[1]?0:1);
        for(int Side=0;Side<2;++Side) if(Squads[Side].Helper>=0)CancelRescue(Side,TEXT("end"));
        for(auto& F:Units)
        {
            if(bTrace && F.Burst>0 && F.Burst<F.BurstSize)UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d end"),Time,F.Id);
            if(F.Burst>0 && !bFastForward) Figures[F.Id]->StopReport();
            F.Move=FVector::ZeroVector;
            F.Burst=0;
            if (F.Active())SetAction(F,EA::Hold);
        }
        UE_LOG(LogCombat,Display,TEXT("end %.2f winner=%d score %.2f %.2f remaining %d %d"),Time,Winner,Score[0],Score[1],Blue,Red);
        Report();
    }
}

void ACombatBattleSimulation::StepSimulation()
{
    if (bFinished || bDeploying)return;
    Time=float(++SimFrame)*FixedStep;
    constexpr int32 MoveTicks=ClockHz/30;
    constexpr int32 ThinkTicks=ClockHz/5;
    constexpr float Dt=MoveTicks*FixedStep;
    const int Frame=SimFrame/MoveTicks;
    if(SimFrame%MoveTicks!=0)
    {
        for(int J=0;J<Units.Num();++J) Fire(Units[(J+Frame)%Units.Num()]);
        return;
    }
    TickOrdnance();
    Shots.RemoveAll([this](const auto& S){return Time-S.At>.165f;});
    for(auto& F:Units)
    {
        if (!F.Active())
        {
            // Allow treatment on the last tick, including float rounding at the deadline.
            if(!F.bDead && Time-F.DownAt>RescueWindow+UE_KINDA_SMALL_NUMBER)
            {
                if(Squads[F.Team].Casualty==F.Id)CancelRescue(F.Team,TEXT("expired"));
                F.bDead=true;SetAction(F,EA::Lost);
            }
            continue;
        }
        const bool Resting=!F.Moving()&&!F.Firing();
        F.Stamina=FMath::Clamp(F.Stamina+Dt*(F.Moving()?-1.21f:Resting?5.3f:.85f),0.f,100.f);
        F.Suppression=FMath::Max(0.f,F.Suppression-Dt*(F.bSheltered?13.f:7.4f));
        const float Change=F.Suppression>42?-1.9f:(Time-F.LastIncoming>1.6f?2.6f:.52f);
        F.Organisation=FMath::Clamp(F.Organisation+Dt*Change,0.f,100.f);
    }
    if (SimFrame%ThinkTicks==0 || SimFrame==MoveTicks)
    {
#if WITH_EDITOR
        if(bEvacTest)EvacuationTestTick();
        else
#endif
        {
            Sense();Command(0);Command(1);
            for(int J=0;J<Units.Num();++J) Decide(Units[(J+SimFrame/ThinkTicks)%Units.Num()]);
        }
    }
    for(auto& F:Units)F.PreviousFoot=F.Foot;
    for(int J=0;J<Units.Num();++J) Walk(Units[(J+Frame)%Units.Num()],Dt);
    for (auto& F:Units)UpdatePosture(F,Dt);
    for(int J=0;J<Units.Num();++J) Fire(Units[(J+Frame)%Units.Num()]);
    ResolveZones(Dt);
    if (bTrace && Time>=NextSnapshot)
    {
        Report();NextSnapshot+=1.f;
    }
}
void ACombatBattleSimulation::Present(float Dt)
{
    for(const auto& Q:Squads)
    {
        if(Q.Helper<0 || Q.Casualty<0)continue;
        auto& H=Units[Q.Helper];
        if(H.Action==EA::Drag || H.Action==EA::Aid)
            H.AimPoint=Figures[Q.Casualty]->DragAnchor();
    }
    // Display the interval between completed movement samples. Use the
    // fractional tick too, so the mesh moves smoothly even above 120 FPS.
    constexpr int32 MoveTicks=ClockHz/30;
    const float Alpha=bFinished?1.f:FMath::Clamp((float(SimFrame%MoveTicks)+Remainder/FixedStep)/MoveTicks,0.f,1.f);
    for(const auto& F:Units)Figures[F.Id]->Present(F,Time,Dt,Alpha);
    if(!IsRunningDedicatedServer() && !IsRunningCommandlet())Effects->Update(*this);
}
void ACombatBattleSimulation::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if(bDeploying)
    {
        // Only idle animation advances. Never accumulate a backlog for the first live frame.
        DeploymentIdle+=DeltaSeconds;
        for(const auto& F:Units)Figures[F.Id]->Present(F,DeploymentIdle,DeltaSeconds,1.f);
        return;
    }
    Remainder+=FMath::Min(.25f,DeltaSeconds);
    while(Remainder>=FixedStep)
    {
        StepSimulation(); Remainder-=FixedStep;
    }
    if(!bFastForward)Present(DeltaSeconds);
}
void ACombatBattleSimulation::Report() const
{
    if(!bTrace)return;
    for(const auto& F:Units)
        UE_LOG(LogCombat,Display,TEXT("unit %.2f %d %.2f %.2f %.2f %d %d %.1f %.1f %.1f %d %.1f %d %d %d %d %d %s %d %d %d %.2f %d"),
          Time,F.Id,F.Foot.X/100.,F.Foot.Y/100.,F.Foot.Z/100.,F.Lane,F.Group,F.Health,F.Suppression,
          F.Stamina,F.Shots,F.Travel/100.,F.Target,F.Rescues,IsInside(0,F.Foot),IsInside(1,F.Foot),F.HasRoute(),F.Label(),F.Position.Slot,F.AtCover(),RoutesRef().Road(F.Foot),F.Crouch,Time-F.Seen.Stamp<MemorySeconds);
}
