#include "Snowford/SnowfordDeployment.h"
#include "Snowford/SnowfordMode.h"
#include "Snowford/SnowfordCamera.h"
#include "Snowford/SnowfordHUD.h"
#include "Combat/CombatBattle.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"

const TCHAR* FSnowfordDeployment::Reason(ECombatPlacement Result)
{
    switch(Result)
    {
    case ECombatPlacement::Blocked:return TEXT("有障碍，请选择平坦地面");
    case ECombatPlacement::OffRoute:return TEXT("超出可通行区域");
    case ECombatPlacement::Occupied:return TEXT("与其他士兵相距过近");
    case ECombatPlacement::NoGround:return TEXT("请将士兵拖到地面");
    case ECombatPlacement::OverPanel:return TEXT("请移出操作面板");
    default:return TEXT("松开左键部署");
    }
}

FDeploymentTarget ASnowfordHUD::Pick(FVector2D Screen) const
{
    // Controls and labels win in their exact reverse paint order.
    for(int32 I=Regions.Num()-1;I>=0;--I)
        if(Regions[I].Rect.IsInsideOrOn(Screen))return Regions[I].Target;

    // The animation meshes deliberately have no selection collision. Project the
    // upright body instead, including a small ergonomic margin for distant units.
    const auto* PC=Cast<ASnowfordController>(PlayerOwner);
    const auto* B=PC?PC->GetBattle():nullptr;
    if(!B || B->View().bFinished)return {};
    double Best=TNumericLimits<double>::Max();
    FDeploymentTarget Result;
    for(const auto& F:B->View().Units)
    {
        if(!F.Active())continue;
        FVector2D A,Z,Side;
        if(!PC->ProjectWorldLocationToScreen(F.Foot,A,true)
            || !PC->ProjectWorldLocationToScreen(F.Foot+FVector(0,0,184),Z,true))continue;
        const FVector2D Axis=Z-A;
        const double T=FMath::Clamp(((Screen-A)|Axis)/FMath::Max(1.,Axis.SizeSquared()),0.,1.);
        double Radius=10.;
        if(PC->ProjectWorldLocationToScreen(F.Foot+PC->GetViewTarget()->GetActorRightVector()*43.,Side,true))
            Radius=FMath::Max(Radius,FVector2D::Distance(A,Side));
        const double Distance=FVector2D::Distance(Screen,A+Axis*T);
        if(Distance<=Radius && Distance<Best)
        {
            Result={EDeploymentControl::Soldier,F.Id};
            Best=Distance;
        }
    }
    return Result;
}

bool ASnowfordController::ReadPointer()
{
#if !UE_BUILD_SHIPPING
    if(bDeploymentTest)Deployment.Pointer=TestPointer;
    else
#endif
    if(!GetMousePosition(Deployment.Pointer.X,Deployment.Pointer.Y))return false;
    int32 Width,Height;
    GetViewportSize(Width,Height);
    return Deployment.Pointer.X>=0 && Deployment.Pointer.Y>=0
        && Deployment.Pointer.X<Width && Deployment.Pointer.Y<Height;
}

void ASnowfordController::CancelDeploymentInput()
{
    if(Deployment.Pressed.Control!=EDeploymentControl::None || Deployment.bDragging)
    {
        if(auto* B=GetBattle())B->CancelPlacement();
        if(auto* Viewport=GetWorld()->GetGameViewport())Viewport->SetHideCursorDuringCapture(true);
    }
    Deployment.bDragging=false;
    Deployment.Pressed={};
    Deployment.Hover={};
    CurrentMouseCursor=EMouseCursor::Default;
}

bool ASnowfordController::HandleDeploymentInput(const FInputKeyEventArgs& P)
{
    auto* B=GetBattle();
    auto* HUDView=Cast<ASnowfordHUD>(GetHUD());
    if(!B || !B->IsDeploying() || !HUDView)return false;
    if(P.Key==EKeys::RightMouseButton)
    {
        if(P.Event==IE_Pressed && Deployment.Pressed.Control!=EDeploymentControl::None)
        {
            CancelDeploymentInput();
            Deployment.Notify(TEXT("已取消移动"));
            return true;
        }
        return false;
    }
    if(bOrbit || !ReadPointer())
    {
        CancelDeploymentInput();
        return true;
    }
    const auto Hit=HUDView->Pick(Deployment.Pointer);
    if(P.Event==IE_Pressed || P.Event==IE_DoubleClick)
    {
        CancelDeploymentInput();
        Deployment.Pressed=Hit;
        Deployment.PressAt=Deployment.Pointer;
        if(Hit.Control!=EDeploymentControl::None)
            if(auto* Viewport=GetWorld()->GetGameViewport())Viewport->SetHideCursorDuringCapture(false);
        if(Hit.IsUnit() && B->View().Units.IsValidIndex(Hit.Id))
        {
            Deployment.Selected=Hit.Id;
            Deployment.Origin=B->View().Units[Hit.Id].Foot;
            Deployment.NoticeLeft=0;
        }
    }
    else if(P.Event==IE_Released)
    {
        const auto Down=Deployment.Pressed;
        // Also evaluate on release. Quick drags can occur between two rendered frames.
        if(Down.IsUnit())
        {
            if(Deployment.bDragging || FVector2D::Distance(Deployment.PressAt,Deployment.Pointer)>5.)
                UpdatePlacement(true);
        }
        else if(Down==Hit)ActivateDeploymentControl(Down.Control);
        CancelDeploymentInput();
    }
    return true;
}

void ASnowfordController::TickDeployment(float Dt)
{
    auto* HUDView=Cast<ASnowfordHUD>(GetHUD());
    Deployment.NoticeLeft=FMath::Max(0.f,Deployment.NoticeLeft-Dt);
    if(!HUDView || bOrbit || !ReadPointer())
    {
        CancelDeploymentInput();
        return;
    }
    Deployment.Hover=HUDView->Pick(Deployment.Pointer);
    if(Deployment.Pressed.IsUnit() &&
        (Deployment.bDragging || FVector2D::Distance(Deployment.PressAt,Deployment.Pointer)>5.))
    {
        Deployment.bDragging=true;
        UpdatePlacement(false);
    }
    const auto Target=Deployment.Hover.Control;
    CurrentMouseCursor=Deployment.bDragging?EMouseCursor::GrabHandClosed:
        Deployment.Hover.IsUnit()?EMouseCursor::GrabHand:
        Target==EDeploymentControl::None || Target==EDeploymentControl::Panel?EMouseCursor::Default:EMouseCursor::Hand;
}

bool ASnowfordController::TraceCommandSurface(FVector2D Pixel,FHitResult& Hit,bool AllowUpward) const
{
    FVector Origin,Dir;
    if(!DeprojectScreenPositionToWorld(Pixel.X,Pixel.Y,Origin,Dir) || (!AllowUpward && Dir.Z>=-.001))return false;
    FCollisionQueryParams Trace(SCENE_QUERY_STAT(CommandCursor),true);
    // The cutaway changes visibility only. Ignore hidden floors for mouse picking.
    for(const auto& Weak:Shells)
        if(const auto* Shell=Weak.Get(); Shell && Shell->IsHidden())Trace.AddIgnoredActor(Shell);
    return GetWorld()->LineTraceSingleByChannel(Hit,Origin,Origin+Dir*550000.,ECC_Visibility,Trace);
}

ECombatPlacement ASnowfordController::TraceCommandGround(FVector2D Pixel,FVector& Ground) const
{
    FHitResult Hit;
    if(!TraceCommandSurface(Pixel,Hit))
        return ECombatPlacement::NoGround;
    Ground=Hit.ImpactPoint;
    return Hit.ImpactNormal.Z<.72?ECombatPlacement::Blocked:ECombatPlacement::Clear;
}

void ASnowfordController::UpdatePlacement(bool bCommit)
{
    auto* B=GetBattle();
    auto* HUDView=Cast<ASnowfordHUD>(GetHUD());
    if(!B || !HUDView || !B->IsDeploying())return;
    FVector Point=FVector::ZeroVector;
    auto Result=HUDView->Pick(Deployment.Pointer).IsPanel()?ECombatPlacement::OverPanel:
        TraceCommandGround(Deployment.Pointer,Point);
    if(Result==ECombatPlacement::Clear)Result=B->PlaceSoldier(Deployment.Selected,Point,bCommit);
    Deployment.Placement=Result;
    if(Result!=ECombatPlacement::Clear)B->CancelPlacement();
    if(bCommit)
    {
        if(Result==ECombatPlacement::Clear)
        {
            const auto& F=B->View().Units[Deployment.Selected];
            Deployment.Notify(FString::Printf(TEXT("%s %02d  已就位"),F.Team?TEXT("红方"):TEXT("蓝方"),F.Number+1));
        }
        else Deployment.Notify(FSnowfordDeployment::Reason(Result),true);
    }
}

void ASnowfordController::ActivateDeploymentControl(EDeploymentControl Control)
{
    auto* B=GetBattle();
    if(!B || !B->IsDeploying())return;
    switch(Control)
    {
    case EDeploymentControl::Start:
        B->StartEncounter();
        break;
    case EDeploymentControl::Undo:
        if(B->CanUndoDeployment()){B->UndoDeployment();Deployment.Notify(TEXT("已撤销上一步"));}
        break;
    case EDeploymentControl::Restore:
        if(B->HasCustomDeployment()){B->RestoreDeployment();Deployment.Notify(TEXT("已恢复默认阵型"));}
        break;
    case EDeploymentControl::Locate:FocusSoldier();break;
    default:break;
    }
}

void ASnowfordController::FocusSoldier()
{
    auto* B=GetBattle();
    if(!Rig || !B || !B->View().Units.IsValidIndex(Deployment.Selected))return;
    Pivot=B->View().Units[Deployment.Selected].Foot;
    EyeHeight=DesiredHeight=1860.;
    bFloorPlan=B->IsInside(0,Pivot);
    Look=FRotator(bFloorPlan?-72.:SnowfordCamera::Tilt(EyeHeight)-90.,-90.,0);
    ShowStorey(bFloorPlan?1:0);
    bHallOpen=false;
    LocalPanVelocity=FVector2D::ZeroVector;
    Rig->GetCameraComponent()->SetFieldOfView(62.f);
    FreeLook(0);
    if(PlayerCameraManager)PlayerCameraManager->SetGameCameraCutThisFrame();
}
