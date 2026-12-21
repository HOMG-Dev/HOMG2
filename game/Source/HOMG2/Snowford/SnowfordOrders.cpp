#include "Snowford/SnowfordOrders.h"
#include "Snowford/SnowfordMode.h"
#include "Snowford/SnowfordHUD.h"
#include "Combat/CombatBattle.h"
#include "Components/DecalComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"

bool ASnowfordController::InSelectionBox(int32 Id) const
{
    const auto* B=GetBattle();
    if(!B || !B->CanCommand(Id,Orders.Team) || !Orders.IsBox())return false;
    const FVector Foot=B->Figures[Id]->GetActorLocation();
    const FBox2D Rect=Orders.Rect();
    FVector2D At;
    for(double Z:{0.,85.,155.})
        if(ProjectWorldLocationToScreen(Foot+FVector(0,0,Z),At,true) && Rect.IsInsideOrOn(At))return true;
    return false;
}

void ASnowfordController::CancelOrderGesture()
{
    if(Orders.bLeft)
        if(auto* World=GetWorld())
            if(auto* Viewport=World->GetGameViewport())Viewport->SetHideCursorDuringCapture(true);
    Orders.Pressed={};
    Orders.bLeft=Orders.bRight=Orders.bAdd=false;
    Orders.OrbitMotion=0;
    Orders.RightArea.Reset();
    Orders.Tool=ECombatOrder::Auto;
    CurrentMouseCursor=EMouseCursor::Default;
}

void ASnowfordController::SetOrderTool(EDeploymentControl Control)
{
    if(Orders.Selected.IsEmpty())return;
    if(Control==EDeploymentControl::ReleaseOrder)
    {
        GiveOrder(Orders.Pointer,ECombatOrder::Auto);
        return;
    }
    if(Control!=EDeploymentControl::MoveOrder && Control!=EDeploymentControl::AttackOrder)return;
    const auto Mode=Control==EDeploymentControl::MoveOrder?ECombatOrder::Move:ECombatOrder::Attack;
    Orders.Tool=Orders.Tool==Mode?ECombatOrder::Auto:Mode;
    Orders.NoticeUntil=0;
}

ECombatPlacement ASnowfordController::ResolveOrderTarget(const ACombatBattleSimulation& Battle,
    FVector2D Pixel,FDeploymentTarget Hit,ECombatOrder Kind,FVector& Ground) const
{
    if(Hit.IsPanel())return ECombatPlacement::OverPanel;
    if(Kind==ECombatOrder::Attack)
    {
        if(Hit.Control==EDeploymentControl::Objective)
        {
            Ground=Battle.Zones[Hit.Id].Center;
            return ECombatPlacement::Clear;
        }
        if(Hit.IsUnit() && Battle.Units.IsValidIndex(Hit.Id))
        {
            // A label is a shortcut to the ground beneath it at click time.
            Ground=Battle.Units[Hit.Id].Foot;
            return ECombatPlacement::Clear;
        }
    }
    return TraceCommandGround(Pixel,Ground);
}

void ASnowfordController::GiveOrder(FVector2D Pixel,ECombatOrder Kind,TOptional<FVector> PressArea)
{
    auto* B=GetBattle();
    const auto* View=Cast<ASnowfordHUD>(GetHUD());
    if(!B || B->IsDeploying() || B->bFinished || !View || Orders.Selected.IsEmpty())return;
    auto Result=ECombatPlacement::Clear;
    FVector Ground=FVector::ZeroVector;
    if(PressArea.IsSet())Ground=*PressArea;
    else if(Kind!=ECombatOrder::Auto)
    {
        Result=ResolveOrderTarget(*B,Pixel,View->Pick(Pixel),Kind,Ground);
        if(Result==ECombatPlacement::OverPanel)return;
    }
    if(Result==ECombatPlacement::Clear)
        Result=B->IssueOrder(Orders.Team,Orders.Selected,Kind,Ground);
    Orders.bError=Result!=ECombatPlacement::Clear;
    Orders.NoticeUntil=B->Time+1.6f;
    if(Orders.bError)
    {
        Orders.Notice=Result==ECombatPlacement::Occupied?TEXT("空间不足，请选开阔处"):
            Result==ECombatPlacement::OffRoute?TEXT("无法到达，请重新选择"):TEXT("请选择可通行的地面");
        return;
    }
    Orders.Tool=ECombatOrder::Auto;
    if(Kind==ECombatOrder::Auto)Orders.Notice=TEXT("已交还班组指挥");
    else if(Kind==ECombatOrder::Move)Orders.Notice=TEXT("谨慎移动，遇敌先隐蔽");
    else Orders.Notice=TEXT("清理目标区域并警戒");
}

bool ASnowfordController::HandleOrderInput(const FInputKeyEventArgs& P)
{
    // IsInputKeyDown is updated at the end of the input pass. Modifier
    // changes and a mouse press in the same frame need the actual event order.
    if(P.Key==EKeys::LeftShift || P.Key==EKeys::RightShift)
    {
        (P.Key==EKeys::LeftShift?Orders.bShiftLeft:Orders.bShiftRight)=P.Event!=IE_Released;
        return false;
    }
    if(bOrbit && Orders.bRight && (P.Key==EKeys::MouseX || P.Key==EKeys::MouseY))
        Orders.OrbitMotion+=FMath::Abs(P.AmountDepressed);
    const bool Left=P.Key==EKeys::LeftMouseButton,Right=P.Key==EKeys::RightMouseButton;
    const bool Shortcut=P.Key==EKeys::M || P.Key==EKeys::X || P.Key==EKeys::V;
    if(!Left && !Right && !Shortcut)return false;
    const auto* B=GetBattle();
    auto* View=Cast<ASnowfordHUD>(GetHUD());
    if(!B || !View || B->IsDeploying() || B->bFinished)return false;
    const bool Down=P.Event==IE_Pressed || P.Event==IE_DoubleClick;
    if(Shortcut)
    {
        if(Down && !Orders.bLeft && !bOrbit && !Orders.Selected.IsEmpty())
        {
            SetOrderTool(P.Key==EKeys::M?EDeploymentControl::MoveOrder:
                P.Key==EKeys::X?EDeploymentControl::AttackOrder:EDeploymentControl::ReleaseOrder);
            return true;
        }
        return false;
    }
    if(Right)
    {
        // The camera uses captured relative deltas. Its cursor may be hidden or
        // warped on release, so use the press pixel only for a genuine click.
        if(Down)
        {
            if(Orders.bLeft || Orders.Tool!=ECombatOrder::Auto)
            {
                CancelOrderGesture();
                return true;
            }
            Orders.OrbitMotion=0;
            Orders.bRight=!Orders.Selected.IsEmpty() && GetMousePosition(Orders.RightAt.X,Orders.RightAt.Y)
                && !View->Pick(Orders.RightAt).IsPanel();
            Orders.RightArea.Reset();
            if(Orders.bRight)
            {
                const auto Hit=View->Pick(Orders.RightAt);
                if(Hit.Control==EDeploymentControl::Objective ||
                   (Hit.IsUnit() && B->CanCommand(Hit.Id,1-Orders.Team)))
                {
                    FVector Point;
                    if(ResolveOrderTarget(*B,Orders.RightAt,Hit,ECombatOrder::Attack,Point)==ECombatPlacement::Clear)
                        Orders.RightArea=Point;
                }
            }
        }
        else if(P.Event==IE_Released && Orders.bRight)
        {
            Orders.bRight=false;
            if(Orders.OrbitMotion<4.f)
            {
                GiveOrder(Orders.RightAt,Orders.RightArea.IsSet()?ECombatOrder::Attack:ECombatOrder::Move,Orders.RightArea);
            }
            Orders.RightArea.Reset();
        }
        return false; // Existing camera owns the right button and axis events.
    }
    if(bOrbit)return true;
    int32 Width,Height;
    GetViewportSize(Width,Height);
    if(!GetMousePosition(Orders.Pointer.X,Orders.Pointer.Y) || Orders.Pointer.X<0 ||
       Orders.Pointer.Y<0 || Orders.Pointer.X>=Width || Orders.Pointer.Y>=Height)
    {
        CancelOrderGesture();
        return true;
    }
    const auto Hit=View->Pick(Orders.Pointer);
    if(Down)
    {
        Orders.bLeft=true;
        Orders.Start=Orders.Pointer;
        Orders.bAdd=Orders.bShiftLeft || Orders.bShiftRight;
        Orders.Pressed=Hit;
        if(auto* Viewport=GetWorld()->GetGameViewport())Viewport->SetHideCursorDuringCapture(false);
        return true;
    }
    if(P.Event!=IE_Released || !Orders.bLeft)return true;

    if(Orders.Pressed.IsPanel())
    {
        if(Orders.Pressed==Hit)SetOrderTool(Hit.Control);
    }
    else if(Orders.Tool!=ECombatOrder::Auto)
    {
        if(!Hit.IsPanel())GiveOrder(Orders.Pointer,Orders.Tool);
    }
    else
    {
        Orders.NoticeUntil=0;
        if(!Orders.bAdd)Orders.Selected.Reset();
        if(Orders.IsBox())
        {
            for(const auto& F:B->Units)
                if(InSelectionBox(F.Id))Orders.Selected.AddUnique(F.Id);
        }
        else if(Hit.IsUnit() && B->CanCommand(Hit.Id,Orders.Team))
        {
            if(Orders.bAdd && Orders.Selected.Contains(Hit.Id))Orders.Selected.Remove(Hit.Id);
            else Orders.Selected.AddUnique(Hit.Id);
        }
        Orders.Selected.Sort();
    }
    if(auto* Viewport=GetWorld()->GetGameViewport())Viewport->SetHideCursorDuringCapture(true);
    Orders.bLeft=false;
    Orders.Pressed={};
    return true;
}

void ASnowfordController::TickOrders(float Dt)
{
    const auto* B=GetBattle();
    if(!B || B->bFinished)
    {
        CancelOrderGesture();
        Orders={};
        return;
    }
    Orders.Selected.RemoveAll([&](int32 Id){return !B->CanCommand(Id,Orders.Team);});
    if(Orders.Selected.IsEmpty())Orders.Tool=ECombatOrder::Auto;
    int32 Width=0,Height=0;
    GetViewportSize(Width,Height);
    Orders.bValidPointer=!bOrbit && GetMousePosition(Orders.Pointer.X,Orders.Pointer.Y) &&
        Orders.Pointer.X>=0 && Orders.Pointer.Y>=0 && Orders.Pointer.X<Width && Orders.Pointer.Y<Height;
    if(!Orders.bValidPointer)
    {
        if(Orders.bLeft)CancelOrderGesture();
        return;
    }
    const auto* View=Cast<ASnowfordHUD>(GetHUD());
    const auto Hit=View?View->Pick(Orders.Pointer):FDeploymentTarget{};
    Orders.bOverPanel=Hit.IsPanel();
    CurrentMouseCursor=Hit.IsPanel() && Hit.Control!=EDeploymentControl::Panel?EMouseCursor::Hand:
        Orders.Tool!=ECombatOrder::Auto?EMouseCursor::Crosshairs:EMouseCursor::Default;
}

// Use this frame's final camera for deprojection, and the updated combat
// anchors for both the decal and HUD.
void ASnowfordController::UpdateCameraManager(float DeltaSeconds)
{
    Super::UpdateCameraManager(DeltaSeconds);
    if(!IsLocalController() || !OrderGroundMaterial)return;
    Orders.Preview.Reset();
    TArray<FVector,TInlineAllocator<FCombatRoster::SquadSize>> Points;
    const auto* B=GetBattle();
    const auto* View=Cast<ASnowfordHUD>(GetHUD());
    if(B && View && View->bShowHUD && !B->bFinished && !B->IsDeploying() && !Orders.Selected.IsEmpty())
    {
        if(Orders.Aiming())
        {
            const auto Hit=View->Pick(Orders.Pointer);
            FVector Point;
            if(ResolveOrderTarget(*B,Orders.Pointer,Hit,Orders.Tool,Point)==ECombatPlacement::Clear)
            {
                FVector Ground;
                bool AroundObstacle=false;
                if(B->CheckOrderAnchor(Orders.Tool,Point,Ground,AroundObstacle)==ECombatPlacement::Clear)
                    Orders.Preview=Ground;
            }
        }
        for(int32 Id:Orders.Selected)
        {
            if(!B->CanCommand(Id,Orders.Team))continue;
            const auto Target=Orders.Destination(B->Units[Id].Order);
            if(Target.IsSet())Points.AddUnique(*Target);
        }
    }

    // Reuse a shallow downward projection per distinct order. The controller
    // itself is hidden in game, so spawn world decals and release in EndPlay.
    const FVector Size(Orders.DecalHalfDepth,Orders.DecalHalfWidth,Orders.DecalHalfWidth);
    for(int32 I=0;I<Points.Num();++I)
    {
        if(!OrderDecals.IsValidIndex(I))OrderDecals.Add(nullptr);
        if(!IsValid(OrderDecals[I]))
        {
            UDecalComponent* Marker=UGameplayStatics::SpawnDecalAtLocation(
                this,OrderGroundMaterial,Size,Points[I],FRotator(-90.,0.,0.));
            if(!Marker)continue;
            Marker->SetFadeScreenSize(0.f);
            OrderDecals[I]=Marker;
        }
        auto* Marker=OrderDecals[I].Get();
        if(Marker->GetComponentLocation()!=Points[I])Marker->SetWorldLocation(Points[I]);
        Marker->SetVisibility(true);
    }
    for(int32 I=Points.Num();I<OrderDecals.Num();++I)
        if(IsValid(OrderDecals[I]))OrderDecals[I]->SetVisibility(false);
}
