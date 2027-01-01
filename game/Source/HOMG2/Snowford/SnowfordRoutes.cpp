#include "Snowford/SnowfordRoutes.h"
#include "Combat/CombatGround.h"
#include "Combat/CombatDestruction.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Algo/Reverse.h"
#include "CollisionShape.h"

namespace
{
FVector Up(double N) {return FVector(0,0,N);}
struct FStep
{
    int32 Index;
    float Cost;
    bool operator<(const FStep& Other) const {return Cost<Other.Cost;}
};
}

FVector FSnowfordRoutes::Ground(FVector P) const
{
    FHitResult Hit;
    P.Z=0;
    if (World->LineTraceSingleByChannel(Hit,P+Up(70),P-Up(240),ECC_Visibility,Geometry))
        P.Z=Hit.ImpactPoint.Z;
    return P;
}

bool FSnowfordRoutes::CanPass(FVector A,FVector B) const
{
    // The foot is sampled on the deformed surface for each walking step.
    // A straight capsule chord can cut through the lip of a depression even
    // though both slopes are walkable. Ignore only those floor triangles,
    // then repeat the sweep so any wall, vehicle or fence still blocks it.
    const FVector From=A+Up(99.),To=B+Up(99.);
    const auto Shape=FCollisionShape::MakeCapsule(32.f,66.f);
    if(!World->SweepTestByChannel(From,To,FQuat::Identity,ECC_Visibility,Shape,Geometry))return true;
    FCollisionQueryParams Check=Geometry;
    for(int I=0;I<12;++I)
    {
        FHitResult Block;
        if(!World->SweepSingleByChannel(Block,From,To,FQuat::Identity,ECC_Visibility,Shape,Check))return true;
        auto* Surface=Block.GetComponent();
        if(!Surface || (!Surface->ComponentHasTag(UCombatGroundComponent::SurfaceTag()) &&
                        !Surface->ComponentHasTag(TEXT("Combat.Log"))))return false;
        Check.AddIgnoredComponent(Surface);
    }
    return false;
}

bool FSnowfordRoutes::Sees(FVector A,FVector B,FHitResult* Impact) const
{
    if (Impact) return !World->LineTraceSingleByChannel(*Impact,A,B,ECC_Visibility,Geometry);
    return !World->LineTraceTestByChannel(A,B,ECC_Visibility,Geometry);
}

int32 FSnowfordRoutes::Octant(FVector Toward)
{
    return FMath::RoundToInt(FMath::Atan2(Toward.Y,Toward.X)*4./PI)&7;
}

bool FSnowfordRoutes::Guarded(int32 N,FVector Threat) const
{
    return (Nodes[N].CoverMask&(1<<Octant(Threat-Nodes[N].Foot)))!=0;
}

namespace
{
const UStaticMesh* MeshOf(const FHitResult& Hit)
{
    const auto* Component=Cast<UStaticMeshComponent>(Hit.GetComponent());
    return Component? Component->GetStaticMesh() : nullptr;
}
}

bool FSnowfordRoutes::Road(FVector Pos) const
{
    // A snow drift, ground decal with collision, or a dirt track can sit
    // above the lane. Keep the classification of the carriageway beneath.
    FHitResult Hit;
    auto Pavement=[&]()
    {
        if(Hit.GetComponent() && Hit.GetComponent()->ComponentHasTag(UCombatGroundComponent::PavedTag()))return true;
        const auto* Mesh=MeshOf(Hit);
        if(!Mesh)return false;
        const FString Name=Mesh->GetName();
        return Name==TEXT("SM_County") || Name==TEXT("SM_CountyDeck") || Name.StartsWith(TEXT("SM_Lane_")) ||
            Name.StartsWith(TEXT("SM_Track_")) || Name.StartsWith(TEXT("SM_Access"));
    };
    if(Sees(Pos+Up(29.),Pos-Up(55.),&Hit))return false;
    if(Pavement())return true;
    if(const auto* Mesh=MeshOf(Hit);Mesh && Mesh->GetName().StartsWith(TEXT("SM_Valley_")))return false;
    auto Layers=Geometry;
    for(int I=0;I<3 && Hit.GetComponent();++I)
    {
        Layers.AddIgnoredComponent(Hit.GetComponent());
        if(!World->LineTraceSingleByChannel(Hit,Pos+Up(29.),Pos-Up(55.),ECC_Visibility,Layers))break;
        if(Pavement())return true;
    }
    return false;
}

bool FSnowfordRoutes::Sheltered(FVector Pos,FVector Threat) const
{
    // Short rays toward the actual enemy. A distant building, a lamp post and a
    // gap between pickets must not count as full local protection.
    const FVector Toward=(Threat-Pos).GetSafeNormal2D();
    const FVector Side(-Toward.Y*19.,Toward.X*19.,0);
    const FVector Eye=Threat+Up(147.);
    const double Fraction=FMath::Min(1.,225./FMath::Max(1.,FVector::Dist2D(Threat,Pos)));
    auto Blocked=[&](FVector Start)
    {
        return !Sees(Start,FMath::Lerp(Start,Eye,Fraction));
    };
    return Blocked(Pos+Up(109.)) && Blocked(Pos+Up(85.)+Side) && Blocked(Pos+Up(85.)-Side);
}

bool FSnowfordRoutes::FireStep(int32 Slot,FVector Threat,FVector& Exposed) const
{
    if(!Cover.IsValidIndex(Slot) || Cover[Slot].Surface.IsNone())return false;
    const auto& Anchor=Cover[Slot];
    const FVector Aim=Threat+Up(146.);
    const FVector Side(-Anchor.Normal.Y,Anchor.Normal.X,0.);
    auto Clear=[&](FVector P)
    {
        const FVector A=P+Up(145.);
        if (!Sees(A,Aim))return false;
        const FVector Toward=(Aim-A).GetSafeNormal();
        const FVector Across(-Toward.Y*15.,Toward.X*15.,0.);
        // Clearance on both sides of the muzzle over the first two metres.
        return Sees(A+Across,A+Across+Toward*200.) && Sees(A-Across,A-Across+Toward*200.);
    };
    Exposed=Anchor.Foot;
    if(Clear(Exposed)) return true; // Pop up behind a low wall or bonnet.
    for (double Dist : {80.,122.,168.,212.})
    {
        for (double S : {-1.,1.})
        {
            const FVector P=Ground(Anchor.Foot+Side*(S*Dist));
            if (FMath::Abs(P.Z-Anchor.Foot.Z)>38. || !CanPass(Anchor.Foot,P)
                || !Clear(P) || Road(P)) continue;
            Exposed=P;
            return true;
        }
    }
    return false;
}

void FSnowfordRoutes::SurveyCover(FBox Region)
{
    TSet<FIntPoint> Occupied;
    auto Cell=[](FVector P){return FIntPoint(FMath::RoundToInt(P.X/62.),FMath::RoundToInt(P.Y/62.));};
    if(!Region.IsValid)Cover.Reset();
    else for(auto& Slot:Cover)
    {
        if(Slot.Surface.IsNone())continue;
        if(Region.IsInsideOrOnXY(Slot.Foot))
        {
            // Preserve valid reservations even when a nearby panel was lost.
            const FVector P=Ground(Slot.Foot);
            if(FMath::Abs(P.Z-Slot.Foot.Z)>45. || !Sheltered(P,P-Slot.Normal*6000.) ||
                !CanPass(P,P+FVector(.1,0,0)))
            {
                Slot.Surface=NAME_None;
                continue;
            }
            Slot.Foot=P;
        }
        Occupied.Add(Cell(Slot.Foot));
    }
    const auto Query=Region.ExpandBy(630.);
    for (const auto& N:Nodes)
    {
        if (N.Nearby.IsEmpty() || (Region.IsValid && !Query.IsInsideOrOnXY(N.Foot)))continue;
        const FVector Start=N.Foot+Up(95.);
        for (int I=0;I<12;++I)
        {
            FHitResult Hit;
            if(Sees(Start,Start+FRotator(0,30.*I,0).Vector()*525.,&Hit))continue;
            const UStaticMesh* Surface=MeshOf(Hit);
            const auto* Component=Hit.GetComponent();
            if(!Component || FMath::Abs(Hit.ImpactNormal.Z)>.64)continue;
            FName Name;
            if(Component->ComponentHasTag(TEXT("Combat.Trunk")))Name=TEXT("TreeTrunk");
            else if(Component->ComponentHasTag(TEXT("Combat.Rubble")))Name=TEXT("Rubble");
            else if(Component->ComponentHasTag(TEXT("Combat.Breach")))Name=TEXT("BreachedWall");
            else if(Surface)Name=Surface->GetFName();
            else continue;
            FVector Normal=Hit.ImpactNormal.GetSafeNormal2D();
            if (Normal.Dot(Start-Hit.ImpactPoint)<0.) Normal*=-1.;
            const FVector P=Ground(Hit.ImpactPoint+Normal*89.);
            if(Region.IsValid && !Region.IsInsideOrOnXY(P))continue;
            const FIntPoint Key=Cell(P);
            if(Occupied.Contains(Key) || P.Z>49. || P.Z< -65. || !CanPass(N.Foot,P) || Road(P))continue;
            // Exclude poles, foliage, handrails and waist-high benches.
            if(!Sheltered(P,P-Normal*6000.))continue;
            Occupied.Add(Key);
            auto& Slot=Cover.Add_GetRef({P,Normal,Name});
            const auto Across=FVector(-Normal.Y,Normal.X,0.)*84.;
            const FVector Beyond=P-Normal*184., Eye=Up(143.);
            if(Sees(P+Eye,Beyond+Eye))
            {
                Slot.Kind=Sees(P+Up(211.),Beyond+Up(211.))?FCombatCover::EKind::Low:FCombatCover::EKind::Window;
                Slot.Height=Sees(P+Up(122.),Beyond+Up(122.))?116.f:136.f;
            }
            else if(Sees(P+Eye+Across,Beyond+Eye+Across) || Sees(P+Eye-Across,Beyond+Eye-Across))
                Slot.Kind=FCombatCover::EKind::Corner;
        }
    }
    // Thin trunks are easy to miss with a 30-degree survey fan. Probe radially
    // and keep only positions that really stop the local three-ray cover test.
    for(TActorIterator<AActor> It(World);It;++It)
    {
        TInlineComponentArray<UInstancedStaticMeshComponent*> Layers(*It);
        for(const auto* Batch:Layers)
        {
            if(!Batch->ComponentHasTag(TEXT("Combat.Trunk")))continue;
            for(int I=0;I<Batch->GetInstanceCount();++I)
            {
                FTransform Pose;
                if(!Batch->GetInstanceTransform(I,Pose,true))continue;
                const auto Root=Pose.GetLocation()-Pose.GetRotation().GetAxisZ()*(Pose.GetScale3D().Z*50.);
                if(FMath::Abs(Root.X)>16900. || FMath::Abs(Root.Y)>7600. || Root.Z< -300. ||
                    (Region.IsValid && !Query.IsInsideOrOnXY(Root)))continue;
                for(int D=0;D<12;++D)
                {
                    const FVector Normal=FRotator(0.,30.*D,0.).Vector();
                    const FVector P=Ground(Root+Normal*(Pose.GetScale3D().X*50.+69.));
                    if((Region.IsValid && !Region.IsInsideOrOnXY(P)) || Occupied.Contains(Cell(P)) ||
                        !Sheltered(P,Root-Normal*6000.) || Road(P))continue;
                    // Never run the unrestricted nearest-node fallback for an
                    // isolated trunk across a fenced or inaccessible lot.
                    if(!Nodes.ContainsByPredicate([&](const auto& Node)
                        {return !Node.Nearby.IsEmpty() && FVector::DistSquared2D(P,Node.Foot)<620.*620. &&
                            CanPass(P,Node.Foot);}))continue;
                    Occupied.Add(Cell(P));
                    Cover.Add({P,Normal,TEXT("TreeTrunk")});
                }
            }
        }
    }
    if(!Region.IsValid && FParse::Param(FCommandLine::Get(),TEXT("CombatSurvey")))
        for(const auto& C:Cover)
            UE_LOG(LogTemp,Display,TEXT("[Snowford] cover %.2f %.2f %.2f %.2f %s"),
                C.Foot.X*.01,C.Foot.Y*.01,C.Normal.X,C.Normal.Y,*C.Surface.ToString());
}

void FSnowfordRoutes::Build(UWorld* Map)
{
    DriveEdges.Reset();
    World=Map;
    Geometry=FCollisionQueryParams(SCENE_QUERY_STAT(SnowfordStreet),true);
    const double Begin=FPlatformTime::Seconds();
    for (TActorIterator<AActor> It(Map); It; ++It)
    {
        auto* ISM=Cast<UInstancedStaticMeshComponent>(It->GetRootComponent());
        if (ISM && ISM->GetStaticMesh() && ISM->GetStaticMesh()->GetName().StartsWith(TEXT("SM_Fence")))
        {
            ISM->SetCollisionProfileName(TEXT("BlockAll"));
            ISM->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        }
    }
    Nodes.Reset();
    auto Add=[this](double X,double Y)
    {
        FVector P=Ground(FVector(X*100.,Y*100.,0.));
        if (P.Z < -65. || P.Z > 49.)return;
        if (!CanPass(P,P+FVector(.1,0.,0.)))return;
        // Outdoor points plus public building. Residential rooms are not a through road.
        for (const auto& N : Nodes)
            if (FVector::DistSquared2D(P,N.Foot)<65.*65.)return;
        Nodes.Emplace(P);
    };
    // Portals, room centres and both shoulders of the main street. Every edge is still tested.
    for (double Y : {-7.4,-9.1,-10.4,-11.9,-13.7,-15.4,-17.8}) Add(3.,Y);
    for (int S : {-1,1})
    {
        for (double U : {2.5,4.6,6.122,8.,10.,11.65,13.8,15.3})
            Add(3.+S*U,-18.);
        for (double U : {6.122,11.65})
            for (double V : {-2.4,-.73,.73,2.4})Add(3.+S*U,-18.+V);
        for (double X : {2.55,5.3,8.3,12.3,15.8,17.7,21.5})
            for (double Y : {-9.4,-5.28,7.8,12.8,18.58,22.8,26.4})Add(1.6+S*X,Y);
    }
    for (int I=-36;I<=36;++I)
        for (double Y : {-5.3,-2.12,2.12,5.3}) Add(3.51*I,Y);
    FRandomStream Random(74129);
    for(int I=0; I<2250; ++I)
    {
        const double X=Random.FRandRange(-163,161);
        const double Y=Random.FRandRange(-66,73);
        Add(X,Y);
    }
    for(int I=0; I<421; ++I)
    {
        const double X=Random.FRandRange(-37,41);
        const double Y=Random.FRandRange(-31,32);
        Add(X,Y);
    }
    int Links=0;
    for (int32 I=0; I<Nodes.Num(); ++I)
    {
        auto& A=Nodes[I];
        A.bRoad=Road(A.Foot);
        for (int D=0;D<8;++D)
        {
            const FVector Base=A.Foot+Up(83.);
            if (!Sees(Base,Base+FRotator(0,D*45,0).Vector()*245.))A.CoverMask|=1<<D;
        }
        for (int32 J=0;J<I;++J)
        {
            auto& B=Nodes[J];
            double Limit=(FMath::Abs(A.Foot.X)<3850 && FMath::Abs(B.Foot.X)<3850)?720.:1270.;
            if(FVector::DistSquared2D(A.Foot,B.Foot)>Limit*Limit || !CanPass(A.Foot,B.Foot))continue;
            A.Nearby.Add(J);
            B.Nearby.Add(I);
            Links++;
        }
    }
    // Remove islands in closed houses so they cannot be chosen for cover or spawning.
    const int32 Root=Nearest(FVector(0.,0.,0.),false);
    if (Root==INDEX_NONE) return;
    TSet<int32> Open;
    TArray<int32> Queue;
    Queue.Add(Root);
    Open.Add(Root);
    for(int32 Q=0;Q<Queue.Num();++Q)
        for(int32 Other: Nodes[Queue[Q]].Nearby)
            if(!Open.Contains(Other)){Open.Add(Other);Queue.Add(Other);}
    for(int32 I=0;I<Nodes.Num();++I)
        if (!Open.Contains(I)) Nodes[I].Nearby.Reset();
    SurveyCover();
    InitialNodes=Nodes;InitialCover=Cover;
    UE_LOG(LogTemp,Display,TEXT("[Snowford] %d reachable positions, %d links, %d cover samples, %.0f ms"),
        Open.Num(),Links,Cover.Num(),1000*(FPlatformTime::Seconds()-Begin));
}

int32 FSnowfordRoutes::Nearest(FVector P,bool CheckPath) const
{
    // Find nearby candidates before sweeping the capsule. Looking for a
    // shelter from inside a crater used to sweep toward distant nodes first,
    // repeatedly hitting the lip on paths that could never be the nearest.
    struct FCandidate { double Distance; int32 Id; };
    TArray<FCandidate,TInlineAllocator<64>> Nearby;
    constexpr double Local=800.*800.;
    double Best=TNumericLimits<double>::Max();
    int32 Result=INDEX_NONE;
    for(int32 I=0;I<Nodes.Num();++I)
    {
        if(Nodes[I].Nearby.IsEmpty())continue;
        const double D=FVector::DistSquared2D(P,Nodes[I].Foot);
        if(D<Best){ Best=D;Result=I; }
        if(CheckPath && D<=Local)Nearby.Add({D,I});
    }
    if(!CheckPath || Result==INDEX_NONE || Best<=1. || CanPass(P,Nodes[Result].Foot))return Result;
    Nearby.Sort([](const FCandidate& A,const FCandidate& B)
    {
        return A.Distance==B.Distance?A.Id<B.Id:A.Distance<B.Distance;
    });
    for(const auto& N:Nearby)
        if(N.Id!=Result && CanPass(P,Nodes[N.Id].Foot))return N.Id;
    // Keep the original unrestricted fallback for sparse or enclosed areas.
    Best=TNumericLimits<double>::Max();
    Result=INDEX_NONE;
    for(int32 I=0;I<Nodes.Num();++I)
    {
        if(Nodes[I].Nearby.IsEmpty())continue;
        const double D=FVector::DistSquared2D(P,Nodes[I].Foot);
        if(D<=Local || D>=Best || !CanPass(P,Nodes[I].Foot))continue;
        Best=D;Result=I;
    }
    return Result;
}

TArray<FVector> FSnowfordRoutes::Plan(FVector Start,FVector Destination,
    const TArray<FVector>& Friends,TOptional<FVector> Threat,int Lane,bool Cautious) const
{
    return TacticalPath(Start,Destination,Friends,Threat,Lane,Cautious,{});
}

TArray<FVector> FSnowfordRoutes::TacticalPath(FVector Start,FVector Destination,
    const TArray<FVector>& Friends,TOptional<FVector> Threat,int Lane,bool Cautious,const FRouteRisk& Risk) const
{
    auto Fits=[&](FVector From,FVector To){return Risk.bVehicle?CanDrive(From,To):CanPass(From,To);};
    auto Endpoint=[&](FVector Point)
    {
        if(!Risk.bVehicle)return Nearest(Point);
        // A pedestrian node just beyond a narrow gap cannot anchor a vehicle route.
        int Best=INDEX_NONE;
        double Score=FMath::Square(1250.);
        for(int I=0;I<Nodes.Num();++I)
        {
            const auto& N=Nodes[I];
            const double D=FVector::DistSquared2D(Point,N.Foot);
            if(D>=Score || N.Nearby.IsEmpty() || !CanDrive(Point,N.Foot))continue;
            Best=I;Score=D;
        }
        return Best;
    };
    const int32 A=Endpoint(Start), B=Endpoint(Destination);
    if (A==INDEX_NONE || B==INDEX_NONE) return {};
    TArray<int32> Parent;
    TArray<float> Cost;
    TArray<FStep> Open;
    TBitArray<> Visited(false,Nodes.Num());
    // A nearby hedge mask alone cannot tell whether a building shields this
    // street. Check each candidate at most once for this threat and this path.
    TArray<int8> Exposed;
    if(Cautious && Threat.IsSet())Exposed.Init(-1,Nodes.Num());
    Cost.Init(TNumericLimits<float>::Max(),Nodes.Num());
    Parent.Init(-1,Nodes.Num());
    Open.HeapPush(FStep{A,0});
    Cost[A]=0;
    while (!Open.IsEmpty())
    {
        FStep Top;
        Open.HeapPop(Top,EAllowShrinking::No);
        int I=Top.Index;
        if(Visited[I])continue;
        if(I==B)break;
        Visited[I]=true;
        for(int J: Nodes[I].Nearby)
        {
            if (Visited[J])continue;
            const auto& P=Nodes[J].Foot;
            if(Risk.bVehicle)
            {
                const uint64 Key=(uint64(FMath::Min(I,J))<<32)|uint32(FMath::Max(I,J));
                const bool* Cached=DriveEdges.Find(Key);
                const bool Clear=Cached?*Cached:DriveEdges.Add(Key,CanDrive(Nodes[I].Foot,P));
                if(!Clear)continue;
            }
            float Weight=1.f+Risk.Cost(Nodes[I].Foot,P)*(Cautious?1.6f:.75f);
            if (Threat.IsSet()&&!Guarded(J,Threat.GetValue())) Weight+=Cautious?.62f:.22f;
            if(!Exposed.IsEmpty())
            {
                if(Exposed[J]<0)Exposed[J]=Sees(P+Up(132.),*Threat+Up(145.))?1:0;
                if(Exposed[J])Weight+=FVector::DistSquared2D(P,*Threat)<FMath::Square(2300.)?8.f:1.1f;
            }
            if(Risk.bVehicle)
            {
                if(!Nodes[J].bRoad)Weight+=.65f;
            }
            else if(Nodes[J].bRoad)Weight+=Cautious?2.25f:1.1f;
            if (Lane==0 && P.Y>400.)Weight+=.46f;
            if (Lane==1 && P.Y<-325.)Weight+=.53f;
            if (Lane==1 && Hall(P)) Weight+=.78f;
            // Prefer local shelter on any pedestrian route. The shared
            // controller checks continuous exposure before departure.
            if(Cautious && !Risk.bVehicle && !Nodes[J].CoverMask)Weight+=.41f;
            for(const FVector& Friend : Friends)
                if(FVector::DistSquared2D(P,Friend)<515.*515.)Weight+=Cautious?1.4f:.70f;
            const float Crossing=!Risk.bVehicle && Risk.Map?Risk.Map->CrossingCost(*this,I,J):0.f;
            const float G=Cost[I]+FVector::Dist(Nodes[I].Foot,P)*Weight+Crossing;
            if(G<Cost[J])
            {
                Parent[J]=I;
                Cost[J]=G;
                Open.HeapPush(FStep{J,G+float(FVector::Dist(P,Nodes[B].Foot))});
            }
        }
    }
    if (A!=B && Parent[B]==INDEX_NONE)return {};
    TArray<FVector> Raw;
    for(int I=B;I>=0;I=Parent[I])Raw.Add(Nodes[I].Foot);
    Algo::Reverse(Raw);
    if (Fits(Nodes[B].Foot,Destination))Raw.Add(Destination);
    TArray<FVector> Out;
    FVector Last=Start;
    for(int I=0;I<Raw.Num();)
    {
        int K=FMath::Min(I+(Cautious?2:4),Raw.Num()-1);
        while(K>I && (FVector::DistSquared2D(Last,Raw[K])>1520.*1520. || !Fits(Last,Raw[K])
            || (!Risk.bVehicle && Risk.Map && CrossesRoad(Last,Raw[K],105.))
            || (Cautious && ((!Risk.bVehicle && Road((Last+Raw[K])*.5)) || Risk.Cost(Last,Raw[K])>1.45f))
            || (!Exposed.IsEmpty() && FVector::DistSquared2D(Last,*Threat)<FMath::Square(7800.) &&
                 Sees((Last+Raw[K])*.5+Up(132.),*Threat+Up(145.)))))--K;
        if(FVector::DistSquared2D(Last,Raw[K])>3.*3.)
        {
            Out.Add(Raw[K]);
            Last=Raw[K];
        }
        I=K+1;
    }
    return Out;
}

void FSnowfordRoutes::RestoreGeometry()
{
    DriveEdges.Reset();
    Nodes=InitialNodes;
    Cover=InitialCover;
    bHallDown=false;
}

void FSnowfordRoutes::RefreshGeometry(const FCombatGeometryChange& Change)
{
    DriveEdges.Reset();
    const auto Dirty=Change.Bounds.ExpandBy(62.);
    if(!Dirty.IntersectXY(FBox(FVector(-17800,-8150,-1000),FVector(17800,8450,2000))))return;
    const double Start=FPlatformTime::Seconds();
    for(const auto& Box:Change.Collapsed)
        if(Box.IsInsideOrOnXY(ObjectiveCenter(0)))bHallDown=true;

    const int Old=Nodes.Num();
    for(FVector P:Change.Access)
    {
        P=Ground(P);
        if(P.Z>60. || P.Z< -140. || !CanPass(P,P+FVector(.1,0,0)))continue;
        if(!Nodes.ContainsByPredicate([&](const auto& Node){return FVector::DistSquared2D(P,Node.Foot)<55.*55.;}))
            Nodes.Emplace(P);
    }
    // Recheck only edges crossing the edit, including edges with both endpoints
    // outside it. New doorways must create links as well as remove blocked ones.
    const auto Near=Dirty.ExpandBy(1280.);
    TArray<int32> Local;
    for(int I=0;I<Nodes.Num();++I)
    {
        auto& A=Nodes[I];
        if(!Near.IsInsideOrOnXY(A.Foot))continue;
        Local.Add(I);
        if(I<Old && !Dirty.ExpandBy(275.).IsInsideOrOnXY(A.Foot))continue;
        A.Foot=Ground(A.Foot);A.bRoad=Road(A.Foot);A.CoverMask=0;
        for(int D=0;D<8;++D)
        {
            const FVector Base=A.Foot+Up(83.);
            if(!Sees(Base,Base+FRotator(0,D*45,0).Vector()*245.))A.CoverMask|=1<<D;
        }
    }
    const auto Edit=FBox(FVector(Dirty.Min.X,Dirty.Min.Y,-5000.),FVector(Dirty.Max.X,Dirty.Max.Y,5000.));
    for(int I:Local)
    {
        auto& A=Nodes[I];
        for(int J:Local)
        {
            if(J>=I)break;
            auto& B=Nodes[J];
            const double Limit=(FMath::Abs(A.Foot.X)<3850 && FMath::Abs(B.Foot.X)<3850)?720.:1270.;
            if(FVector::DistSquared2D(A.Foot,B.Foot)>Limit*Limit)continue;
            if(I<Old && !FMath::LineBoxIntersection(Edit,A.Foot,B.Foot,B.Foot-A.Foot))continue;
            if(CanPass(A.Foot,B.Foot)){A.Nearby.AddUnique(J);B.Nearby.AddUnique(I);}
            else {A.Nearby.Remove(J);B.Nearby.Remove(I);}
        }
    }
    // Reject newly isolated pockets just as the initial survey does.
    const int Root=Nearest(FVector::ZeroVector,false);
    if(Root!=INDEX_NONE)
    {
        TBitArray<> Open(false,Nodes.Num());
        TArray<int32> Queue;
        Queue.Add(Root);Open[Root]=true;
        for(int I=0;I<Queue.Num();++I)
            for(int J:Nodes[Queue[I]].Nearby)if(!Open[J]){Queue.Add(J);Open[J]=true;}
        for(int I=0;I<Nodes.Num();++I)if(!Open[I])Nodes[I].Nearby.Reset();
    }
    SurveyCover(Dirty.ExpandBy(260.));
    if(FParse::Param(FCommandLine::Get(),TEXT("CombatTrace")))
        UE_LOG(LogTemp,Display,TEXT("fracture survey nodes=%d cover=%d ms=%.2f"),Local.Num(),Cover.Num(),
            (FPlatformTime::Seconds()-Start)*1000.);
}
