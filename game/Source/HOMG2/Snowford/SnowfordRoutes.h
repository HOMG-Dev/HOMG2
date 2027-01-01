#pragma once
#include "CoreMinimal.h"
#include "Combat/CombatRouteProvider.h"

/** Snowford's concrete implementation of the map-independent route contract. */
struct FSnowfordRoutes : public FCombatRouteProvider
{
    // Static clearance is shared by all unmanned vehicles until the next change to the map.
    mutable TMap<uint64,bool> DriveEdges;
    void Build(UWorld* Map) override;
    FVector Ground(FVector P) const override;
    bool CanPass(FVector A,FVector B) const override;
    bool Sees(FVector A,FVector B,FHitResult* Impact=nullptr) const override;
    int32 Nearest(FVector P,bool CheckPath=true) const override;
    static int32 Octant(FVector Toward);
    TArray<FVector> Plan(FVector Start,FVector Destination,const TArray<FVector>& Friends,
        TOptional<FVector> Threat,int Lane, bool Cautious) const override;
    TArray<FVector> TacticalPath(FVector Start,FVector Destination,const TArray<FVector>& Friends,
        TOptional<FVector> Threat,int Lane,bool Cautious,const FRouteRisk& Risk) const override;
    bool Road(FVector Pos) const override;
    bool Sheltered(FVector Pos,FVector Threat) const override;
    bool FireStep(int32 Slot,FVector Threat,FVector& Exposed) const override;
    void SurveyCover(FBox Region=FBox(ForceInit));
    void RefreshGeometry(const FCombatGeometryChange& Change) override;
    void RestoreGeometry() override;
    TArray<FCombatStreetPoint> InitialNodes;
    TArray<FCombatCover> InitialCover;
    bool bHallDown=false;
    bool Guarded(int32 Node,FVector Threat) const;
    bool Hall(FVector P) const
    {
        return !bHallDown && FMath::Abs(P.X-300.)<1635. && FMath::Abs(P.Y+1800.)<645.;
    }
    bool IsIndoor(FVector P) const override { return Hall(P); }
    int32 ObjectiveCount() const override {return 2;}
    bool MayTargetObstacle(FVector P) const override {return ContainsObjective(1,P);}
    FVector ObjectiveCenter(int32 Objective) const override
    {
        return Objective==0 ? FVector(300.,-1800.,41.) : FVector(160.,1849.,14.);
    }
    bool ContainsObjective(int32 Objective,FVector P) const override
    {
        return Objective==0 ? Hall(P) : FVector::Dist2D(P,ObjectiveCenter(1))<=1060.;
    }
    FVector SpawnPoint(int32 Team,int32 Slot) const override
    {
        static const FVector2D Points[2][8]={
            {{-131,15},{-123,10},{-135,6},{-124,-6},{-136,33},{-125,41},{-145,48},{-136,-21}},
            {{133,-11},{119,-6},{129,-25},{115,-21},{140,6},{128,16},{129,29},{125,-12}}
        };
        const FVector2D P=Points[FMath::Clamp(Team,0,1)][FMath::Clamp(Slot,0,int32(UE_ARRAY_COUNT(Points[0]))-1)];
        return FVector(P.X*100.,P.Y*100.,0.);
    }
    bool IsCloseQuartersArea(FVector P) const override
    {
        return Hall(P)||FVector::Dist2D(P,FVector(300.,-1040.,0.))<350.;
    }
};
