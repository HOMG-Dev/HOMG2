#pragma once

#include "CoreMinimal.h"
#include "Combat/CombatTypes.h"
#include "Combat/CombatRouteProvider.h"
#include "Engine/HitResult.h"

struct FBattleDirectorPose;
struct FDirectorCrown
{
    FTransform Original;
    FBoxSphereBounds Bounds;
};

// Borrowed for one update only. No world, actor or mutable route provider escapes.
struct IDirectorTerrain
{
    virtual ~IDirectorTerrain()=default;
    TConstArrayView<FCombatCover> Cover;
    virtual FVector Ground(FVector P) const=0;
    virtual bool Sees(FVector A,FVector B,FHitResult* Hit=nullptr) const=0;
    virtual bool CanPass(FVector A,FVector B) const=0;
    virtual bool Road(FVector P) const=0;
    virtual bool IsIndoor(FVector P) const=0;
    virtual bool ClearPath(FVector From,FVector To) const=0;
};

class UCombatBlastVolume;
struct IDirectorObservation
{
    virtual ~IDirectorObservation()=default;
    virtual const FCombatWorldState& View() const=0;
    virtual const FCombatWitnessStream& SpectatorEvents() const=0;
    virtual const IDirectorTerrain* SpectatorRoutes() const=0;
    virtual int32 CountActive(int32 Side) const=0;
    virtual bool SpectatorCanSee(FVector A,FVector B) const=0;
    virtual float Obscuration(FVector A,FVector B) const=0;
    virtual float ProjectileAlpha() const=0;
    virtual FVector PreviewLanding(const FCombatThrow& Live,TArray<FVector>* Path=nullptr) const=0;
    virtual bool UsesBlastSheets() const=0;
    virtual const UCombatBlastVolume* FindActiveBlast(const FCombatBlast& Blast) const=0;
    virtual bool ReadHand(int32 Id,FVector& Out) const=0;
    virtual void ReadFigure(const FCombatFighter& Soldier,FVector (&Marks)[5],FVector& Hand,bool& bSampled,bool& bWeapon) const=0;
    virtual FVector FallbackFocus() const=0;
    virtual int32 StoreyFor(FVector P) const=0;
    virtual void FrameOverview(int32 Index,float Spread,FBattleDirectorPose& Pose) const=0;
    bool IsDeploying() const {return View().bDeploying;}
    float EffectsTime() const {return View().Time+View().Aftermath;}
};

struct IDirectorCameraHost
{
    virtual ~IDirectorCameraHost()=default;
    virtual bool Enabled() const=0;
    virtual bool DebugEnabled() const=0;
    virtual bool Paused() const=0;
    virtual void GetViewportSize(int32& Width,int32& Height) const=0;
    virtual FBattleDirectorPose ReadPose() const=0;
    virtual bool HasCamera() const=0;
    virtual FVector CameraPosition() const=0;
    virtual FRotator CameraRotation() const=0;
    virtual bool GroundClearance(FVector Eye) const=0;
    virtual TConstArrayView<FDirectorCrown> Crowns(bool bFallen) const=0;
    virtual void SelectStorey(int32 Storey)=0;
    virtual void ApplyDirectorPose(const FBattleDirectorPose& Pose,bool bCut)=0;
#if WITH_EDITOR
    virtual uint64 RequestCapture(uint64 Frame,float Time,int32 Shot)=0;
#endif
};
