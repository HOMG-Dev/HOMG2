#include "Snowford/SnowfordOrders.h"
#include "Snowford/SnowfordMode.h"
#include "Snowford/SnowfordHUD.h"
#include "Combat/CombatBattle.h"
#include "Components/DecalComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"

FSnowfordRocketSelection FSnowfordOrderInput::Rockets(const TArray<FCombatFighter>& Units) const
{
    FSnowfordRocketSelection Info;
    for(int32 Id:Selected)
    {
        if(!Units.IsValidIndex(Id))continue;
        const auto& F=Units[Id];
        if(!F.Active() || F.Team!=Team || !F.Kit.IsHeavy())continue;
        ++Info.Heavies;
        Info.Rounds+=F.Kit.Rounds;
        Info.LastWallLost=FMath::Max(Info.LastWallLost,F.Strike.LastWallLost);
        Info.Available+=FMath::Max(0,F.AvailableRockets());
        if(F.Strike.Active())
        {
            Info.Assigned=Id;
            ++Info.AssignedCount;
        }
        if(Info.LastShooter==INDEX_NONE || F.Strike.LastLaunch>Units[Info.LastShooter].Strike.LastLaunch)
            Info.LastShooter=Id;
    }
    return Info;
}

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
    Orders.Preview.Reset();
    Orders.Rocket={};
    Orders.Tool=EDeploymentControl::None;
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
    if(Control==EDeploymentControl::RocketOrder || Control==EDeploymentControl::CancelRocket)
    {
        auto* B=GetBattle();
        if(!B)return;
        const auto Info=Orders.Rockets(B->View().Units);
        if(Control==EDeploymentControl::CancelRocket)
        {
            if(Info.Assigned==INDEX_NONE)return;
            for(int32 Id:Orders.Selected)B->CancelRocketStrike(Orders.Team,Id);
            Orders.Tool=EDeploymentControl::None;
            Orders.bError=false;
            Orders.Notice=Info.AssignedCount>1?
                FString::Printf(TEXT("已取消 %d 个指定打击"),Info.AssignedCount):FString(TEXT("已取消指定打击"));
            Orders.NoticeUntil=B->View().Time+1.5f;
            return;
        }
        if(Info.Available<=0 || Info.Assigned!=INDEX_NONE)return;
    }
    else if(Control!=EDeploymentControl::MoveOrder && Control!=EDeploymentControl::AttackOrder)return;
    Orders.Tool=Orders.Tool==Control?EDeploymentControl::None:Control;
    Orders.NoticeUntil=0;
}

void ASnowfordController::TargetRocket(ACombatBattleSimulation& B,bool bConfirm)
{
    // Aim at the first visible surface. Neither a building label nor the
    // walk graph should replace the picked XYZ with a floor coordinate.
    Orders.Preview.Reset();
    Orders.Rocket={ERocketCheck::NoGround};
    FHitResult Hit;
    if(!TraceCommandSurface(Orders.Pointer,Hit,true))return;
    const bool Wall=FMath::Abs(Hit.ImpactNormal.Z)<=.3;
    if(!Wall && Hit.ImpactNormal.Z<.72)return;
    const FVector Point=Hit.ImpactPoint;
    const FVector Normal=Wall?FVector(Hit.ImpactNormal):FVector::ZeroVector;
    Orders.Rocket=bConfirm?B.IssueRocketStrike(Orders.Team,Orders.Selected,Point,Normal):
        B.CheckRocketStrike(Orders.Team,Orders.Selected,Point,Normal);
    if(!Orders.Rocket.Valid())return;
    Orders.Preview=Point;
    if(!bConfirm)return;
    Orders.Tool=EDeploymentControl::None;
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
            Ground=Battle.View().Zones[Hit.Id].Center;
            return ECombatPlacement::Clear;
        }
        if(Hit.IsUnit() && Battle.View().Units.IsValidIndex(Hit.Id))
        {
            // A label is a shortcut to the ground beneath it at click time.
            Ground=Battle.View().Units[Hit.Id].Foot;
            return ECombatPlacement::Clear;
        }
    }
    return TraceCommandGround(Pixel,Ground);
}

void ASnowfordController::GiveOrder(FVector2D Pixel,ECombatOrder Kind,TOptional<FVector> PressArea)
{
    auto* B=GetBattle();
    const auto* View=Cast<ASnowfordHUD>(GetHUD());
    if(!B || B->IsDeploying() || B->View().bFinished || !View || Orders.Selected.IsEmpty())return;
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
    Orders.NoticeUntil=B->View().Time+1.6f;
    if(Orders.bError)
    {
        Orders.Notice=Result==ECombatPlacement::Occupied?TEXT("空间不足，请选开阔处"):
            Result==ECombatPlacement::OffRoute?TEXT("无法到达，请重新选择"):TEXT("请选择可通行的地面");
        return;
    }
    Orders.Tool=EDeploymentControl::None;
    if(Kind==ECombatOrder::Auto)Orders.Notice=TEXT("已交还班组指挥");
    else if(Kind==ECombatOrder::Move)Orders.Notice=TEXT("谨慎移动，遇敌先隐蔽");
    else Orders.Notice=TEXT("清理目标区域并警戒");
}

bool ASnowfordController::HandleOrderInput(const FInputKeyEventArgs& P)
{
    // IsInputKeyDown is updated at the end of the input pass. Modifier
    // changes and a mouse press in the same frame need the actual event order.
    if(P.Key==EKeys::LeftControl || P.Key==EKeys::RightControl)
    {
        (P.Key==EKeys::LeftControl?Orders.bControlLeft:Orders.bControlRight)=P.Event!=IE_Released;
        return false;
    }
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
    auto* B=GetBattle();
    auto* View=Cast<ASnowfordHUD>(GetHUD());
    if(!B || !View || B->IsDeploying() || B->View().bFinished)return false;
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
            if(Orders.bLeft || Orders.Targeting())
            {
                CancelOrderGesture();
                return true;
            }
            Orders.OrbitMotion=0;
            Orders.bRight=!Orders.Selected.IsEmpty() && ReadPointer(Orders.RightAt)
                && !View->Pick(Orders.RightAt).IsPanel();
            Orders.RightArea.Reset();
            if(Orders.bRight)
            {
                const auto Hit=View->Pick(Orders.RightAt);
                if(Hit.Control==EDeploymentControl::Objective ||
                   (Hit.IsUnit() && B->View().Units.IsValidIndex(Hit.Id) &&
                    B->View().Units[Hit.Id].Team!=Orders.Team && B->View().Units[Hit.Id].Active()))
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
    if(!ReadPointer(Orders.Pointer))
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
        Orders.bWholeSquad=Orders.bControlLeft || Orders.bControlRight;
        Orders.Pressed=Hit;
        if(auto* Viewport=GetWorld()->GetGameViewport())Viewport->SetHideCursorDuringCapture(false);
        return true;
    }
    if(P.Event!=IE_Released || !Orders.bLeft)return true;

    if(Orders.Pressed.IsPanel())
    {
        if(Orders.Pressed==Hit)SetOrderTool(Hit.Control);
    }
    else if(Orders.Targeting())
    {
        if(!Hit.IsPanel())
        {
            if(Orders.TargetingRocket())TargetRocket(*B,true);
            else GiveOrder(Orders.Pointer,Orders.GroundOrder());
        }
    }
    else
    {
        Orders.NoticeUntil=0;
        if(!Orders.bAdd)Orders.Selected.Reset();
        if(Orders.IsBox())
        {
            for(const auto& F:B->View().Units)
                if(InSelectionBox(F.Id))Orders.Selected.AddUnique(F.Id);
        }
        else if(Hit.IsUnit() && B->CanCommand(Hit.Id,Orders.Team))
        {
            if(Orders.bWholeSquad)
            {
                const int32 Squad=B->View().Units[Hit.Id].Squad;
                for(const auto& F:B->View().Units)
                    if(F.Squad==Squad && B->CanCommand(F.Id,Orders.Team))Orders.Selected.AddUnique(F.Id);
            }
            else if(Orders.bAdd && Orders.Selected.Contains(Hit.Id))Orders.Selected.Remove(Hit.Id);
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
    if(!B || B->View().bFinished)
    {
        CancelOrderGesture();
        Orders={};
        return;
    }
    Orders.Selected.RemoveAll([&](int32 Id){return !B->CanCommand(Id,Orders.Team);});
    if((Orders.Targeting() && Orders.Selected.IsEmpty()) || (Orders.TargetingRocket() && Orders.Rockets(B->View().Units).Available<=0))
        CancelOrderGesture();
    Orders.bValidPointer=!bOrbit && ReadPointer(Orders.Pointer);
    if(!Orders.bValidPointer)
    {
        if(Orders.bLeft)CancelOrderGesture();
        return;
    }
    const auto* View=Cast<ASnowfordHUD>(GetHUD());
    const auto Hit=View?View->Pick(Orders.Pointer):FDeploymentTarget{};
    Orders.bOverPanel=Hit.IsPanel();
    CurrentMouseCursor=Hit.IsPanel() && Hit.Control!=EDeploymentControl::Panel?EMouseCursor::Hand:
        Orders.Targeting()?EMouseCursor::Crosshairs:EMouseCursor::Default;
}

// Use this frame's final camera for deprojection, and the updated combat
// anchors for both the decal and HUD.
void ASnowfordController::UpdateCameraManager(float DeltaSeconds)
{
    Super::UpdateCameraManager(DeltaSeconds);
    if(!IsLocalController())return;
    Orders.Preview.Reset();
    Orders.Rocket={};
    struct FOrderMarker {FVector Point,WallNormal;};
    TArray<FOrderMarker,TInlineAllocator<FCombatRoster::SquadSize>> Points;
    auto* B=GetBattle();
    const auto* View=Cast<ASnowfordHUD>(GetHUD());
    if(B && View && View->bShowHUD && !B->View().bFinished && !B->IsDeploying() && !Orders.Selected.IsEmpty())
    {
        if(Orders.Aiming() && Orders.TargetingRocket())TargetRocket(*B,false);
        else if(Orders.Aiming())
        {
            const auto Hit=View->Pick(Orders.Pointer);
            FVector Point;
            if(ResolveOrderTarget(*B,Orders.Pointer,Hit,Orders.GroundOrder(),Point)==ECombatPlacement::Clear)
            {
                FVector Ground;
                bool AroundObstacle=false;
                if(B->CheckOrderAnchor(Orders.GroundOrder(),Point,Ground,AroundObstacle)==ECombatPlacement::Clear)
                    Orders.Preview=Ground;
            }
        }
        for(int32 Id:Orders.Selected)
        {
            if(!B->CanCommand(Id,Orders.Team))continue;
            const auto Target=Orders.Destination(B->View().Units[Id]);
            if(Target.IsSet() && !Points.ContainsByPredicate([&](const auto& Item){return Item.Point==*Target;}))
                Points.Add({*Target,Orders.TargetWallNormal(B->View().Units[Id])});
        }
    }

    if(!OrderGroundMaterial)return;
    // Reuse a shallow, surface-aligned projection per distinct order. The controller
    // itself is hidden in game, so spawn world decals and release in EndPlay.
    const FVector Size(Orders.DecalHalfDepth,Orders.DecalHalfWidth,Orders.DecalHalfWidth);
    for(int32 I=0;I<Points.Num();++I)
    {
        const auto& Point=Points[I];
        const bool Wall=!Point.WallNormal.IsZero();
        const FRotator Rotation=Wall?(-Point.WallNormal).Rotation():FRotator(-90.,0.,0.);
        auto* Material=Wall?OrderWallMaterial.Get():OrderGroundMaterial.Get();
        if(!OrderDecals.IsValidIndex(I))OrderDecals.Add(nullptr);
        if(!IsValid(OrderDecals[I]))
        {
            UDecalComponent* Marker=UGameplayStatics::SpawnDecalAtLocation(
                this,Material,Size,Point.Point,Rotation);
            if(!Marker)continue;
            Marker->SetFadeScreenSize(0.f);
            OrderDecals[I]=Marker;
        }
        auto* Marker=OrderDecals[I].Get();
        if(Marker->GetDecalMaterial()!=Material)Marker->SetDecalMaterial(Material);
        if(Marker->GetComponentLocation()!=Point.Point || !Marker->GetComponentRotation().Equals(Rotation,.01))
            Marker->SetWorldLocationAndRotation(Point.Point,Rotation);
        Marker->SetVisibility(true);
    }
    for(int32 I=Points.Num();I<OrderDecals.Num();++I)
        if(IsValid(OrderDecals[I]))OrderDecals[I]->SetVisibility(false);
}
