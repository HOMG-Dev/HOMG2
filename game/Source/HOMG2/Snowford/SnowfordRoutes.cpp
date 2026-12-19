#include "Snowford/SnowfordRoutes.h"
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
    // Maintain clearance for the body; the feet can cross a doorstep.
    return !World->SweepTestByChannel(A+Up(99.),B+Up(99.),FQuat::Identity,
        ECC_Visibility,FCollisionShape::MakeCapsule(32.f,66.f),Geometry);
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
    FHitResult Hit;
    if (Sees(Pos+Up(29.),Pos-Up(40.),&Hit)) return false;
    const auto* Mesh=MeshOf(Hit);
    if (!Mesh) return false;
    const FString Name=Mesh->GetName();
    return Name==TEXT("SM_County") || Name.StartsWith(TEXT("SM_Lane_"));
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

void FSnowfordRoutes::SurveyCover()
{
    Cover.Reset();
    TSet<FIntPoint> Occupied;
    for (const auto& N:Nodes)
    {
        if (N.Nearby.IsEmpty())continue;
        const FVector Start=N.Foot+Up(95.);
        for (int I=0;I<12;++I)
        {
            FHitResult Hit;
            if(Sees(Start,Start+FRotator(0,30.*I,0).Vector()*525.,&Hit))continue;
            const UStaticMesh* Surface=MeshOf(Hit);
            if(!Surface || FMath::Abs(Hit.ImpactNormal.Z)>.64)continue;
            FVector Normal=Hit.ImpactNormal.GetSafeNormal2D();
            if (Normal.Dot(Start-Hit.ImpactPoint)<0.) Normal*=-1.;
            const FVector P=Ground(Hit.ImpactPoint+Normal*89.);
            const FIntPoint Key(FMath::RoundToInt(P.X/62.),FMath::RoundToInt(P.Y/62.));
            if(Occupied.Contains(Key) || P.Z>49. || P.Z< -65. || !CanPass(N.Foot,P) || Road(P))continue;
            // Exclude poles, foliage, handrails and waist-high benches.
            if(!Sheltered(P,P-Normal*6000.))continue;
            Occupied.Add(Key);
            Cover.Add({P,Normal,Surface->GetFName()});
        }
    }
    if(FParse::Param(FCommandLine::Get(),TEXT("CombatSurvey")))
        for(const auto& C:Cover)
            UE_LOG(LogTemp,Display,TEXT("[Snowford] cover %.2f %.2f %.2f %.2f %s"),
                C.Foot.X*.01,C.Foot.Y*.01,C.Normal.X,C.Normal.Y,*C.Surface.ToString());
}

void FSnowfordRoutes::Build(UWorld* Map)
{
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
    UE_LOG(LogTemp,Display,TEXT("[Snowford] %d reachable positions, %d links, %d cover samples, %.0f ms"),
        Open.Num(),Links,Cover.Num(),1000*(FPlatformTime::Seconds()-Begin));
}

int32 FSnowfordRoutes::Nearest(FVector P,bool CheckPath) const
{
    double Best=TNumericLimits<double>::Max();
    int32 Result=INDEX_NONE;
    for(int32 I=0;I<Nodes.Num();++I)
    {
        if(Nodes[I].Nearby.IsEmpty()) continue;
        const double D=FVector::DistSquared2D(P,Nodes[I].Foot);
        if (D>=Best || (CheckPath && D>1. && !CanPass(P,Nodes[I].Foot))) continue;
        Best=D; Result=I;
    }
    return Result;
}

TArray<FVector> FSnowfordRoutes::Plan(FVector Start,FVector Destination,
    const TArray<FVector>& Friends,TOptional<FVector> Threat,int Lane,bool Cautious) const
{
    const int32 A=Nearest(Start), B=Nearest(Destination);
    if (A==INDEX_NONE || B==INDEX_NONE) return {};
    TArray<int32> Parent;
    TArray<float> Cost;
    TArray<FStep> Open;
    TBitArray<> Visited(false,Nodes.Num());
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
            float Weight=1;
            if (Threat.IsSet()&&!Guarded(J,Threat.GetValue())) Weight+=Cautious?.62f:.22f;
            if (Nodes[J].bRoad) Weight+=Cautious?2.25f:1.1f;
            if (Lane==0 && P.Y>400.)Weight+=.46f;
            if (Lane==1 && P.Y<-325.)Weight+=.53f;
            if (Lane!=0 && Hall(P)) Weight+=.78f;
            for(const FVector& Friend : Friends)
                if(FVector::DistSquared2D(P,Friend)<515.*515.)Weight+=Cautious?1.4f:.70f;
            const float G=Cost[I]+FVector::Dist(Nodes[I].Foot,P)*Weight;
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
    if (CanPass(Nodes[B].Foot,Destination))Raw.Add(Destination);
    TArray<FVector> Out;
    FVector Last=Start;
    for(int I=0;I<Raw.Num();)
    {
        int K=FMath::Min(I+(Cautious?2:4),Raw.Num()-1);
        while(K>I && (FVector::DistSquared2D(Last,Raw[K])>1520.*1520. || !CanPass(Last,Raw[K])
            || (Cautious && Road((Last+Raw[K])*.5))))--K;
        if(FVector::DistSquared2D(Last,Raw[K])>3.*3.)
        {
            Out.Add(Raw[K]);
            Last=Raw[K];
        }
        I=K+1;
    }
    return Out;
}
