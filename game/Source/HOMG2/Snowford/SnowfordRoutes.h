#pragma once
#include "CoreMinimal.h"
#include "Combat/CombatRouteProvider.h"

/** Snowford's concrete implementation of the map-independent route contract. */
struct FSnowfordRoutes : public FCombatRouteProvider
{
    void Build(UWorld* Map) override;
    FVector Ground(FVector P) const override;
    bool CanPass(FVector A,FVector B) const override;
    bool Sees(FVector A,FVector B,FHitResult* Impact=nullptr) const override;
    int32 Nearest(FVector P,bool CheckPath=true) const override;
    static int32 Octant(FVector Toward);
    TArray<FVector> Plan(FVector Start,FVector Destination,const TArray<FVector>& Friends,
        TOptional<FVector> Threat,int Lane, bool Cautious) const override;
    bool Road(FVector Pos) const override;
    bool Sheltered(FVector Pos,FVector Threat) const override;
    bool FireStep(int32 Slot,FVector Threat,FVector& Exposed) const override;
    void SurveyCover();
    bool Guarded(int32 Node,FVector Threat) const;
    bool Hall(FVector P) const
    {
        return FMath::Abs(P.X-300.)<1635. && FMath::Abs(P.Y+1800.)<645.;
    }
    bool IsIndoor(FVector P) const override { return Hall(P); }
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
        static const FVector2D Points[2][7]={
            {{-131,15},{-123,10},{-135,6},{-124,-6},{-136,33},{-125,41},{-145,48}},
            {{133,-11},{119,-6},{129,-25},{115,-21},{140,6},{128,16},{129,29}}
        };
        const FVector2D P=Points[FMath::Clamp(Team,0,1)][FMath::Clamp(Slot,0,6)];
        return FVector(P.X*100.,P.Y*100.,0.);
    }
    FVector RallyPoint(int32 Team,int32 Approach) const override
    {
        const double Side=Team==0?1.:-1.;
        return FVector(-Side*(Approach==6?3270.:3010.),
            Approach==6?2650.:(Approach==0?-2740.:-716.),0.);
    }
    FVector AssignedPoint(int32 Team,int32 Objective,int32 Member) const override
    {
        const double Side=Team==0?1.:-1.;
        if(Objective==0)
        {
            static const double Slots[]={-612.,-288.,-1165.,-1420.,-482.,-787.,-1030.};
            const int32 N=FMath::Clamp(Member,0,6);
            return FVector(300.+Side*Slots[N],-1800.+((N==0||N==2)?-232.:0.),0.);
        }
        static const FVector2D Slots[]={{-5.2,-6.3},{-8.3,3.1},{-1.6,-7.7},{-3.21,3.32},
            {-8.38,-4.7},{-3.38,-2.51},{-8.38,5.04}};
        const FVector2D P=Slots[FMath::Clamp(Member,0,6)];
        return ObjectiveCenter(1)+FVector(Side*P.X*100.,P.Y*100.,0.);
    }
    FVector DoorScreenPoint(int32 Team,int32 Objective,int32 Member) const override
    {
        const double Side=Team==0?1.:-1.;
        const int32 Spread=FMath::Clamp(Member,0,6)%3;
        if(Objective==0)
            return FVector(300.-Side*(1400.+640.*Spread),Member%2?-870.:-2510.,0.);
        return FVector(160.-Side*(1510.+570.*Spread),Member%2?985.:2440.,0.);
    }
    bool IsCloseQuartersArea(FVector P) const override
    {
        return Hall(P)||FVector::Dist2D(P,FVector(300.,-1040.,0.))<350.;
    }
};
