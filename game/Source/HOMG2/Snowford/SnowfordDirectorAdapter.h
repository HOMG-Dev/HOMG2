#pragma once

#include "Director/DirectorView.h"
#include "Combat/CombatBlastSheet.h"

class ACombatBattleSimulation;
class ASnowfordController;
class UCombatBlastVolume;
struct FCombatRouteProvider;

// One immutable sample per visible blast for the current camera update.
struct FSnowfordBlastView
{
    FSnowfordBlastView(const FCombatBlast& Blast,const UCombatBlastVolume& Source,float Age);
    double Transmission(FVector From,FVector To) const;
private:
    const UCombatBlastVolume& Volume;
    FVector Origin;
    float Clock;
    TArray<FCombatBlastPuff> Smoke;
};

struct FSnowfordObservation final : IDirectorObservation
{
    explicit FSnowfordObservation(const ACombatBattleSimulation& InBattle);
    const FCombatWorldState& View() const override;
    FVector Facing(const FCombatFighter& Unit) const override;
    FVector Body(const FCombatFighter& Unit) const override;
    bool Indoors(FVector Point) const override;
    bool ClearTravel(FVector From,FVector To) const override;
    double Transmission(FVector Eye,FVector Point) const override;
private:
    const ACombatBattleSimulation& Battle;
    const FCombatRouteProvider* Routes;
    mutable bool bSampled=false;
    mutable TArray<FSnowfordBlastView,TInlineAllocator<3>> Blasts;
};

struct FSnowfordCameraHost final : IDirectorCameraHost
{
    ASnowfordController& PC;
    explicit FSnowfordCameraHost(ASnowfordController& InPC):PC(InPC){}
    bool Paused() const override;
    double Aspect() const override;
    FBattleDirectorPose ReadPose() const override;
    void Apply(const FBattleDirectorPose& Pose,bool bCut) override;
#if WITH_EDITOR
    uint64 RequestCapture(uint64 Frame,float Time,int32 Sequence) override;
#endif
};
