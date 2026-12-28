#pragma once

#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"
#include "Combat/CombatDestruction.h"
#include "Combat/CombatEffectsComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"

struct FSnowfordObservation final : IDirectorObservation, private IDirectorTerrain
{
    const ACombatBattleSimulation& Battle;
    const FCombatRouteProvider* Routes;
    explicit FSnowfordObservation(const ACombatBattleSimulation& InBattle)
        :Battle(InBattle),Routes(Battle.SpectatorRoutes())
    {
        if(Routes)Cover=Routes->Cover;
    }
    const FCombatWorldState& View() const override {return Battle.View();}
    const FCombatWitnessStream& SpectatorEvents() const override {return Battle.SpectatorEvents();}
    const IDirectorTerrain* SpectatorRoutes() const override {return Routes?this:nullptr;}
    int32 CountActive(int32 Side) const override {return Battle.CountActive(Side);}
    bool SpectatorCanSee(FVector A,FVector B) const override {return Battle.SpectatorCanSee(A,B);}
    float Obscuration(FVector A,FVector B) const override {return Battle.Obscuration(A,B);}
    float ProjectileAlpha() const override {return Battle.ProjectileAlpha();}
    FVector PreviewLanding(const FCombatThrow& Live,TArray<FVector>* Path) const override {return Battle.PreviewLanding(Live,Path);}
    bool UsesBlastSheets() const override
    {
        const auto* Effects=Battle.PresentationEffects();
        return Effects && Effects->UsesBlastSheets();
    }
    const UCombatBlastVolume* FindActiveBlast(const FCombatBlast& Blast) const override
    {
        const auto* Effects=Battle.PresentationEffects();
        return Effects?Effects->FindActiveBlast(Blast):nullptr;
    }
    FVector FallbackFocus() const override {return View().Zones[0].Center;}
    int32 StoreyFor(FVector P) const override {return Battle.IsInside(0,P)?1:0;}
    void FrameOverview(int32 Index,float Spread,FBattleDirectorPose& Pose) const override
    {
        static constexpr float Heights[]={1.f,1.14f,.93f,1.22f,.88f,1.07f};
        static constexpr float Headings[]={-132.f,-76.f,-18.f,43.f,103.f,163.f};
        Pose.EyeHeight=FMath::Clamp(FMath::Max(12500.f,Spread*.94f)*Heights[Index%UE_ARRAY_COUNT(Heights)],12500.f,28500.f);
        Pose.Look.Yaw=Headings[Index%UE_ARRAY_COUNT(Headings)];
        const float Lateral=(Index%3)==1?1.f:(Index%3)==2?-1.f:0.f;
        Pose.Pivot+=FRotator(0.,Pose.Look.Yaw+90.f,0.).Vector()*(Lateral*FMath::Min(1800.f,Spread*.12f));
    }
    bool ReadHand(int32 Id,FVector& Out) const override
    {
        const auto* Figure=Battle.Figures.IsValidIndex(Id)?Battle.Figures[Id].Get():nullptr;
        if(!Figure || !Figure->Body)return false;
        Out=Figure->Body->GetSocketLocation(TEXT("hand_r"));
        return true;
    }
    void ReadFigure(const FCombatFighter& Soldier,FVector (&Marks)[5],FVector& Hand,bool& bSampled,bool& bWeapon) const override
    {
        const auto* Figure=Battle.Figures.IsValidIndex(Soldier.Id)?Battle.Figures[Soldier.Id].Get():nullptr;
        const bool bStanding=Soldier.Active();
        if(!Figure || !Figure->Body || Figure->IsHidden())return;
        static const FName Sockets[]={TEXT("head"),TEXT("spine_03"),TEXT("pelvis"),TEXT("foot_l"),TEXT("foot_r")};
        for(int32 Index=0;Index<UE_ARRAY_COUNT(Sockets);++Index)
        {
            if(!Figure->Body->DoesSocketExist(Sockets[Index]))continue;
            const FVector Point=Index==1?Figure->DragAnchor():Figure->Body->GetSocketLocation(Sockets[Index]);
            if(Point.ContainsNaN() || FVector::Dist(Point,Soldier.Foot)>(bStanding?240.:480.))continue;
            if(FVector::Dist2D(Point,Soldier.Foot)>95. && bStanding)continue;
            if(bStanding && Index==0 && Point.Z-Soldier.Foot.Z<60.)continue;
            Marks[Index]=Point;
            if(Index==0 && bStanding)Marks[Index].Z+=10.;
            if(Index==1)bSampled=true;
        }
        const auto Phase=Soldier.Action;
        if(!bStanding || !Figure->VisibleWeapon(Phase))return;
        Hand=Phase==ECombatAction::Launch?Figure->ReleasePoint(ECombatPayload::RPG):
            Phase==ECombatAction::ThrowFrag?Figure->ReleasePoint(ECombatPayload::Frag):Figure->Muzzle();
        bWeapon=!Hand.ContainsNaN() && FVector::Dist(Hand,Soldier.Foot)<270. && Hand.Z-Soldier.Foot.Z>30.;
    }
private:
    FVector Ground(FVector P) const override {return Routes->Ground(P);}
    bool Sees(FVector A,FVector B,FHitResult* Hit) const override {return Routes->Sees(A,B,Hit);}
    bool CanPass(FVector A,FVector B) const override {return Routes->CanPass(A,B);}
    bool Road(FVector P) const override {return Routes->Road(P);}
    bool IsIndoor(FVector P) const override {return Routes->IsIndoor(P);}
    bool ClearPath(FVector From,FVector To) const override
    {
        if(!Routes->World)return false;
        const auto Shape=FCollisionShape::MakeSphere(12.f);
        if(From.Equals(To,.001))
            return !Routes->World->OverlapBlockingTestByChannel(To,FQuat::Identity,ECC_Visibility,Shape,Routes->Geometry);
        return !Routes->World->SweepTestByChannel(From,To,FQuat::Identity,ECC_Visibility,Shape,Routes->Geometry);
    }
};

struct FSnowfordCameraHost final : IDirectorCameraHost
{
    ASnowfordController& PC;
    explicit FSnowfordCameraHost(ASnowfordController& InPC):PC(InPC){}
    bool Enabled() const override {return PC.bDirectorEnabled;}
    bool DebugEnabled() const override {return PC.bDirectorDebug;}
    bool Paused() const override {return !PC.GetWorld() || PC.GetWorld()->IsPaused();}
    void GetViewportSize(int32& Width,int32& Height) const override {PC.GetViewportSize(Width,Height);}
    FBattleDirectorPose ReadPose() const override
    {
        return {PC.Pivot,PC.Look,PC.EyeHeight,PC.Radius,PC.Rig?PC.Rig->GetCameraComponent()->FieldOfView:62.f};
    }
    bool HasCamera() const override {return PC.Rig!=nullptr;}
    FVector CameraPosition() const override {return PC.Rig->GetActorLocation();}
    FRotator CameraRotation() const override {return PC.Rig->GetActorRotation();}
    bool GroundClearance(FVector Eye) const override
    {
        if(!PC.GetWorld())return false;
        FHitResult Hit;
        return !PC.GetWorld()->LineTraceSingleByChannel(Hit,Eye+FVector(0,0,16000.),Eye-FVector(0,0,16000.),
            ECC_Visibility,PC.GroundQuery) || Eye.Z-Hit.ImpactPoint.Z>=75.;
    }
    TConstArrayView<FDirectorCrown> Crowns(bool bFallen) const override
    {
        if(!bGathered)
        {
            const auto* Battle=PC.GetBattle();
            const auto* Structures=Battle?Battle->Structures():nullptr;
            for(const auto& Tree:PC.Canopies)
            {
                const auto* Grove=Tree.Component.Get();
                if(!Grove || !Grove->GetStaticMesh())continue;
                const bool bDown=Structures && Structures->IsFelled(Grove,Tree.Index);
                FTransform Pose=Tree.Original;
                if(bDown && !Grove->GetInstanceTransform(Tree.Index,Pose,true))continue;
                Trees[bDown].Add({Pose,Grove->GetStaticMesh()->GetBounds()});
            }
            bGathered=true;
        }
        return Trees[bFallen];
    }
    void SelectStorey(int32 Storey) override
    {
        if(PC.Storey==Storey)return;
        PC.ShowStorey(Storey);
        PC.bHallOpen=false;
    }
    void ApplyDirectorPose(const FBattleDirectorPose& Pose,bool bCut) override {PC.ApplyDirectorPose(Pose,bCut);}
#if WITH_EDITOR
    uint64 RequestCapture(uint64 Frame,float Time,int32 Shot) override {return PC.MotionCapture.Request(Frame,Time,Shot);}
#endif
private:
    mutable TArray<FDirectorCrown> Trees[2];
    mutable bool bGathered=false;
};
