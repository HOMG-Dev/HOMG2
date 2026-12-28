#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "Tests/AutomationEditorCommon.h"
#include "InputKeyEventArgs.h"
#include "Snowford/SnowfordMode.h"
#include "Snowford/SnowfordDirectorAdapter.h"
#include "Combat/CombatBattle.h"
#include "Camera/CameraActor.h"
#include "Components/BoxComponent.h"
#include "Director/Photography.h"

namespace BattleLens
{
struct FThresholdPIE
{
    static bool CheckDepth(FAutomationTestBase& Test,ASnowfordController& Controller,const ACombatBattleSimulation& Battle)
    {
        const auto* Map=Battle.SpectatorRoutes();
        if(!Map || !Map->World)return false;
        FBattleDirector Cine;
        FStudio Studio;
        Studio.Stage.Mode.bMotion=Studio.Stage.Mode.bDepth=true;
        FSnowfordCameraHost Host(Controller);
        FSnowfordObservation Observation(Battle);
        FFrame Frame{Cine,Host,Observation,{},12.,Battle.View().Time,1./30.,16./9.,false,false,{}};
        FStudio::GatherCrowns(Frame);
        for(const auto& Unit:Battle.View().Units)Studio.Tracks[Unit.Id].Sample(Observation,Unit);
        for(const auto& First:Battle.View().Units)
        for(const auto& Second:Battle.View().Units)
        {
            const double Gap=FVector::Dist2D(First.Foot,Second.Foot);
            if(!First.Active() || !Second.Active() || Gap<2600. || Gap>23000.)continue;
            auto& Lead=Studio.Tracks[First.Id];
            const auto Near=Lead.Marks[1],Far=Studio.Tracks[Second.Id].Marks[1];
            Lead.Shot.Target=Second.Id;
            Lead.Shot.At=Frame.Time;
            for(double Edge:{.33,-.33,.23,-.23})
            for(double Elevation:{105.,196.,55.})
            {
                FPlan Trial;
                Trial.Choice=EChoice::Cut;
                Trial.Card=ECard::A03;
                Trial.Question.Primary=First.Id;
                Trial.Question.Secondary=Second.Id;
                Trial.Question.Destination=Far;
                Trial.Question.Event=EEvent::Fire;
                Trial.Question.Wanted=Actor|Relation;
                Trial.Blocking.From=First.Id;
                Trial.Blocking.To=Second.Id;
                Trial.Blocking.Order=EOrder::Pass;
                Trial.Blocking.bDepth=Trial.Blocking.bBridge=true;
                Trial.Pose=FStudio::DepthLens(Near,Far,First.Foot,Frame.Aspect,Edge,FMath::Max(1560.,Gap*.34),Elevation);
                const auto Eye=FStudio::Eye(Trial.Pose);
                if(Eye.Z-Map->Ground(Eye).Z<119. || !Studio.Safe(Frame,Eye,Eye) ||
                    !Studio.Read(Frame,Trial.Question,Trial.Pose,true).bValid || !Studio.DepthMove(Frame,Trial))continue;
                const auto& Path=Trial.Path;
                Test.TestTrue(TEXT("A depth slide holds the lens and hands over through a visible pair"),
                    Path.Staged() && Path.FitsKinematics() && Path.Blocking.bBridge && Path.Start.FOV==Path.End.FOV &&
                    Path.Distance>=.55 && Path.Distance<=1.13 && Path.Blocking.Form==EForm::Slide);
                Test.AddInfo(FString::Printf(TEXT("Director depth PIE: separation=%.2fm slide=%.2fm field=%.2f"),
                    Gap*.01,Path.Distance,Path.Start.FOV));
                return true;
            }
        }
        return false;
    }

    static bool Check(FAutomationTestBase& Test,ASnowfordController& Controller,const ACombatBattleSimulation& Battle)
    {
        const auto* Map=Battle.SpectatorRoutes();
        if(!Map || !Map->World)return false;
        FBattleDirector Cine;
        FStudio Studio;
        Studio.Stage.Mode.bMotion=Studio.Stage.Mode.bPassage=true;
        Studio.Edit.Read=5.;
        FSnowfordCameraHost Host(Controller);
        FSnowfordObservation Observation(Battle);
        FFrame Frame{Cine,Host,Observation,{},12.,Battle.View().Time,1./30.,16./9.,false,false,{}};
        FStudio::GatherCrowns(Frame);
        const auto Posts=[&](const FVector& Centre,const FVector& Heading,double Width)
        {
            auto* Fixture=Map->World->SpawnActor<AActor>();
            const auto Right=FVector::CrossProduct(FVector::UpVector,Heading);
            for(double Side:{-1.,1.})
            {
                auto* Pillar=NewObject<UBoxComponent>(Fixture);
                Pillar->InitBoxExtent(FVector(10.,60.,105.));
                Pillar->SetWorldLocationAndRotation(Centre+Right*Side*(60.+Width*.5),Heading.Rotation());
                Pillar->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
                Pillar->SetCollisionResponseToAllChannels(ECR_Ignore);
                Pillar->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
                Pillar->RegisterComponent();
            }
            return Fixture;
        };
        for(const auto& Unit:Battle.View().Units)Studio.Tracks[Unit.Id].Sample(Observation,Unit);
        for(const auto& Unit:Battle.View().Units)
        {
            if(!Unit.Active())continue;
            auto& Lead=Studio.Tracks[Unit.Id];
            FPlan Baseline;
            Baseline.Question.Id=1;
            Baseline.Question.Primary=Unit.Id;
            Baseline.Question.At=Battle.View().Time;
            Baseline.Question.Event=EEvent::Cross;
            Baseline.Question.bMoving=true;
            Baseline.Question.Wanted=Baseline.Gain=Actor;
            Baseline.Request.Choice=EChoice::Cut;
            for(double Angle:{0.,90.,180.,270.,45.,135.,225.,315.})
            {
                const auto Direction=FRotator(0.,Angle,0.).Vector();
                auto Exit=Lead.Marks[1]-Direction*680.;
                Exit.Z=Map->Ground(Exit).Z+177.;
                const auto Entry=Exit-Direction*345.;
                if(!Map->Sees(Entry,Lead.Marks[1]) || !Studio.ClearSegment(Frame,Entry,Exit,0.))continue;
                Lead.bLeaving=true;
                Lead.Fast=.8;
                Lead.TravelAxis=Direction.RotateAngleAxis(-4.,FVector::UpVector);
                Lead.Speed=Lead.TravelAxis*240.;
                auto* Wide=Posts(Exit-Direction*135.,Direction,174.);
                FPlan Result;
                const bool bFound=Studio.PortalRoute(Frame,Baseline,Result);
                Wide->Destroy();
                Lead.bLeaving=false;
                Lead.Speed=FVector::ZeroVector;
                if(!bFound || Result.Blocking.Form!=EForm::Passage)continue;
                auto& Route=Result.Path;
                const auto From=FStudio::Eye(Route.Start),To=FStudio::Eye(Route.End);
                const auto Along=(To-From).GetSafeNormal2D();
                Test.TestTrue(TEXT("A framed doorway preserves the subject and a safe ending"),
                    Route.Staged() && Route.FitsKinematics() && Route.Blocking.bFallback &&
                    Studio.ClearSegment(Frame,From,To,0.));
                auto* Slit=Posts((From+To)*.5,Along,12.);
                Test.TestTrue(TEXT("The line of sight still fits through the slit"),Map->Sees(From,To));
                Test.TestFalse(TEXT("The swept camera cannot pass through a slit"),
                    Studio.ClearSegment(Frame,From,To,0.));
                Test.TestFalse(TEXT("An obstructed track cannot be used after geometry changes"),
                    Studio.CheckPath(Frame,Route,Result.Question,0.,Route.Duration));
                Slit->Destroy();
                Test.TestTrue(TEXT("Removing the test obstruction restores clearance"),
                    Studio.ClearSegment(Frame,From,To,0.));
                Test.AddInfo(FString::Printf(TEXT("Director gate PIE: actor=%d distance=%.2fm time=%.2fs"),
                    Unit.Id,Route.Distance,Route.Duration));
                return true;
            }
        }
        return false;
    }
};
}

namespace
{
class FVerifySnowfordDirector final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    double Deadline=FPlatformTime::Seconds()+20.;
    double PhaseStarted=0.;
    double PhaseWorldStarted=0.;
    int32 Step=0;
    bool bRecordedInitialTakeover=false;
    bool bSawInitialMacro=false;
    FVector BeforeLocation=FVector::ZeroVector;
    FRotator BeforeRotation=FRotator::ZeroRotator;
    TWeakObjectPtr<AActor> SharedCamera;

    void Key(ASnowfordController& PC,FKey Button,EInputEvent Event,float Amount=1.f)
    {
        FInputKeyEventArgs P;
        P.Key=Button;
        P.Event=Event;
        P.AmountDepressed=Amount;
        P.InputDevice=INPUTDEVICEID_NONE;
        P.ControllerId=0;
        P.NumSamples=1;
        P.DeltaTime=1.f/60.f;
        PC.InputKey(P);
    }

public:
    explicit FVerifySnowfordDirector(FAutomationTestBase& InTest):Test(InTest){}

    bool Update() override
    {
        const double Now=FPlatformTime::Seconds();
        if(Now>Deadline)
        {
            Test.AddError(FString::Printf(TEXT("Director PIE timeout in step %d"),Step));
            return true;
        }

        UWorld* World=GEditor?GEditor->PlayWorld:nullptr;
        if(!World || !World->HasBegunPlay())return false;
        auto* PC=Cast<ASnowfordController>(World->GetFirstPlayerController());
        auto* Battle=PC?PC->GetBattle():nullptr;
        AActor* Camera=PC?PC->GetViewTarget():nullptr;
        if(!PC || !Battle || !Camera)return false;

        switch(Step)
        {
        case 0:
            Test.TestTrue(TEXT("A real Snowford corridor permits a two-layer move"),
                BattleLens::FThresholdPIE::CheckDepth(Test,*PC,*Battle));
            Test.TestTrue(TEXT("The staging solver can traverse a clear doorway in the Snowford world"),
                BattleLens::FThresholdPIE::Check(Test,*PC,*Battle));
            if(Battle->IsDeploying())Battle->StartEncounter();
            Key(*PC,EKeys::RightMouseButton,IE_Pressed);
            Key(*PC,EKeys::RightMouseButton,IE_Released,0.f);
            Test.TestFalse(TEXT("Recent manual input keeps the director idle"),PC->IsAutoDirectorActive());
            PhaseStarted=Now;
            PhaseWorldStarted=World->GetTimeSeconds();
            ++Step;
            break;

        case 1:
            if(!PC->IsAutoDirectorActive())return false;
            if(!bRecordedInitialTakeover)
            {
                bRecordedInitialTakeover=true;
                Test.TestTrue(TEXT("Director takes over after three idle seconds"),
                    World->GetTimeSeconds()-PhaseWorldStarted>=2.95);
            }
            if(!bSawInitialMacro)
            {
                FBattleDirectorDebug Opening;
                const bool bHasOpening=PC->GetDirectorDebug(Opening);
                bSawInitialMacro=bHasOpening && (PC->IsAutoDirectorShowingGlobal() ||
                    Opening.Story.Contains(TEXT("C01")) || Opening.Story.Contains(TEXT("C02")));
            }
            if(!bSawInitialMacro || Now-PhaseStarted<3.2)return false;
            Test.TestTrue(TEXT("Director introduces the battle with a macro composition"),bSawInitialMacro);
            Key(*PC,EKeys::MouseX,IE_Axis,12.f);
            PC->FlushPressedKeys();
            Test.TestTrue(TEXT("Cursor movement and focus cleanup do not reclaim the camera"),
                PC->IsAutoDirectorActive());
            if(FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorDebug")))
            {
                FBattleDirectorDebug View;
                Test.TestTrue(TEXT("Debug display available without trace"),PC->GetDirectorDebug(View));
                Test.TestFalse(TEXT("Director has a live story heading"),View.Story.IsEmpty());
                const int32 FirstPage=View.Page;
                const float Stamp=View.BattleTime;
                Key(*PC,EKeys::Insert,IE_Pressed);
                for(int32 Page=0;Page<FBattleDirectorDebug::PageCount;++Page)
                {
                    Key(*PC,EKeys::PageDown,IE_Pressed);
                    PC->GetDirectorDebug(View);
                    Test.TestEqual(TEXT("Navigation wraps through every page"),View.Page,
                        (FirstPage+Page+1)%FBattleDirectorDebug::PageCount);
                    Test.TestTrue(TEXT("Frozen details belong to one frame"),
                        View.bFrozen && View.BattleTime==Stamp && !View.Details.Lines.IsEmpty());
                }
                PC->SetDirectorScrollRange(5);
                Key(*PC,EKeys::Right,IE_Pressed);
                Key(*PC,EKeys::Down,IE_Pressed);
                PC->GetDirectorDebug(View);
                Test.TestEqual(TEXT("Scroll does not move the camera"),View.Scroll,3);
                Test.TestTrue(TEXT("Frozen panel can move off the subject"),View.bRight);
                Key(*PC,EKeys::Left,IE_Pressed);
                Key(*PC,EKeys::PageUp,IE_Pressed);
                Key(*PC,EKeys::End,IE_Pressed);
                PC->GetDirectorDebug(View);
                Test.TestTrue(TEXT("Compact mode retains the frozen heading"),View.bCompact && View.bFrozen && !View.Story.IsEmpty());
                Key(*PC,EKeys::End,IE_Pressed);
                Key(*PC,EKeys::Insert,IE_Pressed);
                PC->GetDirectorDebug(View);
                Test.TestTrue(TEXT("Unfreeze returns to live details without handoff"),
                    !View.bFrozen && View.Scroll==0 && PC->IsAutoDirectorActive());
                Key(*PC,EKeys::Insert,IE_Pressed);
            }
            BeforeLocation=Camera->GetActorLocation();
            BeforeRotation=Camera->GetActorRotation();
            SharedCamera=Camera;
            // Reclaim the rig without moving the mouse. A subsequent player
            // tick must also preserve the pose; InputKey alone cannot test that.
            Key(*PC,EKeys::RightMouseButton,IE_Pressed);
            Test.TestFalse(TEXT("Manual camera input immediately returns control"),PC->IsAutoDirectorActive());
            {
                FBattleDirectorDebug View;
                if(PC->GetDirectorDebug(View))
                    Test.TestTrue(TEXT("Manual handoff clears the frozen story"),!View.bFrozen && View.Story.IsEmpty());
            }
            Test.TestTrue(TEXT("Taking control preserves the current camera position"),
                Camera->GetActorLocation().Equals(BeforeLocation,.01));
            Test.TestTrue(TEXT("Taking control preserves the current camera rotation"),
                Camera->GetActorRotation().Equals(BeforeRotation,.01f));
            PhaseStarted=Now;
            ++Step;
            break;

        case 2:
            if(Now-PhaseStarted<.18)return false;
            Test.TestFalse(TEXT("Director stays idle while the player is orbiting"),PC->IsAutoDirectorActive());
            Test.TestTrue(TEXT("Player tick preserves camera position on handoff"),
                Camera->GetActorLocation().Equals(BeforeLocation,.1));
            Test.TestTrue(TEXT("Player tick preserves camera rotation on handoff"),
                Camera->GetActorRotation().Equals(BeforeRotation,.01f));
            Test.TestTrue(TEXT("Handoff keeps the same camera actor"),SharedCamera.Get()==Camera);
            Key(*PC,EKeys::MouseX,IE_Axis,12.f);
            PhaseStarted=Now;
            ++Step;
            break;

        case 3:
            if(Now-PhaseStarted<.18)return false;
            Test.TestTrue(TEXT("Mouse movement steers the same camera"),
                SharedCamera.Get()==Camera && !Camera->GetActorRotation().Equals(BeforeRotation,.5f));
            Key(*PC,EKeys::RightMouseButton,IE_Released,0.f);
            PhaseStarted=Now;
            ++Step;
            break;

        case 4:
            if(Now-PhaseStarted<3.2)return false;
            Test.TestTrue(TEXT("Director resumes after the player is idle again"),PC->IsAutoDirectorActive());
            return true;
        }

        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnowfordDirectorPIETest,"HOMG2.Snowford.DirectorPIE",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FSnowfordDirectorPIETest::RunTest(const FString&)
{
    if(!GEditor || GEditor->PlayWorld)return false;
    if(!GEditor->GetEditorWorldContext().World()->GetMapName().EndsWith(TEXT("L_Snowford")))
        ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Snowford/L_Snowford")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(FVerifySnowfordDirector(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnowfordDirectorMotionTest,"HOMG2.Snowford.DirectorMotion",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FSnowfordDirectorMotionTest::RunTest(const FString&)
{
    FBattleDirector Director;
    Director.Reset();
    Director.StartPose={FVector(100.,-900.,340.),FRotator(12.,175.,0.),1800.,4400.,62.f};
    Director.DesiredPose={FVector(-300.,700.,200.),FRotator(-24.,-171.,0.),1250.,3100.,52.f};
    Director.TargetPose=Director.DesiredPose;
    Director.Current.Kind=EBattleDirectorShot::Micro;

    for(const auto Move:{EBattleDirectorTransition::Smooth,EBattleDirectorTransition::Pan,
        EBattleDirectorTransition::Truck,EBattleDirectorTransition::Crane,
        EBattleDirectorTransition::OrbitArc,EBattleDirectorTransition::ActionMatch})
    {
        Director.Transition=Move;
        const auto First=Director.TransitionPose(.001f);
        const auto Last=Director.TransitionPose(.999f);
        TestTrue(TEXT("Transition begins at the previous camera position and aim"),
            Director.CameraLocation(First).Equals(Director.CameraLocation(Director.StartPose),.1) &&
                First.Look.Equals(Director.StartPose.Look,.01));
        TestTrue(TEXT("Transition settles to the chosen camera position and aim"),
            Director.CameraLocation(Last).Equals(Director.CameraLocation(Director.DesiredPose),.1) &&
                Last.Look.Equals(Director.DesiredPose.Look,.01));
        TestTrue(TEXT("Yaw crosses the wrap on the short side"),
            Director.AngleDistance(Director.TransitionPose(.5f).Look.Yaw,180.f)<5.);
    }
    const auto MotionStart=Director.ShotMotionPose(0.f,1.f);
    const auto MotionNext=Director.ShotMotionPose(.001f,1.f);
    const auto MotionMid=Director.ShotMotionPose(.5f,1.f);
    TestTrue(TEXT("Hold movement begins from the transition endpoint"),
        Director.CameraLocation(MotionStart).Equals(Director.CameraLocation(Director.DesiredPose),.01) &&
            MotionStart.Look.Equals(Director.DesiredPose.Look,.01));
    TestTrue(TEXT("Hold movement eases in without switching aim"),
        Director.CameraLocation(MotionNext).Equals(Director.CameraLocation(MotionStart),.1) &&
            MotionNext.Look.Equals(MotionStart.Look,.01));
    TestFalse(TEXT("Hold movement changes the actual camera position"),
        Director.CameraLocation(MotionMid).Equals(Director.CameraLocation(MotionStart),25.));
    Director.TransitionDuration=1.6f;
    Director.EntryVelocity.Travel=FVector(72.,-25.,8.);
    Director.EntryVelocity.Aim=FVector(2.,-3.,0.);
    Director.EntryAcceleration.Travel=FVector(14.,0.,0.);
    Director.ExitVelocity.Travel=FVector(0.,138.,0.);
    constexpr float Sample=.0005f;
    const auto Opening=Director.TransitionPose(Sample);
    const auto Closing=Director.TransitionPose(1.f-Sample);
    TestTrue(TEXT("A transfer inherits the previous velocity in world space"),
        ((Director.CameraLocation(Opening)-Director.CameraLocation(Director.StartPose))/
        (Sample*Director.TransitionDuration)).Equals(Director.EntryVelocity.Travel,.1));
    TestTrue(TEXT("A transfer inherits the previous angular velocity through the wrap"),
        ((Director.LensAngles(Opening)-Director.LensAngles(Director.StartPose))/
        (Sample*Director.TransitionDuration)).Equals(Director.EntryVelocity.Aim,.04));
    TestTrue(TEXT("A moving subject can be tracked immediately on arrival"),
        ((Director.CameraLocation(Director.DesiredPose)-Director.CameraLocation(Closing))/
        (Sample*Director.TransitionDuration)).Equals(Director.ExitVelocity.Travel,.1));
    Director.StopMotion();
    TestTrue(TEXT("Cuts clear both ends of a move"),
        Director.EntryVelocity.Travel.IsZero() && Director.EntryAcceleration.Travel.IsZero() &&
        Director.ExitVelocity.Travel.IsZero() && Director.SubjectVelocity.IsZero());

    for(int32 FPS:{15,30,60,165})
    {
        FBattleDirector Clock;
        float Covered=0.f;
        for(int32 I=0;I<2*FPS;++I)
        {
            if(I==FPS)Clock.StopMotion(); // a cut should not erase the measured cadence
            Covered+=Clock.MotionStep(1.f/FPS);
        }
        TestTrue(TEXT("Normal play keeps the authored two-second move"),FMath::Abs(Covered-2.f)<.04f);
        Clock.StopMotion();
        TestTrue(TEXT("A moving cut after a long hold inherits the established frame interval"),
            FMath::Abs(Clock.MotionStep(1.f/FPS)-1.f/FPS)<.00001f);
        const float Hitch=Clock.MotionStep(.28f);
        TestTrue(TEXT("A single hitch is bounded even at a low frame rate"),Hitch<=1.f/12.f);
        if(FPS>=30)TestTrue(TEXT("Fast playback rejects a one-frame hitch"),Hitch<=.05001f);
        Clock.MarkPlayerActivity(15.);
        TestTrue(TEXT("A new spectator session forgets the old cadence"),Clock.MotionStep(.28f)<=.05001f);
    }

    auto TrackAtRate=[&](int32 Rate)
    {
        FBattleDirector Tracker;
        Tracker.Reset();
        Tracker.Current.Kind=EBattleDirectorShot::Micro;
        Tracker.Current.bSingleSubject=true;
        auto Applied=Director.StartPose;
        double PeakDelta=0.;
        double PeakTurnDelta=0.;
        for(int32 I=0;I<Rate*2;++I)
        {
            auto Goal=Director.StartPose;
            Goal.Pivot+=FVector(0.,I<Rate?540.:-220.,0.);
            Goal.Look.Yaw=I<Rate?-177.:170.;
            const auto Last=Tracker.Velocity;
            Applied=Tracker.DampMotion(Applied,Goal,1.f/Rate);
            PeakDelta=FMath::Max(PeakDelta,(Tracker.Velocity.Travel-Last.Travel).Size()*Rate);
            PeakTurnDelta=FMath::Max(PeakTurnDelta,(Tracker.Velocity.Aim-Last.Aim).Size()*Rate);
        }
        TestTrue(TEXT("Sudden changes in movement retain bounded acceleration"),PeakDelta<=921.);
        TestTrue(TEXT("Aim reversal takes place without a one-frame whip"),PeakTurnDelta<=69.);
        TestEqual(TEXT("Ordinary tracking does not pump the lens"),Applied.FOV,Director.StartPose.FOV);
        Tracker.MarkPlayerActivity(12.);
        TestTrue(TEXT("Reclaiming the camera clears stored acceleration"),
            Tracker.Velocity.Travel.IsZero() && Tracker.Acceleration.Aim.IsZero());
        return Director.CameraLocation(Applied);
    };
    const FVector At30=TrackAtRate(30);
    const FVector At60=TrackAtRate(60);
    const FVector At165=TrackAtRate(165);
    TestTrue(TEXT("Tracking has the same response across frame rates"),
        At30.Equals(At60,2.) && At30.Equals(At165,3.));

    Director.bHasShot=true;
    Director.Current.Kind=EBattleDirectorShot::Result;
    Director.Current.Key=1;
    FBattleDirector::FCandidate Wide;
    Wide.Key=2;
    TestFalse(TEXT("Completed battle does not cycle away from the result"),Director.ShouldSwitch(Wide,45.));
    Director.bActive=true;
    Director.Current.Kind=EBattleDirectorShot::OverShoulder;
    Director.Current.Primary=8;
    Director.Current.Secondary=3;
    Director.bQuickShot=true;
    Director.QuickShotCount=2;
    const auto Shoulder=Director.DescribeShot();
    TestEqual(TEXT("Debug view uses the filmed soldier"),Shoulder.Primary,8);
    TestEqual(TEXT("Debug view keeps the opponent separate"),Shoulder.Secondary,3);
    TestEqual(TEXT("Debug view shows the active cut"),Shoulder.QuickIndex,2);
    Director.EndQuickSequence(46.);
    Director.Current.Kind=EBattleDirectorShot::Ordnance;
    Director.Current.bRocket=true;
    Director.Current.Stage=1;
    const auto Preparing=Director.DescribeShot();
    Director.bSawRelease=true;
    TestNotEqual(TEXT("Debug text distinguishes wind-up and release"),
        FString(Preparing.Move),FString(Director.DescribeShot().Move));
    Director.Current.Stage=2;
    const auto Flight=Director.DescribeShot();
    Director.Current.Stage=3;
    TestNotEqual(TEXT("An impact changes debug text without a new angle"),
        FString(Flight.Move),FString(Director.DescribeShot().Move));
    Director.MarkPlayerActivity(47.);
    const auto Manual=Director.DescribeShot();
    TestTrue(TEXT("Handoff clears the debug subjects"),
        Manual.Primary==INDEX_NONE && Manual.Secondary==INDEX_NONE && Manual.QuickIndex==0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnowfordDirectorEditorialTest,"HOMG2.Snowford.DirectorEditorial",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FSnowfordDirectorEditorialTest::RunTest(const FString&)
{
    using EKind=EBattleDirectorShot;
    using FShot=FBattleDirector::FCandidate;
    FBattleDirector D;
    D.Reset();
    FShot First;
    First.Kind=EKind::Micro;
    First.Intent=FBattleDirector::EIntent::Act;
    First.Primary=0;
    First.Secondary=1;
    First.Key=1;
    D.CommitThread(First,1.);
    FShot Other=First;
    Other.Primary=2;
    Other.Secondary=3;
    Other.Key=2;
    TestFalse(TEXT("Same street is not evidence of the same exchange"),D.ContinuesEditorialThread(Other,2.));
    D.CommitThread(Other,2.);
    TestEqual(TEXT("New exchange replaces both roles"),D.EditorialThreadPrimary,2);
    TestEqual(TEXT("Opponent is from the new exchange"),D.EditorialThreadSecondary,3);
    TestFalse(TEXT("A former subject no longer connects unrelated action"),D.ContinuesEditorialThread(First,2.1));
    FShot Wide;
    const int32 Id=D.EditorialThread;
    D.CommitThread(Wide,2.2);
    TestEqual(TEXT("Wide insert preserves thread"),D.EditorialThread,Id);
    TestFalse(TEXT("An old target key expires"),D.ContinuesEditorialThread(Other,20.));
    D.MarkPlayerActivity(3.);
    D.CommitThread(First,6.1);
    TestTrue(TEXT("A handoff cannot reuse the previous thread number"),D.EditorialThread>Id);
    D.Current=First;
    D.bHasShot=true;
    TArray<FCombatFighter> Units;
    Units.SetNum(4);
    for(int32 I=0;I<Units.Num();++I)
    {
        Units[I].Id=I;
        Units[I].Team=I%2;
        Units[I].Foot=FVector(I%2*18000.,I/2*150.,0.);
    }
    Units[1].RecordIncoming(0,6.f,true);
    Units[3].RecordIncoming(2,6.f,false);
    Units[0].Move=FVector(280.,0.,0.);
    D.UpdateContacts(Units,6.1f);
    TestEqual(TEXT("Parallel fire lanes remain distinct"),D.Contacts.Num(),2);
    auto* Lane=D.FindContact(1,0);
    if(!TestNotNull(TEXT("Incoming fire links back to the real shooter"),Lane))return false;
    TestTrue(TEXT("Approach and rising fire are detected"),Lane->Closing>0.f && Lane->Trend>0.f);
    FShot Reply=First;
    Reply.Key=3;
    Reply.Primary=1;
    Reply.Secondary=0;
    Reply.bFreshAction=true;
    const auto NearBank=D.PoseFromCameraAndFocus(FVector(1000.,390.,400.),Units[0].Foot,52.f);
    Reply.Pose=D.PoseFromCameraAndFocus(FVector(5000.,-1947.,3400.),Units[1].Foot,55.f);
    TestTrue(TEXT("Reversing the roles cannot hide a cut across the lane"),
        D.CrossesAxis(Units,First,Reply,NearBank));
    TestFalse(TEXT("An unrelated lane has no shared screen axis"),
        D.CrossesAxis(Units,Other,Reply,NearBank));
    Reply.Pose=D.PoseFromCameraAndFocus(FVector(5000.,1947.,3400.),Units[1].Foot,55.f);
    TestFalse(TEXT("A reply on the established side is allowed"),
        D.CrossesAxis(Units,First,Reply,NearBank));
    FShot Windup=Reply;
    Windup.Kind=EKind::Ordnance;
    Windup.Stage=1;
    Windup.Pose=D.MakeGrenadeThrowPose(Units[1],Units[0].Foot,0);
    const bool bFirstShoulderCrosses=D.CrossesAxis(Units,First,Windup,NearBank);
    Windup.Pose=D.MakeGrenadeThrowPose(Units[1],Units[0].Foot,uint64(1)<<32);
    TestTrue(TEXT("A throw across an established lane has a same-side shoulder"),
        bFirstShoulderCrosses!=D.CrossesAxis(Units,First,Windup,NearBank));
    TestFalse(TEXT("Unseen action does not authorize a reply"),D.IsReply(Units,Reply,6.1f));
    D.ObserveEvidence(6.1f,.45f,true,true,true,false);
    TestFalse(TEXT("A single hitch is not a read"),D.Viewer.bReadPair);
    D.RecordCut(6.2);
    for(int32 I=0;I<8;++I)D.ObserveEvidence(6.3f,.033f,true,false,false,false);
    TestTrue(TEXT("A real hit can bridge the two ends of a distant lane"),D.IsReply(Units,Reply,6.3f));
    TestFalse(TEXT("The hidden opponent was not established"),D.Viewer.bReadPair);
    TestFalse(TEXT("A hidden outcome remains unresolved"),D.Viewer.bReadOutcome);
    TestFalse(TEXT("A stale hit cannot authorize a reply"),D.IsReply(Units,Reply,9.f));
    for(int32 I=0;I<8;++I)D.ObserveEvidence(6.6f,.033f,true,true,true,true);
    TestTrue(TEXT("Both roles visible long enough establish geography"),D.Viewer.bReadPair && Lane->LastRead>=6.6f);
    TestTrue(TEXT("Visible reaction closes the beat"),D.Viewer.bReadOutcome);
    {
        FBattleDirector Debug;
        Debug.Reset();
        Debug.bDebug=Debug.bActive=Debug.bHasShot=true;
        Debug.Current=First;
        Debug.TraceShotIndex=1;
        Debug.CommitThread(First,1.);
        Debug.RecordDebugBeat(1.f);
        Debug.RecordDebugBeat(1.1f);
        TestEqual(TEXT("Unchanged frames do not flood the timeline"),Debug.Diagnostics.Timeline.Num(),1);
        Debug.Current.Stage=1;
        Debug.Current.Kind=EKind::Ordnance;
        Debug.Current.Intent=FBattleDirector::EIntent::Anticipate;
        Debug.RecordDebugBeat(1.2f);
        Debug.bSawRelease=true;
        Debug.RecordDebugBeat(1.3f);
        TestEqual(TEXT("A release is recorded even without a cut"),Debug.Diagnostics.Timeline.Num(),3);
        TestEqual(TEXT("Debug roster resolves blue heavy"),Debug.SoldierName(14),FString(TEXT("蓝8")));
        TestEqual(TEXT("Debug roster resolves red heavy"),Debug.SoldierName(15),FString(TEXT("红8")));
        TArray<FBattleDirector::FRank> Ranks;
        Ranks.SetNum(2);
        const auto Ranked=D.SelectBest(7.,{First,Other},&Ranks);
        TestEqual(TEXT("Showing scores does not change the winning shot"),Ranked.Key,D.SelectBest(7.,{First,Other}).Key);
        const auto& Rank=Ranks[0];
        TestTrue(TEXT("Score components reconcile with the selection"),
            Rank.Score.IsSet() && FMath::IsNearlyEqual(First.Score+Rank.Pace+Rank.Story+Rank.Space-Rank.Repeat,Rank.Score.GetValue(),.001f));
        Debug.MarkPlayerActivity(2.);
        TestTrue(TEXT("Old timeline is not reused after handoff"),Debug.Diagnostics.Timeline.IsEmpty());
    }
    D.UpdateContacts(Units,10.f);
    TestTrue(TEXT("Quiet lanes expire"),D.Contacts.IsEmpty());
    D.bQuickShot=true;
    Other.bFreshAction=true;
    Other.Score=145.f;
    TestFalse(TEXT("Quick cuts cannot jump to unrelated action nearby"),D.FindQuickCut({Other},10.).bValid);
    FShot Rocket=Other;
    Rocket.Kind=EKind::Ordnance;
    Rocket.Stage=1;
    D.CommitThread(Rocket,10.);
    const int32 LaunchThread=D.EditorialThread;
    Rocket.Stage=3;
    Rocket.Secondary=INDEX_NONE;
    D.CommitThread(Rocket,11.);
    TestEqual(TEXT("A miss belongs to the launch"),D.EditorialThread,LaunchThread);
    TestEqual(TEXT("A miss forgets the intended victim"),D.EditorialThreadSecondary,INDEX_NONE);
    FBattleDirector Impact;
    Impact.Current=Rocket;
    Impact.ShotStarted=Impact.LastCut=11.;
    Impact.ShotMotionDuration=1.15f;
    for(int32 Frame=0;Frame<8;++Frame)Impact.ObserveEvidence(11.25f,.033f,true,false,false,true);
    TestTrue(TEXT("The distant launcher is visible after a miss"),Impact.Viewer.Saw(Rocket.Primary));
    TestTrue(TEXT("A miss still shows the initial blast"),Impact.ShouldHoldImpact(12.));
    TestFalse(TEXT("The launcher cannot prolong an empty impact"),Impact.ShouldHoldImpact(12.2));
    Impact.Current.bImpactSubject=true;
    Impact.Current.Secondary=3;
    Impact.Viewer={};
    Impact.ShotMotionDuration=2.15f;
    TestFalse(TEXT("An unseen victim cannot extend a visible explosion"),
        Impact.ShouldHoldImpact(12.8));
    for(int32 Frame=0;Frame<8;++Frame)Impact.ObserveEvidence(11.25f,.033f,false,true,false,true);
    TestTrue(TEXT("The readable victim can finish the reaction"),Impact.ShouldHoldImpact(13.3));
    Impact.ObserveEvidence(12.4f,.42f,false,false,false,false);
    TestTrue(TEXT("One long frame cannot end a visible reaction"),Impact.ShouldHoldImpact(12.4));
    Impact.ObserveEvidence(12.45f,.05f,false,true,false,true);
    TestEqual(TEXT("A recovered reaction clears the gap"),Impact.Viewer.ReactionGap,0.f);
    for(int32 Frame=0;Frame<5;++Frame)Impact.ObserveEvidence(12.6f,.033f,false,false,false,false);
    TestFalse(TEXT("The blast alone cannot hold after the victim exits"),Impact.ShouldHoldImpact(12.6));
    FShot Rescue=First;
    Rescue.Kind=EKind::Rescue;
    Rescue.Key=18;
    Rescue.bReturn=true;
    D.History.Add({Rescue.Key,8.,Rescue.Focus,INDEX_NONE,Id});
    D.CommitThread(Rescue,11.5);
    TestEqual(TEXT("An interrupted rescue keeps its own thread on return"),D.EditorialThread,Id);
    D.bQuickShot=false;
    D.ShotStarted=10.;
    D.LastCut=10.;
    D.PreviousCut=4.;
    D.Viewer.VisibleA=D.Current.Primary;
    TestTrue(TEXT("A rare release can be considered after a settled portrait"),D.CanFilmPreparation(11.1));
    D.PreviousCut=8.;
    TestFalse(TEXT("The short route is closed after two recent cuts"),D.CanFilmPreparation(11.1));
    FBattleDirectorPose Reaction;
    Reaction.FOV=64.f;
    const FVector Origin=D.CameraLocation(Reaction);
    const FVector FarBody=Origin+Reaction.Look.Vector()*13092.;
    TestFalse(TEXT("A distant silhouette is not a readable reaction"),
        D.DetailInRange(Reaction,FarBody,D.ReactionHalfWidth));
    TestTrue(TEXT("A nearby reaction has enough image area"),
        D.DetailInRange(Reaction,Origin+Reaction.Look.Vector()*2300.,D.ReactionHalfWidth));
    TestFalse(TEXT("A subject behind the lens cannot be read"),
        D.DetailInRange(Reaction,Origin-Reaction.Look.Vector()*2300.,D.ReactionHalfWidth));
    Reaction.FOV=18.f;
    TestTrue(TEXT("A long lens can resolve the same distant subject"),
        D.DetailInRange(Reaction,FarBody,D.ReactionHalfWidth));
    const FVector Thrower(-483.,2255.,110.);
    const auto LaneView=D.PoseFromCameraAndFocus(FVector(1540.,1295.,1977.),Thrower,59.f);
    TestTrue(TEXT("A firing lane can show where the soldier is"),
        D.DetailInRange(LaneView,Thrower,D.ReactionHalfWidth));
    TestFalse(TEXT("Retaining one fighter in a wide view does not show the throw"),
        D.DetailInRange(LaneView,Thrower,D.WindupHalfWidth));
    const auto ThrowView=D.PoseFromCameraAndFocus(FVector(-177.,2468.,195.),Thrower,54.f);
    TestTrue(TEXT("The shoulder view resolves the throwing motion"),
        D.DetailInRange(ThrowView,Thrower,D.WindupHalfWidth));
    const FVector Wind(117.,-57.,0.);
    FCombatBlast Plume;
    Plume.Kind=ECombatPayload::RPG;
    Plume.Owner=14;
    Plume.StoryStamp=68.5f;
    Plume.Origin=FVector(10717.,-814.,6.);
    const FVector StreetLens(11424.,-896.,291.);
    const FVector BehindBurst(10578.,-1227.,90.);
    TestFalse(TEXT("The initial flash has not filled the street"),
        D.PlumeBlocks(Plume,.1,Wind,StreetLens,BehindBurst));
    TestFalse(TEXT("A victim at the edge is still visible just after impact"),
        D.PlumeBlocks(Plume,.27,Wind,StreetLens,BehindBurst));
    TestTrue(TEXT("The expanding cloud hides the far side of the street"),
        D.PlumeBlocks(Plume,.60,Wind,StreetLens,BehindBurst));
    TestTrue(TEXT("The moving victim remains behind the cloud"),
        D.PlumeBlocks(Plume,1.58,Wind,StreetLens,FVector(10287.,-1164.,90.)));
    TestTrue(TEXT("The next two-shot cannot look through the same cloud"),
        D.PlumeBlocks(Plume,2.58,Wind,FVector(12792.,-257.,1525.),FVector(9996.,-1102.,90.)));
    TestFalse(TEXT("Smoke behind the subject does not hide them"),
        D.PlumeBlocks(Plume,1.,Wind,StreetLens,FVector(11330.,-885.,275.)));
    TestFalse(TEXT("Smoke behind the camera does not hide the subject"),
        D.PlumeBlocks(Plume,1.,Wind,StreetLens,FVector(12400.,-960.,360.)));
    const uint64 OwnBlast=D.OrdnanceKey(Plume.Owner,Plume.Kind,Plume.StoryStamp);
    const FVector Detonation=Plume.Origin+FVector(0,0,105.);
    TestFalse(TEXT("An explosion cannot mask its own burst"),
        D.PlumeBlocks(Plume,1.2,Wind,StreetLens,Detonation,OwnBlast));
    Plume.Origin=FVector(-6249.,582.,38.);
    const FVector HighLens(-4706.,726.,2673.);
    TestFalse(TEXT("The runner leaves on the camera side of the cloud"),
        D.PlumeBlocks(Plume,.17,Wind,HighLens,FVector(-6020.,422.,100.)));
    TestFalse(TEXT("A grazing view preserves the escaping runner"),
        D.PlumeBlocks(Plume,1.17,Wind,HighLens,FVector(-5738.,560.,100.)));
    Plume.Origin=FVector(-5359.43,629.60,5.73);
    const FVector LaunchLens(10478.,-2678.,6317.);
    const FVector NextImpact(-8550.,960.,262.);
    TestTrue(TEXT("A drifting older plume can obscure a new impact"),
        D.PlumeBlocks(Plume,9.14,Wind,LaunchLens,NextImpact,OwnBlast+1));
    TestFalse(TEXT("A dispersed plume no longer blocks the same sight line"),
        D.PlumeBlocks(Plume,26.,Wind,LaunchLens,NextImpact));
    Plume.Kind=ECombatPayload::Frag;
    TestFalse(TEXT("The smaller grenade cloud clears this high sight line"),
        D.PlumeBlocks(Plume,9.14,Wind,LaunchLens,NextImpact));
    Plume.Kind=ECombatPayload::Smoke;
    TestFalse(TEXT("Tactical smoke is checked only by the simulation"),
        D.PlumeBlocks(Plume,9.14,Wind,LaunchLens,NextImpact));
    Rocket.Stage=1;
    Rocket.Intent=FBattleDirector::EIntent::React;
    TestEqual(TEXT("An aborted shot is distinct from a launch"),FString(D.EditorialBeat(Rocket)),FString(TEXT("cancelled")));
    FShot End;
    End.Kind=EKind::Result;
    D.CommitThread(End,12.);
    TestEqual(TEXT("Result closes the action"),D.EditorialThread,0);

    // Alternate long/short frames like the recorded 527 shoulder sequence.
    // The projectile advances by the previous tick, the lens by this one.
    float Progress=.15f,Measured=.15f,PreviousStep=.0167f;
    double LastDistance=0.,LastSpeed=0.,PeakChange=0.;
    for(int32 I=0;I<50;++I)
    {
        const float Step=I%2?.0167f:.029f;
        Measured=FMath::Min(1.f,Measured+PreviousStep);
        Progress=D.AdvanceDolly(Progress,Measured,Step,22500.f);
        const double Distance=D.RocketTrackOffsetForProgress(Progress,.15f,FVector::ForwardVector,22500.f).X;
        const double Speed=(Distance-LastDistance)/Step;
        PeakChange=FMath::Max(PeakChange,FMath::Abs(Speed-LastSpeed));
        PreviousStep=Step;
        LastDistance=Distance;
        LastSpeed=Speed;
    }
    TestTrue(TEXT("Alternating frames cannot make the lens lurch"),PeakChange<60.);
    TestTrue(TEXT("The dolly settles at the end of the flight"),LastSpeed<.1 && LastDistance>0.);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnowfordDirectorPacingTest,"HOMG2.Snowford.DirectorPacing",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FSnowfordDirectorPacingTest::RunTest(const FString&)
{
    FBattleDirector D;
    D.Reset();
    {
        FBattleDirector Edit;
        Edit.Reset();
        Edit.Current.Kind=EBattleDirectorShot::Micro;
        FCombatFighter Actor;
        Actor.Id=12;
        TestFalse(TEXT("Read a new portrait before moving again"),Edit.CanReframe(Actor,2.));
        TestTrue(TEXT("A settled close-up can get one more angle"),Edit.CanReframe(Actor,5.));
        Actor.Move=FVector(0.,-360.,0.);
        TestFalse(TEXT("A sprint cannot be interrupted by a slider move"),Edit.CanReframe(Actor,5.));
        Actor.Move=FVector::ZeroVector;
        Edit.SubjectVelocity=FVector(190.,0.,0.);
        TestFalse(TEXT("Wait for a runner to settle"),Edit.CanReframe(Actor,5.));
        Edit.SubjectVelocity=FVector::ZeroVector;
        Edit.Current.Kind=EBattleDirectorShot::OverShoulder;
        Edit.Current.bSingleSubject=true;
        TestFalse(TEXT("A departing shoulder subject needs live tracking"),Edit.CanReframe(Actor,5.));
        Edit.Current.Kind=EBattleDirectorShot::Micro;
        Edit.Current.bReframe=true;
        TestFalse(TEXT("Do not chain reframes"),Edit.CanReframe(Actor,25.));
        Edit.RecordCut(2.);
        Edit.RecordCut(3.5);
        TestTrue(TEXT("A second cut earns a longer read"),Edit.NeedsReadingTime(5.8));
        TestFalse(TEXT("The recovery period expires"),Edit.NeedsReadingTime(6.6));
        Edit.MarkPlayerActivity(4.);
        TestFalse(TEXT("A manual handoff clears editorial history"),Edit.NeedsReadingTime(4.));
    }
    for(const float Span:{5000.f,13000.f,27000.f})
    {
        const auto Offset=[Span](float T)
        {
            return FBattleDirector::RocketTrackOffsetForProgress(T,.2f,FVector::ForwardVector,Span).X;
        };
        const double Dt=.01*Span/FCombatThrow::RocketSpeed;
        double Last=0.,Speed=0.,Peak=0.,PeakDelta=0.;
        for(int32 I=20;I<=100;++I)
        {
            const double Next=Offset(.01f*I);
            const double V=(Next-Last)/Dt;
            Peak=FMath::Max(Peak,V);
            PeakDelta=FMath::Max(PeakDelta,FMath::Abs(V-Speed)/Dt);
            Speed=V;
            Last=Next;
        }
        TestTrue(TEXT("A shorter flight shortens the dolly"),Last>0. && Peak<400.);
        TestTrue(TEXT("The lens coasts to rest before impact"),Speed<1. && PeakDelta<800.);
    }
    D.RhythmBudget=3.f;
    D.RhythmIntensity=.8f;
    D.Current.Kind=EBattleDirectorShot::Establishing;
    TestFalse(TEXT("Action cannot displace the opening context immediately"),D.CanBeginQuickSequence(2.));
    TestTrue(TEXT("Sustained action may start short cuts after establishing the field"),D.CanBeginQuickSequence(4.));
    D.RhythmIntensity=.2f;
    TestFalse(TEXT("Quiet period keeps the contextual shot"),D.CanBeginQuickSequence(4.));
    D.RhythmIntensity=.8f;
    D.QuickSequenceStarted=4.;
    D.QuickShotCount=2;
    TestTrue(TEXT("A second short shot can lead into a third"),D.CanContinueQuickSequence(7.));
    D.QuickShotCount=3;
    TestFalse(TEXT("A sequence stops after three close cuts"),D.CanContinueQuickSequence(7.));
    D.QuickShotCount=2;
    TestFalse(TEXT("A continuation cannot run beyond the sequence time limit"),D.CanContinueQuickSequence(8.));
    D.EndQuickSequence(8.);
    TestFalse(TEXT("A second sequence cannot bypass the recovery time"),D.CanBeginQuickSequence(14.));

    D.bHasShot=true;
    D.Current.Kind=EBattleDirectorShot::Tactical;
    D.Current.Primary=4;
    D.Current.Secondary=8;
    D.Current.Score=78.f;
    D.ShotStarted=0.;
    D.LastMacro=4.;
    FBattleDirector::FCandidate MapView;
    MapView.Kind=EBattleDirectorShot::Establishing;
    MapView.Key=3;
    MapView.Score=130.f;
    TestFalse(TEXT("A local battlefield view blocks an early return to the full map"),
        D.ShouldSwitch(MapView,10.));
    D.LastMacro=-30.;
    TestTrue(TEXT("The map view becomes eligible after its cooldown"),D.ShouldSwitch(MapView,10.));

    D.bHasLocalAnchor=true;
    D.LocalAnchor=FVector::ZeroVector;
    D.LocalStarted=2.;
    D.LastMacro=0.;
    FBattleDirector::FCandidate FarExchange;
    FarExchange.Kind=EBattleDirectorShot::Micro;
    FarExchange.Focus=FVector(9200.,0.,0.);
    FarExchange.bUrgent=true;
    TestTrue(TEXT("A routine urgent burst cannot jump to another distant district"),
        D.ShouldBlockLocalHop(FarExchange,10.));
    FarExchange.Focus=FVector(6200.,0.,0.);
    TestFalse(TEXT("A nearby exchange remains in the current local chapter"),
        D.ShouldBlockLocalHop(FarExchange,10.));
    FarExchange.Kind=EBattleDirectorShot::Rescue;
    FarExchange.Focus=FVector(9200.,0.,0.);
    FarExchange.bUrgent=true;
    FarExchange.Score=100.f;
    TestFalse(TEXT("A critical rescue may cross the local continuity limit"),
        D.ShouldBlockLocalHop(FarExchange,10.));
    FarExchange.Kind=EBattleDirectorShot::Ordnance;
    TestFalse(TEXT("A committed projectile may cross the local continuity limit"),
        D.ShouldBlockLocalHop(FarExchange,10.));
    D.bHasLocalAnchor=false;

    FBattleDirector::FCandidate Pair;
    Pair.Kind=EBattleDirectorShot::Tactical;
    Pair.bReveal=Pair.bSupport=true;
    Pair.Pose=D.PoseFromCameraAndFocus(FVector(-600,0,350),FVector::ZeroVector,58.f);
    Pair.SecondaryFocus=FVector(3000,0,0);
    Pair.Focus=Pair.SecondaryFocus*.5;
    FCombatFighter Runner;
    Runner.Move=FVector(0,320,0);
    Runner.Foot=FVector(0,125,0);
    Runner.Action=ECombatAction::Peek;
    TestFalse(TEXT("Leaning out does not pull the camera"),D.FollowDeparture(Pair,Runner));
    Runner.Action=ECombatAction::Bound;
    Runner.Foot.Y=8.;
    TestFalse(TEXT("A single step is not a departure"),D.FollowDeparture(Pair,Runner));
    Runner.Foot.Y=125.;
    auto NearPair=Pair;
    NearPair.SecondaryFocus=FVector(400,245,0);
    NearPair.Focus=NearPair.SecondaryFocus*.5;
    TestFalse(TEXT("Similar depths keep a shared anchor"),D.FollowDeparture(NearPair,Runner));
    NearPair.SecondaryFocus=FVector(0,1100,0);
    NearPair.Focus=NearPair.SecondaryFocus*.5;
    TestFalse(TEXT("Sideways separation is not depth"),D.FollowDeparture(NearPair,Runner));
    TestTrue(TEXT("Follow the near runner after a sustained bound"),D.FollowDeparture(Pair,Runner));
    Pair.bTrackRunner=true;
    Runner.Action=ECombatAction::Hide;
    Runner.Move=FVector::ZeroVector;
    TestTrue(TEXT("Arriving at cover cannot rewind the camera"),D.FollowDeparture(Pair,Runner));
    Pair.bSupport=false;
    TestFalse(TEXT("Do not switch anchors during a duel"),D.FollowDeparture(Pair,Runner));

    Runner.Foot=FVector(0,-220,0);
    Runner.Move=FVector(0,-390,0);
    const double Pan=D.RunoutPan(Pair.Pose,Runner,Pair.SecondaryFocus);
    TestTrue(TEXT("Leave space on the running side"),Pan<0. && Pan>=-14.);
    TestEqual(TEXT("Never pan a partner off the opposite edge"),
        D.RunoutPan(Pair.Pose,Runner,FVector(0,400,0)),0.);
    Runner.Move.Y=250.;
    TestEqual(TEXT("Movement back to centre needs no pan"),D.RunoutPan(Pair.Pose,Runner,Pair.SecondaryFocus),0.);
    Runner.Move=FVector::ZeroVector;
    TestEqual(TEXT("No pan on a stopped fighter"),D.RunoutPan(Pair.Pose,Runner,Pair.SecondaryFocus),0.);

    FBattleDirector ExitShot;
    ExitShot.Current.Kind=EBattleDirectorShot::Micro;
    ExitShot.Current.bSingleSubject=true;
    ExitShot.LostCompositionSeconds=.10f;
    ExitShot.BrakeReach=135.;
    Runner.Foot=FVector::ZeroVector;
    TestFalse(TEXT("An occluded runner in frame can reappear"),ExitShot.RanOffScreen(Pair.Pose,Runner,2.));
    Runner.Foot.Y=850.;
    TestFalse(TEXT("Do not cut away before the move has played"),ExitShot.RanOffScreen(Pair.Pose,Runner,.8));
    TestTrue(TEXT("A runner leaving a stopped shot motivates a cut"),ExitShot.RanOffScreen(Pair.Pose,Runner,2.));
    ExitShot.LostCompositionSeconds=.02f;
    TestFalse(TEXT("A single missed frame is not an exit"),ExitShot.RanOffScreen(Pair.Pose,Runner,2.));
    ExitShot.LostCompositionSeconds=.10f;
    ExitShot.Current.Kind=EBattleDirectorShot::Ordnance;
    TestFalse(TEXT("An exit cannot interrupt a throw"),ExitShot.RanOffScreen(Pair.Pose,Runner,2.));
    ExitShot.Current.Kind=EBattleDirectorShot::Micro;
    ExitShot.StopMotion();
    TestFalse(TEXT("The next camera move has no stale braking distance"),ExitShot.RanOffScreen(Pair.Pose,Runner,2.));
    {
        auto Reframed=ExitShot;
        Reframed.Current.bSingleSubject=Reframed.Current.bReframe=true;
        Reframed.LostCompositionSeconds=.10f;
        auto Sprint=Runner;
        Sprint.Move=FVector(0.,330.,0.);
        TestTrue(TEXT("A sprint can leave a reframed portrait"),Reframed.RanOffScreen(Pair.Pose,Sprint,2.));
        Sprint.Move*=-1.;
        TestFalse(TEXT("Let the subject return after the reframe"),Reframed.RanOffScreen(Pair.Pose,Sprint,2.));
    }

    ExitShot.Current.bReveal=true;
    ExitShot.TransitionDuration=1.3f;
    Runner.Move=FVector(0,310,0);
    TestTrue(TEXT("A rescue run can leave during a reveal"),ExitShot.RanOffScreen(Pair.Pose,Runner,.1));
    ExitShot.Current.Kind=EBattleDirectorShot::Tactical;
    ExitShot.Current.bSingleSubject=false;
    TestTrue(TEXT("Keep exit protection when a reveal adds a partner"),ExitShot.RanOffScreen(Pair.Pose,Runner,.1));
    Runner.Move.Y=-310.;
    TestFalse(TEXT("Wait for a runner returning into frame"),ExitShot.RanOffScreen(Pair.Pose,Runner,.1));
    ExitShot.Current.Kind=EBattleDirectorShot::Rescue;
    Runner.Move.Y=310.;
    TestFalse(TEXT("Treatment keeps its own continuity rules"),ExitShot.RanOffScreen(Pair.Pose,Runner,.1));
    const auto Front=D.PoseFromCameraAndFocus(FVector(-340,0,230),FVector(0,0,174),56.f);
    const FVector Towards(-350,0,0);
    Runner.Foot=FVector(-135,0,0);
    Runner.Action=ECombatAction::GetCover;
    const double Tilt=D.ApproachTilt(Front,D.CameraLocation(Front),Runner,Towards,16./9.);
    TestTrue(TEXT("Make room for a runner approaching the lens"),Tilt<0. && Tilt>=-8.);
    TestEqual(TEXT("No tilt on a departing runner"),
        D.ApproachTilt(Front,D.CameraLocation(Front),Runner,-Towards,16./9.),0.);
    Runner.Action=ECombatAction::Peek;
    TestEqual(TEXT("A peek cannot introduce a tilt"),
        D.ApproachTilt(Front,D.CameraLocation(Front),Runner,Towards,16./9.),0.);

    Runner.Action=ECombatAction::Rescue;
    Runner.Move=FVector(0,390,0);
    Runner.Foot=FVector(0,300,0);
    const double Lead=D.LeadPan(Front,Runner,Runner.Move);
    TestTrue(TEXT("A lateral runner gets room to move"),Lead>0. && Lead<=11.);
    TestEqual(TEXT("No pan when the runner changes direction"),D.LeadPan(Front,Runner,-Runner.Move),0.);
    Runner.Foot.Y=-300.;
    Runner.Move.Y=-390.;
    TestTrue(TEXT("The opposite direction is symmetric"),FMath::IsNearlyEqual(D.LeadPan(Front,Runner,Runner.Move),-Lead));
    Runner.Action=ECombatAction::Retract;
    TestEqual(TEXT("Do not frame a tactical roll as a sprint"),D.LeadPan(Front,Runner,Runner.Move),0.);
    Runner.Action=ECombatAction::Rescue;
    Runner.Foot.Y=60.;
    TestEqual(TEXT("No pan while the runner has room"),D.LeadPan(Front,Runner,Runner.Move),0.);

    // Set the torso between the anticipation zone and the ordinary
    // pan threshold, independent of the minimum camera elevation.
    const double Depth=Front.Look.UnrotateVector(Runner.Foot+FVector(0.,0.,110.)-D.CameraLocation(Front)).X;
    Runner.Foot.Y=.46*Depth*FMath::Tan(FMath::DegreesToRadians(double(Front.FOV)*.5));
    TestEqual(TEXT("A runner coming back to centre needs no lead"),
        D.LeadPan(Front,Runner,Runner.Move,-Runner.Move),0.);
    Runner.Move.Y=390.;
    TestTrue(TEXT("Lead a runner when the rig is still crossing the other way"),
        D.LeadPan(Front,Runner,Runner.Move,-Runner.Move)>0.);
    TestEqual(TEXT("Do not add a lead when already tracking at speed"),
        D.LeadPan(Front,Runner,Runner.Move,Runner.Move),0.);

    const auto EntryFOV=[&](double Side)
    {
        return D.PairFOV(Pair.Pose,16./9.,FVector::ZeroVector,FVector(0,Side,0));
    };
    TestEqual(TEXT("No zoom when both subjects have room"),EntryFOV(110.),58.f);
    TestTrue(TEXT("A soldier near the edge gets room for a step"),EntryFOV(345.)>58.f);
    TestEqual(TEXT("A pair cannot force a wide establishing lens"),EntryFOV(750.),67.f);
    Pair.Primary=4;
    Pair.Secondary=6;
    FCombatFighter Fallen;
    Fallen.Health=0.f;
    Fallen.Id=6;
    Fallen.DownAt=9.6f;
    TestTrue(TEXT("Finish an on-screen partner falling"),D.RecentFall(Pair,Fallen,10.f));
    TestFalse(TEXT("Never rediscover an old casualty"),D.RecentFall(Pair,Fallen,11.f));
    Pair.bSingleSubject=true;
    TestFalse(TEXT("The subject of a single cannot change"),D.RecentFall(Pair,Fallen,10.f));
    Fallen.Id=4;
    TestTrue(TEXT("Finish the subject's own fall"),D.RecentFall(Pair,Fallen,10.f));
    Fallen.Health=50.f;
    TestFalse(TEXT("A revived soldier is no longer down"),D.RecentFall(Pair,Fallen,10.f));
    Fallen.Health=0.f;
    Fallen.bDead=true;
    TestFalse(TEXT("Do not wait on a removed body"),D.RecentFall(Pair,Fallen,10.f));

    {
        const FVector Start(0.,0.,120.),End(12000.,0.,120.);
        const FVector CrownCentre(4000.,0.,900.),CrownExtent(550.,420.,690.);
        TestTrue(TEXT("A crown blocks a ray passing through its centre"),
            D.CrownOverlap(FVector(0.,0.,810.),FVector(8000.,0.,810.),CrownCentre,CrownExtent)>.99);
        TestEqual(TEXT("A tree behind the subject does not cover it"),
            D.CrownOverlap(FVector(0.,0.,810.),FVector(2500.,0.,810.),CrownCentre,CrownExtent),0.);
        TestEqual(TEXT("A low street angle can clear a high canopy"),
            D.CrownOverlap(FVector(0.,0.,40.),FVector(8000.,0.,40.),CrownCentre,CrownExtent),0.);
        TestTrue(TEXT("The lens can start inside upper branches"),
            D.CrownOverlap(FVector(4000.,0.,1450.),FVector(8000.,0.,1450.),CrownCentre,CrownExtent)>.7);
        TestEqual(TEXT("Degenerate tree bounds are ignored"),
            D.CrownOverlap(Start,End,CrownCentre,FVector::ZeroVector),0.);
        TestFalse(TEXT("A receiving lens cannot sit inside the wake"),
            D.ClearOfTrail(FVector(9400.,40.,150.),Start,End));
        TestFalse(TEXT("A long lens cannot look through the whole plume"),
            D.ClearOfTrail(FVector(2000.,420.,220.),Start,End));
        TestTrue(TEXT("A diagonal keeps separation from the wake"),
            D.ClearOfTrail(FVector(7500.,770.,540.),Start,End));
        TestTrue(TEXT("A reverse view beyond the burst faces clear air"),
            D.ClearOfTrail(FVector(14100.,300.,500.),Start,End));
        FBattleDirector Rescue;
        Rescue.Reset();
        Rescue.bHasShot=true;
        Rescue.Current.Kind=EBattleDirectorShot::Rescue;
        Rescue.ShotStarted=10.;
        TestFalse(TEXT("Read both actors before leaving a rescue"),Rescue.CanFilmPreparation(11.6));
        TestTrue(TEXT("An incoming threat can follow the introduction"),Rescue.CanFilmPreparation(12.));
    }
    FCombatThrow SmokeRocket;
    SmokeRocket.Kind=ECombatPayload::RPG;
    SmokeRocket.Flight=.89f;
    SmokeRocket.Release=1.f;
    TestTrue(TEXT("Let a rocket clear a smoke screen"),D.WaitingForClearance(SmokeRocket,1.13f,.8f));
    TestFalse(TEXT("No delay in clear air"),D.WaitingForClearance(SmokeRocket,1.13f,.1f));
    TestFalse(TEXT("Do not lose the flight waiting for smoke"),D.WaitingForClearance(SmokeRocket,1.30f,.8f));
    SmokeRocket.Flight=.24f;
    TestFalse(TEXT("Keep the last approach"),D.WaitingForClearance(SmokeRocket,1.13f,.8f));
    SmokeRocket.Kind=ECombatPayload::Frag;
    TestFalse(TEXT("A grenade needs its landing view"),D.WaitingForClearance(SmokeRocket,1.13f,.8f));

    FBattleDirector Salvo;
    Salvo.Current.Kind=EBattleDirectorShot::Ordnance;
    Salvo.bHasShot=Salvo.Current.bRocket=Salvo.Current.bImpactSubject=true;
    Salvo.LastRelease=12.;
    Salvo.ShotStarted=13.;
    Salvo.Current.Stage=3;
    TestFalse(TEXT("An unseen hit cannot authorize a second shot"),Salvo.CanFilmPreparation(14.8));
    Salvo.Viewer.bReadOutcome=true;
    TestFalse(TEXT("Protect the first impact"),Salvo.CanFilmPreparation(14.1));
    TestTrue(TEXT("A confirmed hit can lead back to the shooter"),Salvo.CanFilmPreparation(14.8));
    Salvo.InterruptedRescue=44;
    TestFalse(TEXT("Return to an interrupted rescue first"),Salvo.CanFilmPreparation(14.8));
    Salvo.InterruptedRescue=0;
    Salvo.Current.bSalvo=true;
    TestFalse(TEXT("Never chain three launches"),Salvo.CanFilmPreparation(14.8));

    FCombatFighter Launcher,Target;
    Launcher.Id=2;Launcher.Foot=FVector(0,0,0);
    Target.Id=10;Target.Foot=FVector(12000,450,0);
    const auto RocketPose=D.MakeRocketLaunchPose(Launcher,Target.Foot,1234);
    const FVector RocketCamera=D.CameraLocation(RocketPose);
    const FVector TargetInFrame=RocketPose.Look.UnrotateVector(
        Target.Foot+FVector(0,0,Target.HeadHeight()*.72)-RocketCamera);
    TestTrue(TEXT("RPG launch frame stays beside the launcher"),
        FVector::Dist2D(RocketCamera,Launcher.Foot)<900.);
    TestTrue(TEXT("RPG launch frame looks toward the real target"),TargetInFrame.X>0.);
    const FVector Axis=(Target.Foot-Launcher.Foot).GetSafeNormal2D();
    TestTrue(TEXT("The lens is out of the tube exhaust"),
        FMath::Abs(FVector::DotProduct(RocketCamera-Launcher.Foot,FVector(-Axis.Y,Axis.X,0.)))>=275.);

    for(double Lift:{125.,250.})
    {
        const auto Raised=D.MakeRocketLaunchPose(Launcher,Target.Foot,1234,Lift);
        const FVector Camera=D.CameraLocation(Raised);
        for(const auto& Point:{Launcher.Foot+FVector(0,0,Launcher.HeadHeight()*.76),
                               Target.Foot+FVector(0,0,75.)})
        {
            const FVector Local=Raised.Look.UnrotateVector(Point-Camera);
            const double HalfWidth=Local.X*FMath::Tan(FMath::DegreesToRadians(double(Raised.FOV)*.5));
            TestTrue(TEXT("Raised shoulder still includes shooter and receiving area"),
                Local.X>0. && FMath::Abs(Local.Y)<HalfWidth && FMath::Abs(Local.Z)*16./9.<HalfWidth);
        }
    }
    const FVector FlightStart(0.,0.,620.);
    const FVector FlightEnd(11800.,4200.,640.);
    const FVector FlightAxis=(FlightEnd-FlightStart).GetSafeNormal2D();
    const FVector FlightSide(-FlightAxis.Y,FlightAxis.X,0.);
    for(const double Sign:{-1.,1.})
    {
        const auto Flight=D.MakePassPose(FlightStart,FlightEnd,Sign,575.,true);
        const FVector Camera=D.CameraLocation(Flight);
        double FirstX=0.;
        for(int32 I=0;I<3;++I)
        {
            const FVector Rocket=FMath::Lerp(FlightStart,FlightEnd,I*.5);
            const FVector Local=Flight.Look.UnrotateVector(Rocket-Camera);
            const double HalfWidth=Local.X*FMath::Tan(FMath::DegreesToRadians(double(Flight.FOV)*.5));
            const double HalfHeight=HalfWidth/(16./9.);
            TestTrue(TEXT("A single angle contains release, flight and impact"),Local.X>0. &&
                FMath::Abs(Local.Y)<HalfWidth*.96 && FMath::Abs(Local.Z)<HalfHeight*.96);
            TestTrue(TEXT("The lens stays on the established side of the launch line"),
                FVector::DotProduct(Camera-Rocket,FlightSide)*Sign>0.);
            if(I==0)FirstX=Local.Y/HalfWidth;
            if(I==2)TestTrue(TEXT("The projectile visibly crosses the frame"),
                FMath::Abs(FirstX-Local.Y/HalfWidth)>.45);
        }
    }

    D.bHasShot=true;
    D.Current.Kind=EBattleDirectorShot::Establishing;
    D.TransitionDuration=3.1f;
    D.bTransitioning=true;
    TestFalse(TEXT("A wind-up cannot reverse an ongoing crane move"),D.CanFilmPreparation(5.));
    D.bTransitioning=false;
    D.ShotStarted=5.;
    TestTrue(TEXT("A completed crane move counts as geography"),D.CanFilmPreparation(6.));
    D.TransitionDuration=0.f;
    TestFalse(TEXT("After a direct cut the wide view needs more time"),D.CanFilmPreparation(6.));
    TestTrue(TEXT("A short-fuse throw can be considered after the overview settles"),D.CanFilmPreparation(6.3));
    D.LastPreparation=5.;
    TestTrue(TEXT("A cancelled wind-up releases the slot early"),D.CanFilmPreparation(7.5));
    D.LastRelease=5.8;
    TestFalse(TEXT("A real release still protects its follow-through"),D.CanFilmPreparation(7.5));
    D.Current.Kind=EBattleDirectorShot::Ordnance;
    TestFalse(TEXT("No other wind-up may steal a projectile in flight"),D.CanFilmPreparation(10.));

    FBattleDirector Follow;
    Follow.Reset();
    Follow.bHasShot=true;
    Follow.Current.Kind=EBattleDirectorShot::Micro;
    Follow.Current.bSingleSubject=true;
    Follow.TransitionDuration=1.6f;
    Follow.LastCut=1.;
    Follow.ShotStarted=6.;
    TestFalse(TEXT("A protected hold cannot cut to another launcher"),Follow.CanFilmPreparation(6.7));
    TestTrue(TEXT("A launcher in the held subject position can continue without an edit"),
        Follow.CanFilmPreparation(6.7,true));
    auto Exchange=Follow;
    Exchange.Current.Kind=EBattleDirectorShot::Tactical;
    Exchange.Current.bSingleSubject=false;
    TestTrue(TEXT("A nearby thrower in a two-person shot may continue in place"),
        Exchange.CanFilmPreparation(6.7,true));
    Follow.bTransitioning=true;
    TestFalse(TEXT("A wind-up never interrupts a moving reveal"),Follow.CanFilmPreparation(6.7,true));
    Follow.bTransitioning=false;
    Follow.LastCut=5.8;
    TestFalse(TEXT("A new close shot must have time to settle"),Follow.CanFilmPreparation(6.7,true));
    Follow.Current.bReveal=true;
    Follow.LastCut=2.;
    TestTrue(TEXT("An established reveal can pick up a real launch after it settles"),
        Follow.CanFilmPreparation(6.4));
    TestFalse(TEXT("Do not cut during the settling beat"),Follow.CanFilmPreparation(6.1));

    D.bQuickShot=true;
    D.Current.Kind=EBattleDirectorShot::Micro;
    D.Current.Key=1;
    D.Current.Primary=0;
    D.Current.Secondary=1;
    D.Current.Focus=FVector::ZeroVector;
    D.Current.SecondaryFocus=FVector(1000.,0.,0.);
    D.DesiredPose={FVector::ZeroVector,FRotator(-18.,-90.,0.),340.,900.,45.f};
    FBattleDirector::FCandidate Reverse;
    Reverse.Kind=EBattleDirectorShot::Micro;
    Reverse.Key=2;
    Reverse.Primary=1;
    Reverse.Secondary=0;
    Reverse.Score=90.f;
    Reverse.Focus=FVector(1000.,0.,0.);
    Reverse.Pose={Reverse.Focus,FRotator(-18.,90.,0.),340.,900.,45.f};
    Reverse.bFreshAction=true;
    TestFalse(TEXT("A reverse cut across the line of action is rejected"),D.FindQuickCut({Reverse},20.).bValid);
    Reverse.Pose.Look.Yaw=-90.;
    TestTrue(TEXT("An active reverse cut on the established side is eligible"),D.FindQuickCut({Reverse},20.).bValid);
    Reverse.bFreshAction=false;
    TestFalse(TEXT("A stale reaction cannot extend the sequence"),D.FindQuickCut({Reverse},20.).bValid);

    TArray<FCombatFighter> Units;
    Units.SetNum(3);
    Units[1].Id=1;
    Units[1].Team=1;
    Units[1].Foot=FVector(24800.,0.,0.);
    Units[2].Id=2;
    Units[2].Team=1;
    Units[2].Foot=FVector(500.,0.,0.);
    auto& Shooter=Units[0];
    Shooter.Action=ECombatAction::Shoot;
    Shooter.BurstTarget.Enemy=1;
    Shooter.Target=2;
    TestEqual(TEXT("Opening volley keeps its real distant target over a closer enemy"),
        D.ExchangePartner(Units,Shooter,10.f),1);
    Shooter.Action=ECombatAction::Hide;
    Shooter.LastIncoming=9.85f;
    Shooter.LastIncomingFrom=1;
    TestEqual(TEXT("A reaction belongs to the actual incoming burst"),D.ExchangePartner(Units,Shooter,10.f),1);
    Units[1].Health=0.f;
    TestEqual(TEXT("A downed target cannot be selected as a live opponent"),D.ExchangePartner(Units,Shooter,10.f),2);
    Shooter.Action=ECombatAction::Shoot;
    TestTrue(TEXT("An onscreen burst can finish when the opponent ducks"),
        D.ShoulderActionVisible(Shooter,10.f,true,false));
    TestFalse(TEXT("A hidden shooter never sustains a shoulder shot"),
        D.ShoulderActionVisible(Shooter,10.f,false,true));
    Shooter.Action=ECombatAction::Retract;
    Shooter.LastShot=10.f;
    TestTrue(TEXT("Visible recoil is part of the shot"),D.ShoulderActionVisible(Shooter,10.45f,true,false));
    TestFalse(TEXT("The reaction allowance expires"),D.ShoulderActionVisible(Shooter,11.f,true,false));

    for(const bool bRocket:{true,false})
    {
        const FVector End(bRocket?10200.:1850.,0.,0.);
        for(const double Side:{-1.,1.})
        {
            const auto Pose=D.MakeArrivalPose(FVector(0.,0.,150.),End,FVector(-150.,Side*430.,220.),bRocket);
            const auto Camera=D.CameraLocation(Pose);
            TestTrue(TEXT("Launch and arrival remain on the same side of the action"),Camera.Y*Side>0.);
            const auto Point=Pose.Look.UnrotateVector(End-Camera);
            TestTrue(TEXT("Arrival framing includes the actual landing surface"),
                Point.X>0. && FMath::Abs(Point.Z)<Point.X*.24);
        }
    }
    FBattleDirector::FCandidate Ordnance;
    Ordnance.Kind=EBattleDirectorShot::Ordnance;
    Ordnance.Stage=1;
    TestTrue(TEXT("Launching spends rhythm budget"),D.ShotCost(Ordnance)>0.f);
    Ordnance.Stage=2;
    TestEqual(TEXT("Following that launch does not spend budget twice"),D.ShotCost(Ordnance),0.f);
    return true;
}
#endif
