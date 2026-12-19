#include "Snowford/SnowfordMode.h"

#if !UE_BUILD_SHIPPING
#include "Snowford/SnowfordHUD.h"
#include "Combat/CombatBattle.h"
#include "InputKeyEventArgs.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif

FVector2D ASnowfordHUD::TestPoint(FDeploymentTarget Target) const
{
    for(const auto& Region:Regions)
        if(Region.Target==Target)return Region.Rect.GetCenter();
    return FVector2D(-1,-1);
}

void ASnowfordController::CheckDeploymentInput()
{
    auto* B=GetBattle();
    auto* View=Cast<ASnowfordHUD>(GetHUD());
    if(!B || !View || B->Units.Num()!=14)return;
#if WITH_EDITOR
    if(DeploymentFrame<30 && FAssetCompilingManager::Get().GetNumRemainingAssets()!=0)return;
#endif
    int32 Width,Height;
    GetViewportSize(Width,Height);
    const int32 Frame=++DeploymentFrame;
    const FString Dir=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Support/Deployment"));
    const auto Shot=[&](const FString& Name)
    {
        if(!FScreenshotRequest::IsScreenshotRequested())
            FScreenshotRequest::RequestScreenshot(Dir/(Name+TEXT(".png")),false,false);
    };
    using Control=EDeploymentControl;
    const auto At=[&](Control Which,int32 Id=INDEX_NONE){return View->TestPoint({Which,Id});};
    const auto Key=[&](FKey Button,EInputEvent Event)
    {
        FInputKeyEventArgs P;
        P.Key=Button; P.Event=Event; P.AmountDepressed=Event==IE_Released?0.f:1.f;
        P.InputDevice=INPUTDEVICEID_NONE; P.ControllerId=0; P.NumSamples=1; P.DeltaTime=1.f/60.f;
        InputKey(P);
    };
    const auto Left=[&](bool Press){Key(EKeys::LeftMouseButton,Press?IE_Pressed:IE_Released);};
    const auto Click=[&](FVector2D Pos)
    {
        TestPointer=Pos; Left(true); Left(false);
    };
    const auto Check=[&](bool Expected,const TCHAR* What)
    {
        if(!Expected)
        {
            ++DeploymentFailures;
            UE_LOG(LogCombat,Error,TEXT("Deployment check %d: %s, pointer %s selected=%d result=%d"),
                Frame,What,*TestPointer.ToString(),Deployment.Selected,int32(Deployment.Placement));
        }
        else UE_LOG(LogCombat,Display,TEXT("Deployment passed: %s"),What);
    };
    const auto Project=[&](FVector Foot)
    {
        FVector2D Pt(-1,-1);
        ProjectWorldLocationToScreen(Foot,Pt,true);
        return Pt;
    };
    const auto BeginDrag=[&](Control Source,int32 Id,FVector2D To)
    {
        TestPointer=At(Source,Id);
        Left(true);
        TestPointer=To;
    };
    const auto Moved=[&](int32 Id)
    {
        const auto& F=B->Units[Id];
        return !F.Foot.Equals(TestFormation[Id],50.) && F.Foot==F.PreviousFoot
            && F.Foot.Equals(B->Figures[Id]->GetActorLocation(),1.);
    };
    // Optional demonstration, driven by the same clicks, drags and collision checks.
    if(bFilmDeployment)
    {
        const int32 T=Frame-60;
        if(T<0)return;
        const bool Audio=FParse::Param(FCommandLine::Get(),TEXT("CombatDeploymentSound"));
        const auto Slide=[&](int32 Begin,int32 End,FVector2D Target)
        {
            if(T<Begin || T>End)return;
            if(T==Begin)TestPosition=FVector(TestPointer,0.);
            TestPointer=FMath::Lerp(FVector2D(TestPosition),Target,
                FMath::SmoothStep(0.,1.,double(T-Begin)/(End-Begin)));
        };
        if(T==0)
        {
            IFileManager::Get().MakeDirectory(*(Dir/TEXT("Demo")),true);
            TestPointer=FVector2D(Width*.43,Height*.66);
        }
        Slide(26,68,At(Control::Soldier,3));
        if(T==72)Left(true);
        if(T==77)Left(false);
        if(T==122)Left(true);
        Slide(128,185,Project(FVector(-3240,0,16)));
        if(T==204)Left(false);
        Slide(240,278,FVector2D(Width*.49,Height*.33));
        if(T==283)Key(EKeys::Four,IE_Pressed);
        if(T==290)Key(EKeys::Four,IE_Released);
        Slide(321,365,At(Control::Roster,1));
        if(T==374)Left(true);
        Slide(383,435,Project(FVector(-296,-1800,41)));
        if(T==450)Left(false);
        Slide(470,525,At(Control::Roster,10));
        if(T==532)Left(true);
        Slide(542,595,Project(FVector(902,-1800,41)));
        if(T==613)Left(false);
        Slide(640,686,At(Control::Start));
        if(T==698)Left(true);
        if(T==708)
        {
            Check(B->Time==0 && B->IsInside(0,B->Units[1].Foot) && B->IsInside(0,B->Units[10].Foot)
                && FVector::Dist2D(B->Units[3].Foot,FVector(-3240,0,16))<80.,TEXT("film formation"));
            Left(false);
        }
#if WITH_EDITOR
        if(Audio && T==708)
        {
            RecordDir=Dir/TEXT("Demo");
            FrameCount=180;
            RecordOutput(true);
        }
        if(Audio && T==1068)RecordOutput(false);
#endif
        if(T>=708 && T<910)
            DesiredHeight=FMath::Lerp(3110.,1910.,FMath::SmoothStep(0.,1.,(T-708.)/200.));
        if(!Audio && T%2==0 && T<1068)Shot(FString::Printf(TEXT("Demo/Frame_%04d"),T/2));
        if(T>=1068 && !FScreenshotRequest::IsScreenshotRequested())
        {
            UE_LOG(LogCombat,Display,TEXT("Deployment film complete failures=%d"),DeploymentFailures);
            FPlatformMisc::RequestExit(false);
        }
        return;
    }
    const FVector Road(-3240,0,16.5),Hall(-310,-1800,41);
    if(Frame==1)IFileManager::Get().MakeDirectory(*Dir,true);
    if(Frame==25)
    {
        for(const auto& F:B->Units)TestFormation.Add(F.Foot);
        Check(B->IsDeploying() && B->Time==0 && !B->bFinished,TEXT("default entry"));
    }
    if(Frame<30)return;
    if(Frame==34)
    {
        bool Access=true;
        for(const auto& F:B->Units)
        {
            for(auto Source:{Control::Roster,Control::Soldier})
            {
                auto Pt=At(Source,F.Id);
                Access &= Pt.X>0 && Pt.Y>0 && View->Pick(Pt)==FDeploymentTarget{Source,F.Id};
            }
        }
        Check(Access,TEXT("all 14 roster slots and world labels clickable"));
        const float Scale=FMath::Min3(Width/1160.f,Height/620.f,FMath::Clamp(FMath::Min(Width/1536.f,Height/864.f),.86f,2.5f));
        Check(!View->Pick(FVector2D(Width*.5,66.*Scale)).IsPanel(),TEXT("top camera row removed"));
        TestPointer=FVector2D(Width*.56,Height*.64);
    }
    if(Frame==65)Shot(TEXT("Overview"));
    if(Frame==66)Click(Project(B->Units[7].Foot+FVector(0,0,72)));
    if(Frame==68)
    {
        Check(Deployment.Selected==7,TEXT("direct body selection"));
        Click(At(Control::Soldier,3));
    }
    if(Frame==72)
    {
        Check(Deployment.Selected==3 && B->Units[Deployment.Selected].Kit.IsHeavy(),TEXT("blue heavy selection"));
        Shot(TEXT("Heavy"));
    }
    if(Frame==74)BeginDrag(Control::Soldier,3,Project(Road));
    if(Frame==78)
    {
        Check(Deployment.bDragging && Moved(3) && !B->HasCustomDeployment(),TEXT("live preview without commit"));
        Shot(TEXT("Drag"));
    }
    if(Frame==80)Left(false);
    if(Frame==83)
    {
        // World units per pixel change with resolution and zoom. Verify that
        // the committed foot projects back to the exact cursor pixel.
        const auto Placed=Project(B->Units[3].Foot);
        Check(B->CanUndoDeployment() && Moved(3) && FMath::Abs(Placed.X-TestPointer.X)<=1.01
            && FMath::Abs(Placed.Y-TestPointer.Y)<=1.01,TEXT("accurate ground position"));
        TestPosition=B->Units[3].Foot;
        BeginDrag(Control::Roster,10,Project(TestPosition));
    }
    if(Frame==86)
    {
        Check(Deployment.Placement==ECombatPlacement::Occupied && !Moved(10),TEXT("reject overlap"));
        Shot(TEXT("Blocked"));
        Left(false);
    }
    if(Frame==88)BeginDrag(Control::Roster,10,Project(B->Zones[0].Center+FVector(0,0,1030)));
    if(Frame==90)
    {
        Check(Deployment.Placement!=ECombatPlacement::Clear && !Moved(10),TEXT("reject rooftop"));
        Left(false);
        BeginDrag(Control::Roster,10,At(Control::Start));
    }
    if(Frame==92)
    {
        Left(false);
        Check(B->IsDeploying() && !Moved(10),TEXT("drag across start never starts game"));
        BeginDrag(Control::Roster,10,Project(FVector(3500,0,0)));
    }
    if(Frame==94)
    {
        Check(Moved(10),TEXT("red preview"));
        Key(EKeys::RightMouseButton,IE_Pressed);
        Key(EKeys::RightMouseButton,IE_Released);
        Left(false);
        Check(!Moved(10) && !Deployment.bDragging,TEXT("right click rolls back"));
        BeginDrag(Control::Roster,10,Project(FVector(3500,0,0)));
    }
    if(Frame==96)
    {
        FlushPressedKeys();
        Check(!Moved(10) && !Deployment.bDragging,TEXT("focus loss rolls back"));
        Click(At(Control::Restore));
        Check(!B->HasCustomDeployment() && !Moved(3),TEXT("restore defaults"));
    }
    if(Frame==98)
    {
        Click(At(Control::Undo));
        Check(Moved(3) && B->Units[3].Foot==TestPosition,TEXT("restore can be undone"));
        Click(At(Control::Undo));
        Check(!Moved(3) && !B->CanUndoDeployment(),TEXT("undo history"));
        FVector Foot;
        Check(B->CheckDeployment(4,FVector(38000,0,0),Foot)!=ECombatPlacement::Clear,TEXT("reject outside route graph"));
        Key(EKeys::Four,IE_Pressed);
    }
    if(Frame==100)Key(EKeys::Four,IE_Released);
    if(Frame==116)BeginDrag(Control::Roster,10,Project(Hall));
    if(Frame==119)
    {
        Check(Moved(10) && B->IsInside(0,B->Units[10].Foot),TEXT("deploy into cutaway first floor"));
        Shot(TEXT("HallDrag"));
    }
    if(Frame==120)Left(false);
    if(Frame==124)
    {
        Check(Moved(10) && Deployment.Selected==10 && B->HasCustomDeployment(),TEXT("red heavy deployed"));
        TestPosition=B->Units[10].Foot;
        TestPointer=FVector2D(Width*.6,Height*.64);
    }
    if(Frame==139)Shot(TEXT("Interior"));
    if(Frame==140)Click(At(Control::Locate));
    if(Frame==152)
    {
        Check(EyeHeight==1860. && FVector::Dist2D(Pivot,TestPosition)<.01,TEXT("focus selected"));
        Shot(TEXT("Locate"));
    }
    if(Frame==154)Key(EKeys::Three,IE_Pressed);
    if(Frame==156)Key(EKeys::Three,IE_Released);
    if(Frame==168)
    {
        Check(EyeHeight==2410.,TEXT("square focus"));
        BeginDrag(Control::Roster,4,Project(FVector(-310,1780,14)));
        Left(false);
        Check(Moved(4) && B->IsInside(1,B->Units[4].Foot),TEXT("quick drag between frames"));
    }
    if(Frame==179)Shot(TEXT("Square"));
    if(Frame==180)Key(EKeys::Zero,IE_Pressed);
    if(Frame==182)Key(EKeys::Zero,IE_Released);
    if(Frame==191)
    {
        B->StepSimulation();
        Check(B->Time==0 && B->Shots.IsEmpty() && B->Projectiles.IsEmpty()
            && B->Score[0]==0 && B->Score[1]==0 && !B->Units.ContainsByPredicate([](const auto& F)
            {return F.Shots || F.Moving() || F.Health!=100 || F.Suppression || F.Ammo!=F.Kit.Capacity();}),
            TEXT("deployment freezes decisions, ammunition, scoring and clock"));
        TestFormation.Reset();
        for(const auto& F:B->Units)TestFormation.Add(F.Foot);
        TestPointer=At(Control::Start);
        Left(true);
    }
    if(Frame==193)
    {
        Left(false);
        Check(!B->IsDeploying() && B->Time==0 && B->Units[10].Foot==TestPosition,TEXT("start uses formation"));
        Check(B->PlaceSoldier(10,Road,true)!=ECombatPlacement::Clear && B->Units[10].Foot==TestPosition,
            TEXT("placement locked in combat"));
    }
    if(Frame==214)
    {
        Check(B->Time>0 && !B->IsDeploying() && At(Control::Start).X<0,TEXT("live simulation"));
        Shot(TEXT("Fight"));
    }
    if(Frame==225)Key(EKeys::BackSpace,IE_Pressed);
    if(Frame==226)Key(EKeys::BackSpace,IE_Released);
    if(Frame==233)
    {
        bool Restored=B->IsDeploying() && B->HasCustomDeployment() && B->Time==0;
        for(const auto& F:B->Units)Restored &= F.Foot==TestFormation[F.Id] && F.Foot==F.PreviousFoot;
        Check(Restored,TEXT("restart reuses confirmed positions"));
        Click(At(Control::Restore));
        Check(!B->HasCustomDeployment(),TEXT("defaults remain available after restart"));
    }
    // Check icon hit areas and capture a three-quarter view of the same deployment.
    if(Frame==239)
    {
        const auto Locate=At(Control::Locate);
        const float Scale=FMath::Min3(Width/1160.f,Height/620.f,FMath::Clamp(FMath::Min(Width/1536.f,Height/864.f),.86f,2.5f));
        TestPointer=Locate+FVector2D(-169,30)*Scale;
        Check(View->Pick(TestPointer).Control==Control::Panel,TEXT("status strip consumes clicks"));
    }
    if(Frame==243)Shot(TEXT("Attribute"));
    if(Frame==245)
    {
        FocusBattle(2);
        bFloorPlan=false;
        Pivot=FVector(240,-1330,0);
        EyeHeight=DesiredHeight=3700.;
        Look=FRotator(-49,-56,0);
        // Put two opposing soldiers into the cutaway for the final presentation frame.
        // Use real inventory cards and the actual player input path.
        TestPointer=FVector2D(-1,-1);
    }
    if(Frame==254)
    {
        // Check the real top-down and oblique rays separately. On this bearing
        // the sill blocks the right door, while the far tile strip is visible.
        BeginDrag(Control::Roster,10,Project(FVector(902,-1800,41)));
        Left(false);
        Check(Deployment.Placement==ECombatPlacement::Blocked && !B->IsInside(0,B->Units[10].Foot),
            TEXT("near wall rejects occluded floor"));
        BeginDrag(Control::Roster,1,Project(FVector(-312,-1800,41)));
        Left(false);
        for(double X:{1020.,1130.,780.,630.,470.,910.,1350.,1410.,1540.})
        {
            for(double Y:{-1860.,-1800.,-1760.,-1660.,-1550.,-2160.,-2280.})
            {
                const FVector Target(X,Y,41.);
                FVector Floor;
                if(B->CheckDeployment(10,Target,Floor)!=ECombatPlacement::Clear)continue;
                BeginDrag(Control::Roster,10,Project(Target));
                Left(false);
                if(B->IsInside(0,B->Units[10].Foot))break;
            }
            if(B->IsInside(0,B->Units[10].Foot))break;
        }
        TestPointer=FVector2D(-1,-1);
        Check(B->IsInside(0,B->Units[1].Foot) && B->IsInside(0,B->Units[10].Foot),
            TEXT("oblique camera deployment"));
    }
    if(Frame==335)Shot(TEXT("HallView"));
    if(Frame==336)
    {
        Click(At(Control::Restore));
        TestPointer=FVector2D(-1,-1);
        FocusBattle(1);
        Pivot=FVector(330,-50,0);
        EyeHeight=DesiredHeight=5020.;
        Look=FRotator(-46,-56,0);
    }
    if(Frame==425)Shot(TEXT("TownView"));
    if(Frame==426)
    {
        Pivot=FVector(-790,100,0);
        EyeHeight=DesiredHeight=2180.;
        Look=FRotator(-39,-32,0);
    }
    if(Frame==460)Shot(TEXT("StreetView"));
    if(Frame>=464 && !FScreenshotRequest::IsScreenshotRequested())
    {
        UE_LOG(LogCombat,Display,TEXT("Deployment checks complete %dx%d failures=%d"),Width,Height,DeploymentFailures);
        FPlatformMisc::RequestExit(false);
    }
}
#endif
