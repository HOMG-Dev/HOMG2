#include "AI/TacticalMap.h"
#include "Combat/CombatTypes.h"
#include "Combat/CombatRouteProvider.h"

float FTacticalCell::Cost(float Time,float HalfLife) const
{
    const float Heat=Fire*FMath::Exp2(-FMath::Max(0.f,Time-HeatAt)/HalfLife);
    return FMath::Min(3.f,Danger)*FMath::Clamp(1.f-(Time-DangerAt)*.45f,0.f,1.f)+
        FMath::Min(4.f,Heat)+(Time<HazardUntil?12.f:0.f);
}

void FTacticalMap::Rebuild(const FCombatRouteProvider& Map)
{
    ++Revision;
    RoadLengths.Reset();
    NextUpdate=0;
    for(auto& Side:Fields)for(auto& Pair:Side)Pair.Value.Danger=0;
    CoverBuckets.Reset(); Entrances.Reset(); Sectors.Reset(); Posts.Reset();
    for(int I=0;I<Map.Nodes.Num();++I)
    {
        const auto& N=Map.Nodes[I];
        if(!N.bRoad && !N.Nearby.IsEmpty())Posts.FindOrAdd(Cell(N.Foot)).Add(I);
    }
    for(int I=0;I<Map.Cover.Num();++I)
        if(!Map.Cover[I].Surface.IsNone())CoverBuckets.FindOrAdd(Cell(Map.Cover[I].Foot)).Add(I);
    // Split interiors into mutually visible search positions. Crossings of the
    // indoor boundary are real graph edges, so a fresh breach is usable too.
    for(const auto& N:Map.Nodes)
    {
        if(N.Nearby.IsEmpty() || !Map.IsIndoor(N.Foot))continue;
        int32 Sector=Sectors.IndexOfByPredicate([&](FVector P){
            return FVector::DistSquared(P,N.Foot)<FMath::Square(850.) &&
                Map.Sees(P+FVector(0,0,128),N.Foot+FVector(0,0,128));});
        if(Sector<0)Sector=Sectors.Add(N.Foot);
        for(int J:N.Nearby)
        {
            const FVector P=Map.Nodes[J].Foot;
            if(Map.IsIndoor(P) || Entrances.ContainsByPredicate([&](const auto& E){
                return E.Sector==Sector && FVector::DistSquared(P,E.Outside)<FMath::Square(280.);}))continue;
            Entrances.Add({P,N.Foot,Sector});
        }
    }
}

void FTacticalMap::Locate(const FCombatWorldState& World)
{
    People.Reset();
    for(const auto& F:World.Units)if(F.Active())People.FindOrAdd(Cell(F.Foot)).Add(F.Id);
}

namespace
{
void GatherCells(const TMap<FIntPoint,TArray<int32>>& Index,FVector P,double Radius,TArray<int32>& Out)
{
    Out.Reset();
    const auto A=FTacticalMap::Cell(P-FVector(Radius)),B=FTacticalMap::Cell(P+FVector(Radius));
    for(int I=A.X;I<=B.X;++I)for(int J=A.Y;J<=B.Y;++J)
        if(const auto* List=Index.Find(FIntPoint(I,J)))Out.Append(*List);
}
}

int32 FTacticalMap::StandingNode(const FCombatRouteProvider& Graph,FVector Desired,bool Exact) const
{
    const int32 Closest=Graph.Nearest(Desired,false);
    if(!Graph.Nodes.IsValidIndex(Closest) || !Graph.Nodes[Closest].bRoad)return Closest;
    TArray<int32> Choices;
    GatherCells(Posts,Graph.Nodes[Closest].Foot,1350.,Choices);
    double Best=FMath::Square(1450.);
    int Result=INDEX_NONE;
    for(int I:Choices)
    {
        const auto& N=Graph.Nodes[I];
        const double Score=FVector::DistSquared2D(Desired,N.Foot)+(Exact || N.CoverMask?0.:FMath::Square(240.));
        if(Score<Best && Graph.CanPass(Graph.Nodes[Closest].Foot,N.Foot)){Best=Score;Result=I;}
    }
    return Result;
}

// Charge once at the near kerb and per metre of pavement. A road-spanning
// edge with dry endpoints must pay the same entry cost as a sampled one.
float FTacticalMap::CrossingCost(const FCombatRouteProvider& Graph,int A,int B) const
{
    const auto& From=Graph.Nodes[A];
    const auto& To=Graph.Nodes[B];
    const uint64 Key=(uint64(FMath::Min(A,B))<<32)|uint32(FMath::Max(A,B));
    const float* Known=RoadLengths.Find(Key);
    float Length=0;
    if(Known)Length=*Known;
    else
    {
        const double Distance=FVector::Dist2D(From.Foot,To.Foot);
        const int N=FMath::Max(1,FMath::CeilToInt(Distance/115.));
        double Segments=(int(From.bRoad)+int(To.bRoad))*.5;
        for(int J=1;J<N;++J)
            Segments+=Graph.Road(FMath::Lerp(From.Foot,To.Foot,double(J)/N))?1.:0.;
        Length=float(Distance*Segments/N);
        RoadLengths.Add(Key,Length);
    }
    return Length>0?Length*1.3f+(From.bRoad?0.f:520.f):0.f;
}

void FTacticalMap::NearbyPosts(FVector P,double Radius,TArray<int32>& Out) const
{
    GatherCells(Posts,P,Radius,Out);
}

void FTacticalMap::NearbyCover(FVector P,double Radius,TArray<int32>& Out) const
{
    GatherCells(CoverBuckets,P,Radius,Out);
}

void FTacticalMap::NearbyActors(FVector P,double Radius,TArray<int32>& Out) const
{
    GatherCells(People,P,Radius,Out);
}

void FTacticalMap::Stamp(int32 Team,FVector Where,float Time,float Force)
{
    auto& C=Fields[Team].FindOrAdd(Cell(Where));
    C.Fire=FMath::Min(6.f,C.Fire*FMath::Exp2(-(Time-C.HeatAt)/HalfLife)+Force);
    C.HeatAt=Time;
}

void FTacticalMap::Hazard(int32 Team,FVector Where,float Until)
{
    const auto Key=Cell(Where);
    for(int I=-1;I<=1;++I)for(int J=-1;J<=1;++J)
    {
        auto& C=Fields[Team].FindOrAdd(Key+FIntPoint(I,J));
        C.HazardUntil=FMath::Max(C.HazardUntil,Until);
    }
}

float FTacticalMap::Cost(int32 Team,FVector P,float Now) const
{
    if(const auto* C=Fields[Team].Find(Cell(P)))return C->Cost(Now,HalfLife);
    return 0;
}

float FTacticalMap::PathRisk(int32 Team,FVector A,FVector B,float Now) const
{
    const int N=FMath::Clamp(FMath::CeilToInt(FVector::Dist2D(A,B)/Size),1,40);
    float Sum=0,Peak=0;
    for(int I=1;I<=N;++I)
    {
        const float Value=Cost(Team,FMath::Lerp(A,B,double(I)/N),Now);
        Sum+=Value; Peak=FMath::Max(Peak,Value);
    }
    return .6f*Sum/N+.4f*Peak;
}

void FTacticalMap::Refresh(const FCombatWorldState& World,const FCombatRouteProvider& Map)
{
    if(World.Time<NextUpdate)return;
    NextUpdate=World.Time+.69f;
    for(int Side=0;Side<2;++Side)
    {
        TArray<FCombatContact> Reports;
        Reports.SetNum(World.TeamSize[1-Side]);
        for(const auto& Q:World.Squads)if(Q.Team==Side)
            for(const auto& C:Q.Contacts)
            {
                if(C.Enemy<0 || !C.bVisual || World.Time-C.Stamp>9.f)continue;
                auto& Newest=Reports[World.Units[C.Enemy].Number];
                if(C.Stamp>Newest.Stamp)Newest=C;
            }
        for(const auto& Q:World.Squads)if(Q.Team==Side)
            for(const auto& C:Q.VehicleContacts)
                if(C.bVisual && World.Time-C.Stamp<5.f)
                {
                    auto& CellRisk=Fields[Side].FindOrAdd(Cell(C.Last));
                    CellRisk.Fire=FMath::Max(CellRisk.Fire,1.5f);
                    CellRisk.HeatAt=World.Time;
                }
        auto& SideMap=Fields[Side];
        for(auto It=SideMap.CreateIterator();It;++It)
        {
            auto& V=It.Value();
            V.Danger=0;
            if(V.HazardUntil<World.Time && World.Time-V.HeatAt>HalfLife*6.f)It.RemoveCurrent();
        }
        // Work on the coarse grid, once per occupied threat cell. Short-range
        // paths use exact visibility in SafeLeg as their final safety check.
        TSet<FIntPoint> Sources;
        for(const auto& C:Reports)
        {
            if(C.Enemy<0 || Sources.Contains(Cell(C.Last)))continue;
            Sources.Add(Cell(C.Last));
            const float Confidence=1.f-(World.Time-C.Stamp)/10.f;
            const FVector Eye=C.Last+FVector(0,0,138);
            for(int I=-8;I<=8;++I)for(int J=-8;J<=8;++J)
            {
                const double Range=FMath::Sqrt(double(I*I+J*J));
                if(Range>8.1)continue;
                const FVector P=C.Last+FVector(I*Size,J*Size,0.);
                const auto End=P+FVector(0,0,126);
                if(!Map.Sees(Eye,End))continue;
                float Opacity=0;
                for(const auto& Cloud:World.Smoke)Opacity+=Cloud.Opacity(Eye,End,World.Time);
                auto& V=SideMap.FindOrAdd(Cell(P));
                V.Danger+=Confidence*float(1.65-Range*.17)*FMath::Clamp(1.f-Opacity,.08f,1.f);
                V.DangerAt=World.Time;
            }
        }
    }
}
