#include "Combat/CombatBattle.h"
#if WITH_EDITOR
#include "Combat/CombatDestruction.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"

namespace SnowfordDamageTest
{
using EP=ECombatPayload;
static constexpr double Bays[]={-406.,406.,-948.,948.,-1490.,1490.,-677.,677.,-1219.,1219.,-135.,135.};
static FVector Facade(double Offset){return FVector(300.+Offset,-1111.,142.);}

static bool FindWood(UWorld* World,const FCombatRouteProvider& Map,FVector& A,FVector& B,FVector& Hit)
{
    double Best=UE_BIG_NUMBER;
    for(TActorIterator<AActor> It(World);It;++It)
    {
        auto* Mesh=Cast<UInstancedStaticMeshComponent>(It->GetRootComponent());
        if(!Mesh || !Mesh->GetStaticMesh() || Mesh->GetStaticMesh()->GetName()!=TEXT("SM_Fence1"))continue;
        for(int I=0;I<Mesh->GetInstanceCount();++I)
        {
            FTransform T;
            if(!Mesh->GetInstanceTransform(I,T,true))continue;
            const FVector P=T.TransformPosition(FVector(0,0,89));
            if(P.SizeSquared2D()>Best)continue;
            const FVector D=T.GetRotation().GetAxisY()*48.;
            FHitResult H;
            if(Map.Sees(P+D,P-D,&H) || H.GetComponent()!=Mesh)continue;
            Best=P.SizeSquared2D();A=P+D;B=P-D;Hit=H.ImpactPoint;
        }
    }
    return Best<UE_BIG_NUMBER;
}
}

bool ACombatBattleSimulation::RunFractureTest()
{
    using namespace SnowfordDamageTest;
    int Count=0,Failures=0;
    auto Verify=[&](bool Pass,const TCHAR* Label)
    {
        ++Count;
        if(!Pass){++Failures;UE_LOG(LogCombat,Error,TEXT("fracture_test failed %s"),Label);}
    };
    auto& Map=RoutesRef();
    State.bFastForward=true;
    const int Nodes=Map.Nodes.Num(),Slots=Map.Cover.Num();
    auto Impact=[&](FVector P,EP Payload)
    {
        State.Time+=2.6f;
        FCombatThrow Throw;
        Throw.Position=P;Throw.Owner=0;Throw.Kind=Payload;Throw.ImpactNormal=FVector(0,1,0);
        Detonate(Throw);
        Destruction->Animate(State.Time+3.f);
    };
    FVector A,B,Hit;
    const bool WoodFound=FindWood(GetWorld(),Map,A,B,Hit);
    Verify(WoodFound,TEXT("wooden fence is physically present"));
    if(WoodFound)
    {
        UE_LOG(LogCombat,Display,TEXT("fracture_test timber %s"),*Hit.ToString());
        Impact(Hit,EP::Smoke);Verify(!Map.Sees(A,B),TEXT("smoke is non-destructive"));
        Impact(Hit,EP::Frag);Verify(Map.Sees(A,B),TEXT("grenade removes fence collision"));
        ResetEncounter();Verify(!Map.Sees(A,B),TEXT("restored timber"));
        Impact(Hit,EP::RPG);Verify(Map.Sees(A,B),TEXT("rocket breaks timber"));
        ResetEncounter();
    }
    const FVector Wall(905,1122.5,82),Across(62,0,0);
    Verify(!Map.Sees(Wall+Across,Wall-Across),TEXT("square stone wall"));
    Impact(Wall,EP::Frag);
    Verify(!Map.Sees(Wall+Across,Wall-Across),TEXT("masonry resists grenade"));
    Impact(Wall,EP::RPG);
    Verify(!Map.Sees(Wall+Across,Wall-Across),TEXT("first rocket leaves masonry standing"));
    Verify(Destruction->LastBrickCount>=3 && Destruction->LastBrickCount<=5,TEXT("first wall impact sheds 3 to 5 individual bricks"));
    Impact(Wall,EP::RPG);
    Verify(!Map.Sees(Wall+Across,Wall-Across),TEXT("second rocket leaves masonry standing"));
    Verify(Destruction->LastBrickCount>=7 && Destruction->LastBrickCount<=9,TEXT("second strike broadens the damaged course"));
    Impact(Wall,EP::RPG);
    Verify(Map.Sees(Wall+Across,Wall-Across),TEXT("third rocket opens masonry sight"));
    ResetEncounter();
    Verify(!Map.Sees(Wall+Across,Wall-Across),TEXT("restored masonry"));

    // The practical case is a cottage wall between the front door and
    // window. Verify both nearby slots and an offset ray through the hole.
    const FVector Home(-5710.,1334.,157.),Facing(0,67.,0);
    Verify(!Map.Sees(Home-Facing,Home+Facing),TEXT("intact cottage wall"));
    for(int I=1;I<=3;++I)
    {
        Impact(Home,EP::RPG);
        Verify(Destruction->LargestBrickCm>0. && Destruction->LargestBrickCm<=31.,TEXT("even through-wall debris stays brick sized"));
        Verify(I==1?(Destruction->LastBrickCount>=3 && Destruction->LastBrickCount<=5):
            I==2?(Destruction->LastBrickCount>=7 && Destruction->LastBrickCount<=9):
            Destruction->LastBrickCount>9,TEXT("cottage loses progressively more local material"));
        Verify(Map.Sees(Home-Facing,Home+Facing)==(I==3),TEXT("cottage third hit only"));
    }
    for(double H:{-9.,9.})
    {
        const FVector Offset(0,0,H);
        Verify(Map.Sees(Home-Facing+Offset,Home+Facing+Offset),TEXT("no internal mesh lattice across cottage breach"));
    }
    const auto NextRoom=Home+FVector(0.,0.,81.);
    Impact(NextRoom,EP::RPG);
    Verify(!Map.Sees(NextRoom-Facing,NextRoom+Facing),TEXT("separate damage for a fresh section on the same facade"));
    ResetEncounter();
    Impact(Home,EP::RPG);
    Verify(!Map.Sees(Home-Facing,Home+Facing),TEXT("reset clears local wall damage"));
    ResetEncounter();
    const int Tree=Map.Cover.IndexOfByPredicate([](const auto& C)
        {return C.Surface==TEXT("TreeTrunk") && C.Foot.Size2D()<4000.;});
    Verify(Tree>=0,TEXT("reachable tree shelter"));
    if(Tree>=0)
    {
        const auto C=Map.Cover[Tree];
        A=C.Foot+FVector(0,0,105);B=A-C.Normal*200.;
        FHitResult TreeHit;
        Verify(!Map.Sees(A,B,&TreeHit) && TreeHit.GetComponent() &&
            TreeHit.GetComponent()->ComponentHasTag(TEXT("Combat.Trunk")),TEXT("trunk blocks rays"));
        UE_LOG(LogCombat,Display,TEXT("fracture_test trunk %s"),*TreeHit.ImpactPoint.ToString());
        const FVector P=TreeHit.ImpactPoint;
        Impact(P,EP::Frag);
        Verify(!Map.Sees(A,B),TEXT("grenade leaves trunk standing"));
        State.Units[0].Position.Slot=Tree;State.Units[0].Position.Hide=C.Foot;State.Units[0].bSheltered=true;
        Impact(P,EP::RPG);
        Verify(Map.Sees(A,B),TEXT("felled tree releases standing line of fire"));
        Verify(!State.Units[0].Position.Valid() && !State.Units[0].bSheltered,TEXT("release lost cover reservation"));
        ResetEncounter();Verify(!Map.Sees(A,B),TEXT("restored trunk"));
    }
    const FVector Front=Facade(Bays[0]),Delta(0,76,0);
    FHitResult Intact;
    Verify(!Map.Sees(Front+Delta,Front-Delta,&Intact),TEXT("intact hall blocks fire"));
    const auto FrontCheck=[&]()
    {
        return CheckRocketLane(State.Units[3],Intact.ImpactPoint,Intact.ImpactNormal);
    };
    Verify(Intact.GetComponent() && Intact.GetComponent()->ComponentHasTag(UCombatDestructionComponent::WallTag()) &&
        FrontCheck()!=ERocketCheck::WallGone,TEXT("the hall facade is a designatable wall"));
    Impact(Front,EP::Frag);
    Verify(!Map.Sees(Front+Delta,Front-Delta),TEXT("frag cannot cut hall"));
    Impact(Front,EP::RPG);
    FHitResult First;
    Verify(!Map.Sees(Front+Delta,Front-Delta,&First),TEXT("first hit leaves a solid recessed core on the hall"));
    Verify(First.GetComponent()!=Intact.GetComponent() && FrontCheck()!=ERocketCheck::WallGone,
        TEXT("a recessed procedural wall core retains the original surface designation"));
    Verify(First.ImpactPoint.Y< -1118. && First.ImpactPoint.Y> -1131.,TEXT("actual material removed at the surface"));
    Impact(Front,EP::RPG);
    Verify(!Map.Sees(Front+Delta,Front-Delta),TEXT("second hit keeps the hall closed"));
    Impact(Front,EP::RPG);
    Verify(Map.Sees(Front+Delta,Front-Delta),TEXT("third hit opens a local breach through both skins"));
    Verify(FrontCheck()==ERocketCheck::WallGone,TEXT("a through-hole removes only the breached target"));
    Verify(Destruction->LargestBrickCm>0. && Destruction->LargestBrickCm<=31.,TEXT("no metre-sized sheet when hall breaks"));
    const FVector Neighbour=Front+FVector(0,0,76);
    Verify(!Map.Sees(Neighbour+Delta,Neighbour-Delta),TEXT("wall above a local breach survives"));
    Verify(!Map.Sees(Facade(Bays[1])+Delta,Facade(Bays[1])-Delta),TEXT("adjacent bay still solid"));
    const FVector Centre=Map.ObjectiveCenter(0);
    Verify(Map.IsIndoor(Centre),TEXT("one breach does not collapse hall"));
    State.Units[0].Foot=State.Units[0].PreviousFoot=Centre;
    State.Units[1].Foot=State.Units[1].PreviousFoot=Centre+FVector(450,0,0);
    State.Units[1].Health=0;State.Units[1].bDead=false;
    for(int I=1;I<UE_ARRAY_COUNT(Bays) && Map.IsIndoor(Centre);++I)
        for(int J=0;J<3 && Map.IsIndoor(Centre);++J)Impact(Facade(Bays[I]),EP::RPG);
    Verify(!Map.IsIndoor(Centre),TEXT("support loss opens hall"));
    Verify(State.Units[0].Health==100 && !State.Units[1].bDead && State.Units[1].Health==0,TEXT("collapse preserves active and wounded"));
    Verify(Map.Sees(Centre+FVector(0,0,115),Centre+FVector(0,0,1500)),TEXT("upper floors and roof gone"));
    const FVector Exit=Map.Ground(FVector(300,-970,0));
    Verify(Map.CanPass(State.Units[0].Foot,Exit),TEXT("clear central escape"));
    Verify(Map.CanPass(State.Units[1].Foot,Map.Ground(FVector(750,-970,0))),TEXT("casualty escape"));
    Verify(!Map.Plan(State.Units[0].Foot,Exit,{},TOptional<FVector>(),0,false).IsEmpty(),TEXT("escape available to planner"));
    const int Rubble=Map.Cover.IndexOfByPredicate([&](const auto& C)
        {return C.Surface==TEXT("Rubble") && Map.Sheltered(C.Foot,C.Foot-C.Normal*6000.);});
    Verify(Rubble>=0,TEXT("usable rubble shelter"));
    if(Rubble>=0)
    {
        const auto Slot=Map.Cover[Rubble];
        A=Slot.Foot+FVector(0,0,95);
        FHitResult Face;
        if(!Map.Sees(A,A-Slot.Normal*210.,&Face))
        {
            Impact(Face.ImpactPoint,EP::RPG);
            Verify(Map.Sees(A,Face.ImpactPoint-Slot.Normal*4.),TEXT("rubble can be destroyed again"));
        }
        else Verify(false,TEXT("missing rubble collision"));
    }
    ResetEncounter();
    Verify(Map.Nodes.Num()==Nodes && Map.Cover.Num()==Slots && Map.IsIndoor(Centre) &&
        !Map.Sees(Front+Delta,Front-Delta),TEXT("reset restores hall and graph"));
    UE_LOG(LogCombat,Display,TEXT("fracture_test cases=%d failures=%d"),Count,Failures);
    return Failures==0;
}

// Offscreen visual regression only. Inject impacts through the ordinary blast
// path so replay, materials, fracture and post-impact navigation are exercised.
void ACombatBattleSimulation::FracturePreview()
{
    using namespace SnowfordDamageTest;
    auto Hit=[&](FVector P,EP Payload)
    {
        FCombatThrow T;
        T.Kind=Payload;T.Position=P;T.ImpactNormal=FVector(0,1,0);T.Owner=0;
        Detonate(T);
    };
    if(FractureScene==4 || FractureScene==5)
    {
        // Identical camera and wall, three independent impacts. This
        // inspection option removes only the cloud after each flash.
        if(State.SimFrame>=240 && (State.SimFrame-240)%360==0 && State.SimFrame<=960)
            Hit(FractureScene==4?Facade(Bays[0]):FVector(-5710.,1334.,157.),EP::RPG);
        if(State.SimFrame>=302 && (State.SimFrame-302)%360==0 &&
            FParse::Param(FCommandLine::Get(),TEXT("FractureReveal")))State.Blasts.Reset();
        return;
    }
    if(FractureScene==1)
    {
        const FVector Centre=RoutesRef().ObjectiveCenter(0);
        if(State.SimFrame==1)State.Units[0].Foot=State.Units[0].PreviousFoot=Centre;
        if(State.SimFrame>=240 && (State.SimFrame-240)%144==0 && RoutesRef().IsIndoor(Centre))
        {
            const int I=(State.SimFrame-240)/(144*3);
            if(I<UE_ARRAY_COUNT(Bays))Hit(Facade(Bays[I]),EP::RPG);
        }
        auto& F=State.Units[0];
        if(!RoutesRef().IsIndoor(Centre) && F.Foot.Y< -860. && State.SimFrame%4==0)
        {
            if(!F.HasRoute())AssignPath(F,FVector(300,-806,0),false);
            F.PreviousFoot=F.Foot;SetAction(F,ECombatAction::Move);
            Walk(F,1.f/30.f);
        }
    }
    else if(State.SimFrame==240)
    {
        if(FractureScene==2)
        {
            FVector A,B,P;
            if(FindWood(GetWorld(),RoutesRef(),A,B,P))Hit(P,EP::Frag);
        }
        if(FractureScene==3)
        {
            for(const auto& C:RoutesRef().Cover)
                if(C.Surface==TEXT("TreeTrunk") && C.Foot.Size2D()<4000.)
                {
                    FHitResult H;
                    const FVector A=C.Foot+FVector(0,0,105);
                    if(!RoutesRef().Sees(A,A-C.Normal*200.,&H))Hit(H.ImpactPoint,EP::RPG);
                    break;
                }
        }
    }
}
#endif
