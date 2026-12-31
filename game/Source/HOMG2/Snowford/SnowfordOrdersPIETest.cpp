#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "Engine/GameViewportClient.h"
#include "Components/DecalComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Materials/MaterialInterface.h"
#include "Slate/SceneViewport.h"
#include "Widgets/SViewport.h"
#include "Tests/AutomationEditorCommon.h"
#include "InputKeyEventArgs.h"
#include "Snowford/SnowfordMode.h"
#include "Snowford/SnowfordHUD.h"
#include "Combat/CombatBattle.h"

namespace
{
class FVerifySnowfordOrders final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    double Deadline=FPlatformTime::Seconds()+105.;
    float Next=0,ViewReady=0;
    int32 Step=0,StrikeFrame=0;
    FVector Anchor=FVector::ZeroVector;
    FVector2D Corner=FVector2D::ZeroVector;
public:
    explicit FVerifySnowfordOrders(FAutomationTestBase& T):Test(T){}
    bool Update() override
    {
        if(FPlatformTime::Seconds()>Deadline)
        {
            Test.AddError(FString::Printf(TEXT("Command PIE timeout in step %d"),Step));
            return true;
        }
        UWorld* W=GEditor->PlayWorld;
        if(!W || !W->HasBegunPlay())return false;
        auto* PC=Cast<ASnowfordController>(W->GetFirstPlayerController());
        auto* B=PC?PC->GetBattle():nullptr;
        auto* HUD=PC?Cast<ASnowfordHUD>(PC->GetHUD()):nullptr;
        auto* Client=W->GetGameViewport();
        auto* VP=Client?Client->GetGameViewport():nullptr;
        if(!B || !HUD || !VP || !Client->GetGameViewportWidget().IsValid())return false;
        const bool RecordStrike=FParse::Param(FCommandLine::Get(),TEXT("SnowfordStrikeFrames"));
        const bool RecordWall=FParse::Param(FCommandLine::Get(),TEXT("SnowfordWallFrames"));
        if((RecordWall && Step>=34 && Step<=40) || (!RecordWall && RecordStrike && Step>=18 && Step<=27))
        {
            const auto Dir=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Support/Orders")/
                (RecordWall?TEXT("WallFrames"):TEXT("StrikeFrames")));
            if(StrikeFrame==0)IFileManager::Get().MakeDirectory(*Dir,true);
            FScreenshotRequest::RequestScreenshot(Dir/FString::Printf(TEXT("Strike_%05d.png"),StrikeFrame++),false,false);
        }
        if(Next>B->View().Time)return false;
        using Control=EDeploymentControl;
        const auto& State=PC->OrderState();
        const auto& G=Client->GetGameViewportWidget()->GetCachedGeometry();
        const FVector2D Size(VP->GetSizeXY());
        const auto Pointer=[&](FVector2D Pixel,FKey Button,EInputEvent Mode)
        {
            const auto P=G.LocalToAbsolute(FVector2D(G.GetLocalSize())*Pixel/Size);
            TSet<FKey> Held;
            if(Mode!=IE_Released)Held.Add(Button);
            FPointerEvent Event(0,P,P,Held,Button,0.f,FModifierKeysState());
            if(Mode==IE_Pressed)VP->OnMouseButtonDown(G,Event);
            else if(Mode==IE_Released)VP->OnMouseButtonUp(G,Event);
            else VP->OnMouseMove(G,Event);
        };
        const auto Click=[&](FVector2D Pixel,bool Right=false)
        {
            const FKey Button=Right?EKeys::RightMouseButton:EKeys::LeftMouseButton;
            Pointer(Pixel,Button,IE_Pressed);
            Pointer(Pixel,Button,IE_Released);
        };
        const auto Key=[&](FKey K,EInputEvent E,float Amount=1.f)
        {
            FInputKeyEventArgs P;
            P.Key=K;P.Event=E;P.AmountDepressed=Amount;P.InputDevice=INPUTDEVICEID_NONE;
            P.ControllerId=0;P.NumSamples=1;P.DeltaTime=1.f/60.f;
            PC->InputKey(P);
        };
        const auto Project=[&](FVector Point)
        {
            FVector2D P(-1,-1);
            PC->ProjectWorldLocationToScreen(Point,P,true);
            return P;
        };
        const auto At=[&](Control C,int32 Id=INDEX_NONE){return HUD->TestPoint({C,Id});};
        const auto Shot=[&](const TCHAR* Name)
        {
            if(RecordStrike || RecordWall || !FParse::Param(FCommandLine::Get(),TEXT("SnowfordPIEShots")))return;
            const auto Dir=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Support/Orders"));
            IFileManager::Get().MakeDirectory(*Dir,true);
            FScreenshotRequest::RequestScreenshot(Dir/(FString(Name)+TEXT(".png")),false,false);
        };
        const auto CheckMarker=[&](TOptional<FVector> Point,FVector WallNormal=FVector::ZeroVector)
        {
            TInlineComponentArray<UDecalComponent*> Decals(W->GetWorldSettings());
            int32 Count=0;
            for(const auto* D:Decals)
            {
                if(!D->IsVisible() || !D->GetDecalMaterial())continue;
                const FName Name=D->GetDecalMaterial()->GetFName();
                if(Name!=TEXT("M_OrderGround") && Name!=TEXT("M_OrderWall"))continue;
                ++Count;
                const bool Wall=!WallNormal.IsZero();
                Test.TestTrue(TEXT("Use the material for the target surface"),
                    Name==(Wall?TEXT("M_OrderWall"):TEXT("M_OrderGround")));
                Test.TestTrue(TEXT("Shallow projection against the surface, 250 cm outer diameter"),
                    D->GetForwardVector().Equals(Wall?-WallNormal:-FVector::UpVector,.001) &&
                    D->GetTransformIncludingDecalSize().GetScale3D().Equals(FVector(22.,150.,150.),.01)
                    && FMath::IsNearlyEqual(State.RingRadiusCm,125.));
                if(Point.IsSet())Test.TestTrue(TEXT("Decal follows the world order anchor"),
                    D->GetComponentLocation().Equals(*Point,.1));
            }
            Test.TestEqual(TEXT("One visible decal per distinct selected target"),Count,Point.IsSet()?1:0);
        };
        const auto Every=[&](ECombatOrder Type)
        {
            for(const auto& F:B->EditForTest().Units)
                if(F.Order.Kind!=(F.Team?ECombatOrder::Auto:Type))return false;
            return true;
        };
        switch(Step)
        {
        case 0:
            if(At(Control::Start).X<0)return false;
            Test.TestTrue(TEXT("No order during deployment"),
                B->IssueOrder(0,{1},ECombatOrder::Move,FVector::ZeroVector)!=ECombatPlacement::Clear);
            Click(At(Control::Start));
            Test.TestTrue(TEXT("Started"),!B->IsDeploying());
            break;
        case 1:
        {
            if(At(Control::Soldier,3).X<0)return false;
            Click(At(Control::Soldier,3));
            Test.TestTrue(TEXT("Single blue unit selected"),State.Selected==TArray<int32>{3});
            Click(At(Control::Soldier,9));
            Test.TestTrue(TEXT("Enemy is not selectable"),State.Selected.IsEmpty());
            FBox2D Bounds(ForceInit);
            for(const auto& F:B->EditForTest().Units)if(!F.Team)Bounds+=Project(F.Foot);
            Corner=Bounds.Max+FVector2D(19,20);
            Pointer(Bounds.Min-FVector2D(21,28),EKeys::LeftMouseButton,IE_Pressed);
            Pointer(Corner,EKeys::LeftMouseButton,IE_Axis);
            break;
        }
        case 2:
            Shot(TEXT("Box"));
            break;
        case 3:
            Pointer(Corner,EKeys::LeftMouseButton,IE_Released);
            Test.TestEqual(TEXT("Drag selects whole blue squad"),State.Selected.Num(),FCombatRoster::SquadSize);
            break;
        case 4:
        {
            Test.TestTrue(TEXT("Toolbar displayed"),At(Control::MoveOrder).X>0);
            Test.TestTrue(TEXT("Mixed squad also has single-strike control"),At(Control::RocketOrder).X>0);
            const FVector2D Point=Project(FVector(-3240,0,16));
            Click(Point,true);
            Test.TestTrue(TEXT("Right click move"),Every(ECombatOrder::Move));
            Anchor=B->EditForTest().Units[0].Order.Anchor;
            Test.TestTrue(TEXT("Ground point"),FVector::Dist2D(Anchor,FVector(-3240,0,16))<105.);
            for(int32 I=0;I<FCombatRoster::SquadSize;++I)for(int32 J=0;J<I;++J)
                Test.TestTrue(TEXT("Distinct positions"),FVector::Dist2D(B->EditForTest().Units[FCombatRoster::SoldierId(0,I)].Order.Slot,B->EditForTest().Units[FCombatRoster::SoldierId(0,J)].Order.Slot)>330.);
            Next=1.9f;
            break;
        }
        case 5:
            CheckMarker(Anchor);
            Shot(TEXT("Move"));
            Test.TestTrue(TEXT("Orders remain active during first contact"),Every(ECombatOrder::Move));
            Test.TestTrue(TEXT("Squad responds to move or danger"),
                B->EditForTest().Units.ContainsByPredicate([](const auto& F)
                {
                    return !F.Team && (F.Travel>80. || F.Pressure.bLocalDanger || F.Position.Valid());
                }));
            Next=B->View().Time+.3f;
            break;
        case 6:
        {
            const FVector2D Pixel=Project(FVector(3500,0,16));
            Pointer(Pixel,EKeys::RightMouseButton,IE_Pressed);
            Key(EKeys::MouseX,IE_Axis,20);
            Pointer(Pixel,EKeys::RightMouseButton,IE_Released);
            Test.TestTrue(TEXT("Camera rotation preserves order"),B->EditForTest().Units[0].Order.Anchor==Anchor);
            Click(At(Control::Objective,1),true);
            Test.TestTrue(TEXT("Right clicking the square orders seven distinct attack positions"),
                Every(ECombatOrder::Attack) && FVector::Dist2D(B->EditForTest().Units[0].Order.Anchor,B->View().Zones[1].Center)<5.);
            Click(At(Control::Objective,0),true);
            Test.TestTrue(TEXT("Attack the building from its marker"),
                Every(ECombatOrder::Attack) && FVector::Dist2D(B->EditForTest().Units[0].Order.Anchor,B->View().Zones[0].Center)<5.);
            Click(At(Control::AttackOrder));
            Test.TestTrue(TEXT("Attack tool armed"),State.Tool==Control::AttackOrder);
            Click(Pixel);
            Test.TestTrue(TEXT("Attack an area"),Every(ECombatOrder::Attack) && FVector::Dist2D(B->EditForTest().Units[0].Order.Anchor,FVector(3500,0,16))<110.);
            Next=B->View().Time+.32f;
            break;
        }
        case 7:
            CheckMarker(B->EditForTest().Units[0].Order.Anchor);
            Shot(TEXT("AttackArea"));
            Next=B->View().Time+.22f;
            break;
        case 8:
            Anchor=B->EditForTest().Units[10].Foot;
            Click(At(Control::Soldier,10),true);
            Test.TestTrue(TEXT("Clicking a red label orders an area attack at the clicked location"),
                Every(ECombatOrder::Attack) && FVector::Dist2D(B->EditForTest().Units[0].Order.Anchor,Anchor)<2.);
            Anchor=B->EditForTest().Units[0].Order.Anchor;
            Next=B->View().Time+.35f;
            break;
        case 9:
            CheckMarker(B->EditForTest().Units[0].Order.Anchor);
            Test.TestTrue(TEXT("The attack marker stays on the ground"),B->EditForTest().Units[0].Order.Anchor==Anchor);
            Shot(TEXT("Attack"));
            Next=B->View().Time+.26f;
            break;
        case 10:
        {
            const auto Old=B->EditForTest().Units[0].Order;
            Test.TestTrue(TEXT("Out of bounds order rejected"),
                B->IssueOrder(0,State.Selected,ECombatOrder::Move,FVector(48811.,0,0))!=ECombatPlacement::Clear &&
                B->EditForTest().Units[0].Order.Anchor==Old.Anchor && B->EditForTest().Units[0].Order.Slot==Old.Slot);
            Test.TestTrue(TEXT("Area survives subsequent decisions"),Every(ECombatOrder::Attack) && B->EditForTest().Units[0].Order.Anchor==Anchor);
            Click(At(Control::ReleaseOrder));
            Test.TestTrue(TEXT("AI control restored"),Every(ECombatOrder::Auto));
            Click(At(Control::MoveOrder));
            Click(Size*.5,true);
            Test.TestTrue(TEXT("Cancel placement"),!State.Targeting() && Every(ECombatOrder::Auto));
            Click(At(Control::Soldier,1));
            Test.TestTrue(TEXT("Switch to one member"),State.Selected==TArray<int32>{1});
            Key(EKeys::LeftControl,IE_Pressed);
            Click(At(Control::Soldier,1));
            Key(EKeys::LeftControl,IE_Released,0);
            TArray<int32> Peers;
            for(const auto& F:B->View().Units)
                if(F.Squad==B->View().Units[1].Squad && B->CanCommand(F.Id,0))Peers.Add(F.Id);
            Test.TestTrue(TEXT("Ctrl selects active squad members, including non-contiguous IDs"),State.Selected==Peers);
            Click(At(Control::Soldier,1));
            Key(EKeys::LeftShift,IE_Pressed);
            break;
        }
        case 11:
        {
            CheckMarker({});
            Click(At(Control::Soldier,3));
            Test.TestTrue(TEXT("Shift adds a soldier"),State.Selected==TArray<int32>({1,3}));
            Click(At(Control::Soldier,3));
            Test.TestTrue(TEXT("Shift toggles a member out"),State.Selected==TArray<int32>{1});
            Key(EKeys::LeftShift,IE_Released,0);
            Click(At(Control::MoveOrder));
            Pointer(Project(FVector(-4210,0,16)),EKeys::LeftMouseButton,IE_Axis);
            Next=B->View().Time+.15f;
            break;
        }
        case 12:
        {
            Test.TestTrue(TEXT("Preview snapped to the road before confirmation"),
                State.Preview.IsSet() && FVector::Dist(*State.Preview,FVector(-4210,0,16))<105.);
            CheckMarker(State.Preview);
            const auto Expected=State.Preview;
            Click(Project(FVector(-4210,0,16)));
            Test.TestTrue(TEXT("Preview and issued order agree"),Expected.IsSet() &&
                B->EditForTest().Units[1].Order.Anchor.Equals(*Expected,.1));
            Test.TestTrue(TEXT("Button + ground issues single move"),B->EditForTest().Units[1].Order.Kind==ECombatOrder::Move && !B->EditForTest().Units[0].Order.Active());
            Click(FVector2D(Size.X*.7,Size.Y*.78));
            Test.TestTrue(TEXT("Deselect hides lines but preserves order"),State.Selected.IsEmpty() && B->EditForTest().Units[1].Order.Active());
            break;
        }
        case 13:
        {
            CheckMarker({});
            Click(At(Control::Soldier,1));
            Key(EKeys::V,IE_Pressed);
            Key(EKeys::V,IE_Released,0);
            Test.TestTrue(TEXT("Keyboard releases order"),Every(ECombatOrder::Auto));
            Key(EKeys::X,IE_Pressed);
            Key(EKeys::X,IE_Released,0);
            Test.TestTrue(TEXT("Attack hotkey"),State.Tool==Control::AttackOrder);
            PC->FlushPressedKeys();
            Test.TestTrue(TEXT("Losing focus cancels targeting"),!State.Targeting());
            Key(EKeys::BackSpace,IE_Pressed);
            Next=0;
            break;
        }
        case 14:
            Key(EKeys::BackSpace,IE_Released,0);
            break;
        case 15:
        {
            Test.TestTrue(TEXT("No manual fire during deployment"),
                !B->IssueRocketStrike(0,{3},FVector(3400.,0.,16.)).Valid());
            if(!B->IsDeploying())return true;
            Test.TestTrue(TEXT("Clear off-road firing position for rocket targeting"),
                B->PlaceSoldier(3,FVector(-5600.,530.,0.),true)==ECombatPlacement::Clear);
            // UI frame time must not choose the dispersion of the regression
            // round. Replay the late click observed at simulation tick 29.
            if(!RecordStrike)B->SetActorTickEnabled(false);
            Click(At(Control::Start));
            // Leave time for testing cancel and selection changes before release.
            B->EditForTest().Units[3].NextThrow=30.f;
            break;
        }
        case 16:
            if(At(Control::Soldier,3).X<0)return false;
            Click(At(Control::Soldier,3));
            Test.TestTrue(TEXT("Heavy selected for support"),State.Selected==TArray<int32>{3});
            break;
        case 17:
        {
            const auto Button=At(Control::RocketOrder);
            Test.TestTrue(TEXT("Heavy has an RPG action"),Button.X>0);
            Click(Button);
            Test.TestTrue(TEXT("RPG button enters targeting"),State.TargetingRocket());
            Click(Project(B->EditForTest().Units[3].Foot+FVector(600.,0.,0.)));
            Test.TestTrue(TEXT("Too close stays in targeting and spends nothing"),
                State.TargetingRocket() && State.Rocket.Check==ERocketCheck::TooClose && !B->EditForTest().Units[3].Strike.Active());
            Click(Size*.5,true);
            Test.TestTrue(TEXT("Right click cancels designation without a move"),!State.Targeting() && Every(ECombatOrder::Auto));
            Click(Button);
            Corner=Project(FVector(3400.,0.,16.));
            Pointer(Corner,EKeys::LeftMouseButton,IE_Axis);
            break;
        }
        case 18:
        {
            Test.AddInfo(FString::Printf(TEXT("Rocket preview check=%d %.1fm at %.2fs"),
                int32(State.Rocket.Check),State.Rocket.Distance*.01,B->View().Time));
            Test.TestTrue(TEXT("Target and projected shooter available before spending"),
                State.Preview.IsSet() && State.Rocket.Shooter==3 && State.Rocket.Valid() &&
                FVector::Dist2D(*State.Preview,FVector(3400.,0.,16.))<110. && B->EditForTest().Units[3].Kit.Rounds==8);
            Anchor=State.Preview.Get(FVector::ZeroVector);
            CheckMarker(State.Preview);
            Shot(TEXT("RocketReach"));
            if(RecordStrike)Next=B->View().Time+.57f;
            break;
        }
        case 19:
            if(!RecordStrike)for(int I=0;I<5;++I)B->StepSimulation();
            Click(Corner);
            Test.TestTrue(TEXT("Confirm stores the preview, leaves AI in control and closes the tool"),
                !State.Targeting() && B->EditForTest().Units[3].Strike.Target==Anchor && Every(ECombatOrder::Auto));
            if(RecordStrike)Next=B->View().Time+.18f;
            else for(int I=0;I<22;++I)B->StepSimulation();
            break;
        case 20:
            CheckMarker(Anchor);
            Test.TestTrue(TEXT("Pending task provides an explicit cancel action"),At(Control::CancelRocket).X>0);
            Click(At(Control::CancelRocket));
            Test.TestTrue(TEXT("Cancel button clears only the pending rocket"),!B->EditForTest().Units[3].Strike.Active() && B->EditForTest().Units[3].Kit.Rounds==8);
            break;
        case 21:
            if(!RecordStrike)
            {
                for(int I=0;I<2;++I)B->StepSimulation();
                Test.TestEqual(TEXT("Ground designation is independent of render speed"),B->View().SimFrame,29);
            }
            Click(At(Control::RocketOrder));
            Click(Corner);
            B->SetActorTickEnabled(true);
            Click(At(Control::Soldier,1));
            Test.TestTrue(TEXT("Selection changes do not cancel a confirmed task"),
                State.Selected==TArray<int32>{1} && B->EditForTest().Units[3].Strike.Active());
            break;
        case 22:
            CheckMarker({});
            Test.TestTrue(TEXT("No rocket control for ordinary infantry"),
                At(Control::RocketOrder).X<0 && At(Control::CancelRocket).X<0);
            Click(At(Control::Soldier,3));
            Next=B->View().Time+.15f;
            break;
        case 23:
            CheckMarker(Anchor);
            Shot(TEXT("RocketQueued"));
            Next=B->View().Time+.1f;
            break;
        case 24:
            // Let the actual combat simulation pick the first safe moment.
            B->EditForTest().Units[3].NextThrow=0.f;
            break;
        case 25:
        {
            const auto& Gunner=B->EditForTest().Units[3];
            if(Gunner.Strike.Active() && B->View().Time<24.f && !B->View().bFinished)return false;
            Test.AddInfo(FString::Printf(TEXT("Live strike: %s at %.2fs, last release %.2f, stock %d"),
                Gunner.Label(),B->View().Time,Gunner.Strike.LastLaunch,Gunner.Kit.Rounds));
            Test.TestTrue(TEXT("Gunner released one player rocket through the live character socket"),
                Gunner.Strike.LastLaunch>0.f && Gunner.Kit.Rounds==7 && !Gunner.Strike.Active());
            Shot(TEXT("RocketLaunch"));
            Next=B->View().Time+.65f;
            break;
        }
        case 26:
            Shot(TEXT("RocketDone"));
            Next=B->View().Time+(RecordStrike?1.25f:.12f);
            break;
        case 27:
            Key(EKeys::BackSpace,IE_Pressed);
            Next=0;
            break;
        case 28:
            Key(EKeys::BackSpace,IE_Released,0);
            break;
        case 29:
        {
            Test.TestTrue(TEXT("Redeploy clears the strike and replenishes the launcher"),
                !B->EditForTest().Units[3].Strike.Active() && B->EditForTest().Units[3].Strike.LastLaunch<0 && B->EditForTest().Units[3].Kit.Rounds==8);
            B->RestoreDeployment();
            CheckMarker({});
            Test.TestTrue(TEXT("Round reset clears orders and gestures"),
                B->IsDeploying() && Every(ECombatOrder::Auto) && !State.bLeft && State.Selected.IsEmpty());
            // Run the actual fixed-clock decision loop, including the commander.
            // Isolate quiet travel from the exposed long sightline up the main
            // road. IntentPIE separately exercises moving into active fire.
            if(!B->IsDeploying())return true;
            for(int32 Id=0;Id<3;++Id)
                Test.TestTrue(TEXT("Move fixture deployment"),
                    B->PlaceSoldier(Id,FVector(-5600.-Id*570.,530.,0.),true)==ECombatPlacement::Clear);
            B->StartEncounter();
            for(auto& F:B->EditForTest().Units)
            {
                if(!F.Team)continue;
                F.Health=0;
                F.bDead=true;
            }
            auto& Observer=B->EditForTest().Units[7];
            Observer.Health=100;
            Observer.bDead=false;
            Observer.Foot=Observer.PreviousFoot=FVector(-296,-1800,41.);
            Observer.Action=ECombatAction::Recover;
            Observer.StopUntil=200.f;
            Test.TestTrue(TEXT("Three-member order accepted"),
                B->IssueOrder(0,{0,1,2},ECombatOrder::Move,FVector(-3800,0,16))==ECombatPlacement::Clear);
            B->SetFastForward(true);
            for(int32 Id=0;Id<3;++Id)
                Test.TestFalse(TEXT("Road order allocates an off-road slot"),B->SpectatorRoutes()->Road(B->View().Units[Id].Order.Slot));
            for(int32 Tick=0;Tick<80*B->ClockHz;++Tick)
            {
                B->StepSimulation();
                bool Arrived=true;
                for(int Id:{0,1,2})
                {
                    const auto& Mover=B->View().Units[Id];
                    Arrived&=Mover.Order.bArrived && Mover.AtCover() && !Mover.Moving();
                }
                if(Arrived)break;
            }
            int32 AtPositions=0;
            for(int32 Id=0;Id<3;++Id)
            {
                const auto& Unit=B->EditForTest().Units[Id];
                Test.AddInfo(FString::Printf(TEXT("Move %d: %.2fm from slot at %.1fs, travelled %.1fm, %s, active=%d"),
                    Id,FVector::Dist2D(Unit.Foot,Unit.Order.Slot)*.01,B->View().Time,Unit.Travel*.01,Unit.Label(),Unit.Active()));
                if(Unit.Active() && Unit.AtCover() && !Unit.Moving() && Unit.Order.bArrived && Unit.Order.Kind==ECombatOrder::Move &&
                    FVector::Dist2D(Unit.Foot,Unit.Order.Slot)<720.)++AtPositions;
            }
            Test.TestEqual(TEXT("Three soldiers reach their slots and guard the area"),AtPositions,3);
            for(auto& Enemy:B->EditForTest().Units)
            {
                if(Enemy.Team!=1)continue;
                Enemy.Health=100;
                Enemy.bDead=false;
                Enemy.StopUntil=0;
                Enemy.Action=ECombatAction::Look;
            }
            const auto Result=B->IssueOrder(0,{0,1,2},ECombatOrder::Attack,B->View().Zones[1].Center);
            Test.AddInfo(FString::Printf(TEXT("Monument attack order result=%d"),int32(Result)));
            Test.TestTrue(TEXT("Ground attack accepted after arrival"),Result==ECombatPlacement::Clear);
            const float OrderStart=B->View().Time;
            for(int32 Tick=0;Tick<18*B->ClockHz;++Tick)B->StepSimulation();
            int32 Fighting=0;
            for(int32 Id=0;Id<3;++Id)
            {
                const auto& Unit=B->EditForTest().Units[Id];
                Test.AddInfo(FString::Printf(TEXT("Attack %d: %.2fm remaining, %.2fs action=%s shots=%d order=%d target=%d active=%d"),
                    Id,FVector::Dist2D(Unit.Foot,B->View().Zones[1].Center)*.01,B->View().Time-OrderStart,
                    Unit.Label(),Unit.Shots,int32(Unit.Order.Kind),Unit.Target,Unit.Active()));
                if(Unit.Active() && Unit.LastHelped<OrderStart)
                {
                    Test.TestTrue(TEXT("Living members retain attack order"),Unit.Order.Attacking());
                    if(Unit.Order.Attacking() && (Unit.Target>=0 || Unit.Action==ECombatAction::Engage ||
                       Unit.Position.Valid() || Unit.HasRoute() || Unit.Shots>0 || B->AtOrderedPosition(Unit)))++Fighting;
                }
                else Test.TestFalse(TEXT("Down casualty releases attack order"),Unit.Order.Active());
            }
            Test.TestTrue(TEXT("Attack group attacks, uses cover or advances"),Fighting>=2);
            for(auto& Enemy:B->EditForTest().Units)if(Enemy.Team){Enemy.Health=0;Enemy.bDead=true;}
            B->StepSimulation();
            Test.TestTrue(TEXT("Finish releases the order and rejects additional input"),B->View().bFinished &&
                Every(ECombatOrder::Auto) && B->IssueOrder(0,{0},ECombatOrder::Move,FVector::ZeroVector)!=ECombatPlacement::Clear);
            B->SetFastForward(false);
            Key(EKeys::BackSpace,IE_Pressed);
            Next=0;
            break;
        }
        case 30:
            Key(EKeys::BackSpace,IE_Released,0);
            break;
        case 31:
        {
            if(!B->IsDeploying())return false;
            B->RestoreDeployment();
            // A known clear view from the square to a solid bay on the upper
            // facade. Hold the clock only while operating the actual viewport.
            Test.TestTrue(TEXT("Heavy deployed in the square"),
                B->PlaceSoldier(3,FVector(-790.,1760.,10.),true)==ECombatPlacement::Clear);
            B->SetActorTickEnabled(false);
            Click(At(Control::Start));
            Key(EKeys::Three,IE_Pressed);
            break;
        }
        case 32:
            Key(EKeys::Three,IE_Released,0);
            Pointer(Size*.5,EKeys::RightMouseButton,IE_Pressed);
            Key(EKeys::MouseY,IE_Axis,75.f);
            Key(EKeys::MouseWheelAxis,IE_Axis,-3.4f);
            ViewReady=W->GetTimeSeconds()+.95f;
            Pointer(Size*.5,EKeys::RightMouseButton,IE_Released);
            break;
        case 33:
            if(W->GetTimeSeconds()<ViewReady)return false;
            Click(At(Control::Soldier,3));
            Test.TestTrue(TEXT("Heavy selected at the square"),State.Selected==TArray<int32>{3});
            break;
        case 34:
            Click(At(Control::RocketOrder));
            Test.TestTrue(TEXT("Wall tool armed"),State.TargetingRocket());
            Corner=Project(FVector(-648.,-1111.,545.));
            Pointer(Corner,EKeys::LeftMouseButton,IE_Axis);
            ViewReady=W->GetTimeSeconds()+(RecordWall?1.3f:.18f);
            break;
        case 35:
        {
            if(W->GetTimeSeconds()<ViewReady)return false;
            Anchor=State.Preview.Get(FVector::ZeroVector);
            Test.AddInfo(FString::Printf(TEXT("Wall preview check=%d at %s normal %s gunner %s pixel %s"),
                int32(State.Rocket.Check),*Anchor.ToString(),*State.Rocket.WallNormal.ToString(),
                *B->EditForTest().Units[3].Foot.ToString(),*Corner.ToString()));
            Test.TestTrue(TEXT("Preview selects the visible second storey, without ground snapping"),
                State.TargetingRocket() && State.Rocket.Valid() && State.Rocket.WallNormal.Y>.95 &&
                Anchor.Equals(FVector(-648.,-1111.,545.),25.) && B->EditForTest().Units[3].Kit.Rounds==8);
            CheckMarker(State.Preview,State.Rocket.WallNormal);
            Shot(TEXT("WallReach"));
            ViewReady=W->GetTimeSeconds()+.14f;
            break;
        }
        case 36:
            if(W->GetTimeSeconds()<ViewReady)return false;
            Click(Corner);
            ViewReady=W->GetTimeSeconds()+(RecordWall?.48f:.15f);
            Test.TestTrue(TEXT("Click freezes the upper-storey wall point and leaves ordinary orders alone"),
                !State.Targeting() && B->EditForTest().Units[3].Strike.OnWall() &&
                B->EditForTest().Units[3].Strike.Target->Equals(Anchor,.1) && Every(ECombatOrder::Auto));
            break;
        case 37:
            if(W->GetTimeSeconds()<ViewReady)return false;
            CheckMarker(Anchor,B->EditForTest().Units[3].Strike.WallNormal);
            Shot(TEXT("WallQueued"));
            B->SetActorTickEnabled(true);
            break;
        case 38:
        {
            const auto& Gunner=B->EditForTest().Units[3];
            // The gunner starts in an open square. Allow time to reach a
            // real firing post, with the original upper-wall order intact.
            if(Gunner.Strike.Active() && B->View().Time<42.f && !B->View().bFinished)return false;
            Test.AddInfo(FString::Printf(TEXT("Launch check slot=%d pos=%s lane=%d covered=%d ready=%d action=%s"),
                Gunner.Position.Slot,*Gunner.Foot.ToString(),int(Gunner.Strike.Lane),
                Gunner.Position.Protects(*B->SpectatorRoutes(),Gunner.Foot,Anchor),Gunner.Position.bReady,Gunner.Label()));
            Test.TestTrue(TEXT("Single wall designation releases one rocket"),
                Gunner.Strike.LastLaunch>0.f && Gunner.Kit.Rounds==7 && !Gunner.Strike.Active());
            Next=B->View().Time+.36f;
            break;
        }
        case 39:
        {
            CheckMarker({});
            const auto* Impact=B->View().Blasts.FindByPredicate([&](const auto& Blast)
                {return Blast.Kind==ECombatPayload::RPG && Blast.Born>=B->EditForTest().Units[3].Strike.LastLaunch;});
            if(Impact)Test.AddInfo(FString::Printf(TEXT("Wall impact %s normal %s"),*Impact->Origin.ToString(),*Impact->Normal.ToString()));
            // A sphere can clip a window reveal. Its normal is then oblique,
            // even though the contact is on the selected facade and floor.
            Test.TestTrue(TEXT("Live projectile hits the actual upper wall"),Impact &&
                FMath::Abs(Impact->Normal.Z)<.3 && FMath::Abs(Impact->Origin.Y-Anchor.Y)<25. &&
                FMath::Abs(Impact->Origin.Z-Anchor.Z)<70.);
            Shot(TEXT("WallImpact"));
            if(!RecordWall)return true;
            Next=B->View().Time+1.85f;
            break;
        }
        case 40:
            Test.AddInfo(FString::Printf(TEXT("Wall capture: %d frames"),StrikeFrame));
            return true;
        }
        ++Step;
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnowfordOrdersTest,"HOMG2.Snowford.OrdersPIE",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FSnowfordOrdersTest::RunTest(const FString&)
{
    if(!GEditor || GEditor->PlayWorld)return false;
    if(!GEditor->GetEditorWorldContext().World()->GetMapName().EndsWith(TEXT("L_Snowford")))
    {
        ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Snowford/L_Snowford")));
    }
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(FVerifySnowfordOrders(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
