#include "Combat/CombatBattle.h"

// A search assignment is a reachable part of the map to check. It never
// identifies an enemy and cannot authorise a shot or override player orders.
void ACombatBattleSimulation::CoordinateSearch(int32 Side)
{
    const auto& Map=RoutesRef();
    const auto& Q=State.Squads[Side];
    if(Q.bWithdrawing || Map.Nodes.IsEmpty())return;
    const FVector Centre=(State.Zones[0].Center+State.Zones[1].Center)*.5;
    const FVector Forward=(Map.SpawnPoint(1-Side,0)-Map.SpawnPoint(Side,0)).GetSafeNormal2D();
    const FVector Right(-Forward.Y,Forward.X,0.);
    for(auto& F:State.Units)
    {
        if(F.Team!=Side || !F.Active() || F.Order.Active() || Q.Helper==F.Id || F.Throwing() ||
           F.Exposing() || F.Action==ECombatAction::Retract || F.Pressure.Pinned(State.Time))continue;
        const bool Started=F.SearchIndex>0;
        const bool Reached=Started && FVector::Dist2D(F.Foot,F.SearchPoint)<170.;
        if(Reached && F.LastSurvey<0)F.LastSurvey=State.Time;
        if(Started && State.Time<F.SearchUntil && (!Reached || State.Time-F.LastSurvey<2.4f))continue;

        const FCombatContact* Last=nullptr;
        double Best=1.e30;
        for(const auto& C:Q.Contacts)
        {
            if(C.Enemy<0 || State.Time-C.Stamp>32.f)continue;
            const double Cost=FVector::Dist2D(F.Foot,C.Last)+(State.Time-C.Stamp)*550.;
            if(Cost<Best){Last=&C;Best=Cost;}
        }
        const double Lane=F.Lane==0?-1.:1.;
        FVector Goal;
        if(Last)
        {
            // Check the near side of the last report from separated directions.
            // A blocked view is handled by the same collision graph as movement.
            const FVector Toward=(Last->Last-F.Foot).GetSafeNormal2D();
            const FVector Across(-Toward.Y,Toward.X,0.);
            const double Offset=FVector::Dist2D(F.Foot,Last->Last)>4300.?1550.:470.;
            Goal=Last->Last-Toward*Offset+Across*Lane*State.Rng().FRandRange(350.f,1300.f);
        }
        else
        {
            // Check connected sectors in both halves after losing contact.
            const int32 Leg=F.SearchIndex%4;
            const double Depth=Leg==0?0.:Leg==1?9200.:Leg==2?0.:-9200.;
            const double Offset=(F.SearchIndex<1?Lane:(F.SearchIndex%4<2?Lane:-Lane))*
                State.Rng().FRandRange(600.f,3400.f);
            Goal=Centre+Forward*(Depth+State.Rng().FRandRange(-1250.f,1250.f))+Right*Offset;
        }
        int32 Pick=INDEX_NONE;
        Best=1.e30;
        for(int32 J=0;J<Map.Nodes.Num();++J)
        {
            const auto& Node=Map.Nodes[J];
            if(Node.Nearby.IsEmpty() || Node.bRoad)continue;
            const double D=FVector::Dist2D(Node.Foot,Goal);
            if(D>=Best || FVector::DistSquared2D(F.Foot,Node.Foot)<FMath::Square(450.))continue;
            double Cost=D+(Node.CoverMask?0.:245.);
            for(const auto& Other:State.Units)
            {
                if(Other.Team!=Side || Other.Id==F.Id || !Other.Active() || !Other.SearchIndex)continue;
                Cost+=FMath::Max(0.,750.-FVector::Dist2D(Other.SearchPoint,Node.Foot))*1.9;
            }
            if(Cost<Best){Best=Cost;Pick=J;}
        }
        if(Pick==INDEX_NONE)continue;
        F.SearchPoint=Map.Nodes[Pick].Foot;
        F.SearchUntil=State.Time+FMath::Clamp(float(FVector::Dist2D(F.Foot,F.SearchPoint)/225.)+12.f,16.f,65.f);
        F.LastSurvey=-1.f;
        ++F.SearchIndex;
        if(!F.Position.Valid())F.NextPlan=0;
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("search %.1f %d %.1f %.1f %d"),
            State.Time,F.Id,F.SearchPoint.X*.01,F.SearchPoint.Y*.01,Last!=nullptr);
    }
}
