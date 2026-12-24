#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "Tests/AutomationEditorCommon.h"
#include "InputKeyEventArgs.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"
#include "Camera/CameraActor.h"

namespace
{
class FVerifySnowfordDirector final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    double Deadline=FPlatformTime::Seconds()+20.;
    double PhaseStarted=0.;
    int32 Step=0;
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
            if(Battle->IsDeploying())Battle->StartEncounter();
            Key(*PC,EKeys::RightMouseButton,IE_Pressed);
            Key(*PC,EKeys::RightMouseButton,IE_Released,0.f);
            Test.TestFalse(TEXT("Recent manual input keeps the director idle"),PC->IsAutoDirectorActive());
            PhaseStarted=Now;
            ++Step;
            break;

        case 1:
            if(Now-PhaseStarted<3.2)return false;
            // The latent command runs before the controller's tick on a
            // frame. Give that tick a chance to pass the three-second idle
            // threshold and install the first global composition.
            if(!PC->IsAutoDirectorActive() || !PC->IsAutoDirectorShowingGlobal())
                return false;
            Test.TestTrue(TEXT("Director takes over after three idle seconds"),PC->IsAutoDirectorActive());
            Test.TestTrue(TEXT("Director introduces the battle with a global view"),
                PC->IsAutoDirectorShowingGlobal());
            Key(*PC,EKeys::MouseX,IE_Axis,12.f);
            PC->FlushPressedKeys();
            Test.TestTrue(TEXT("Cursor movement and focus cleanup do not reclaim the camera"),
                PC->IsAutoDirectorActive());
            BeforeLocation=Camera->GetActorLocation();
            BeforeRotation=Camera->GetActorRotation();
            SharedCamera=Camera;
            // Reclaim the rig without moving the mouse. A subsequent player
            // tick must also preserve the pose; InputKey alone cannot test that.
            Key(*PC,EKeys::RightMouseButton,IE_Pressed);
            Test.TestFalse(TEXT("Manual camera input immediately returns control"),PC->IsAutoDirectorActive());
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
    FSnowfordDirector Director;
    Director.Reset();
    Director.StartPose={FVector(100.,-900.,340.),FRotator(12.,175.,0.),1800.,4400.,62.f};
    Director.DesiredPose={FVector(-300.,700.,200.),FRotator(-24.,-171.,0.),1250.,3100.,52.f};
    Director.TargetPose=Director.DesiredPose;
    Director.Current.Kind=ESnowfordDirectorShot::Micro;

    for(const auto Move:{ESnowfordDirectorTransition::Smooth,ESnowfordDirectorTransition::Pan,
        ESnowfordDirectorTransition::Truck,ESnowfordDirectorTransition::Crane,
        ESnowfordDirectorTransition::OrbitArc,ESnowfordDirectorTransition::ActionMatch})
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
        FSnowfordDirector Clock;
        float Covered=0.f;
        for(int32 I=0;I<2*FPS;++I)
        {
            if(I==FPS)Clock.StopMotion(); // a cut should not erase the measured cadence
            Covered+=Clock.MotionStep(1.f/FPS);
        }
        TestTrue(TEXT("Normal play keeps the authored two-second move"),FMath::Abs(Covered-2.f)<.04f);
        const float Hitch=Clock.MotionStep(.28f);
        TestTrue(TEXT("A single hitch is bounded even at a low frame rate"),Hitch<=1.f/12.f);
        if(FPS>=30)TestTrue(TEXT("Fast playback rejects a one-frame hitch"),Hitch<=.05001f);
        Clock.MarkPlayerActivity(15.);
        TestTrue(TEXT("A new spectator session forgets the old cadence"),Clock.MotionStep(.28f)<=.05001f);
    }

    auto TrackAtRate=[&](int32 Rate)
    {
        FSnowfordDirector Tracker;
        Tracker.Reset();
        Tracker.Current.Kind=ESnowfordDirectorShot::Micro;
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
    Director.Current.Kind=ESnowfordDirectorShot::Result;
    Director.Current.Key=1;
    FSnowfordDirector::FCandidate Wide;
    Wide.Key=2;
    TestFalse(TEXT("Completed battle does not cycle away from the result"),Director.ShouldSwitch(Wide,45.));
    Director.bActive=true;
    Director.Current.Kind=ESnowfordDirectorShot::OverShoulder;
    Director.Current.Primary=8;
    Director.Current.Secondary=3;
    Director.bQuickShot=true;
    Director.QuickShotCount=2;
    const auto Shoulder=Director.DescribeShot();
    TestEqual(TEXT("Debug view uses the filmed soldier"),Shoulder.Primary,8);
    TestEqual(TEXT("Debug view keeps the opponent separate"),Shoulder.Secondary,3);
    TestEqual(TEXT("Debug view shows the active cut"),Shoulder.QuickIndex,2);
    Director.EndQuickSequence(46.);
    Director.Current.Kind=ESnowfordDirectorShot::Ordnance;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnowfordDirectorPacingTest,"HOMG2.Snowford.DirectorPacing",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FSnowfordDirectorPacingTest::RunTest(const FString&)
{
    FSnowfordDirector D;
    D.Reset();
    {
        FSnowfordDirector Edit;
        Edit.Reset();
        Edit.Current.Kind=ESnowfordDirectorShot::Micro;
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
        Edit.Current.Kind=ESnowfordDirectorShot::OverShoulder;
        Edit.Current.bSingleSubject=true;
        TestFalse(TEXT("A departing shoulder subject needs live tracking"),Edit.CanReframe(Actor,5.));
        Edit.Current.Kind=ESnowfordDirectorShot::Micro;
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
            return FSnowfordDirector::RocketTrackOffsetForProgress(T,.2f,FVector::ForwardVector,Span).X;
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
    D.Current.Kind=ESnowfordDirectorShot::Establishing;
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
    D.Current.Kind=ESnowfordDirectorShot::Tactical;
    D.Current.Primary=4;
    D.Current.Secondary=8;
    D.Current.Score=78.f;
    D.ShotStarted=0.;
    D.LastMacro=4.;
    FSnowfordDirector::FCandidate MapView;
    MapView.Kind=ESnowfordDirectorShot::Establishing;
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
    FSnowfordDirector::FCandidate FarExchange;
    FarExchange.Kind=ESnowfordDirectorShot::Micro;
    FarExchange.Focus=FVector(9200.,0.,0.);
    FarExchange.bUrgent=true;
    TestTrue(TEXT("A routine urgent burst cannot jump to another distant district"),
        D.ShouldBlockLocalHop(FarExchange,10.));
    FarExchange.Focus=FVector(6200.,0.,0.);
    TestFalse(TEXT("A nearby exchange remains in the current local chapter"),
        D.ShouldBlockLocalHop(FarExchange,10.));
    FarExchange.Kind=ESnowfordDirectorShot::Rescue;
    FarExchange.Focus=FVector(9200.,0.,0.);
    FarExchange.bUrgent=true;
    FarExchange.Score=100.f;
    TestFalse(TEXT("A critical rescue may cross the local continuity limit"),
        D.ShouldBlockLocalHop(FarExchange,10.));
    FarExchange.Kind=ESnowfordDirectorShot::Ordnance;
    TestFalse(TEXT("A committed projectile may cross the local continuity limit"),
        D.ShouldBlockLocalHop(FarExchange,10.));
    D.bHasLocalAnchor=false;

    FSnowfordDirector::FCandidate Pair;
    Pair.Kind=ESnowfordDirectorShot::Tactical;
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

    FSnowfordDirector ExitShot;
    ExitShot.Current.Kind=ESnowfordDirectorShot::Micro;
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
    ExitShot.Current.Kind=ESnowfordDirectorShot::Ordnance;
    TestFalse(TEXT("An exit cannot interrupt a throw"),ExitShot.RanOffScreen(Pair.Pose,Runner,2.));
    ExitShot.Current.Kind=ESnowfordDirectorShot::Micro;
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
    ExitShot.Current.Kind=ESnowfordDirectorShot::Tactical;
    ExitShot.Current.bSingleSubject=false;
    TestTrue(TEXT("Keep exit protection when a reveal adds a partner"),ExitShot.RanOffScreen(Pair.Pose,Runner,.1));
    Runner.Move.Y=-310.;
    TestFalse(TEXT("Wait for a runner returning into frame"),ExitShot.RanOffScreen(Pair.Pose,Runner,.1));
    ExitShot.Current.Kind=ESnowfordDirectorShot::Rescue;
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
        FSnowfordDirector Rescue;
        Rescue.Reset();
        Rescue.bHasShot=true;
        Rescue.Current.Kind=ESnowfordDirectorShot::Rescue;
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

    FSnowfordDirector Salvo;
    Salvo.Current.Kind=ESnowfordDirectorShot::Ordnance;
    Salvo.bHasShot=Salvo.Current.bRocket=Salvo.Current.bImpactSubject=true;
    Salvo.LastRelease=12.;
    Salvo.ShotStarted=13.;
    Salvo.Current.Stage=3;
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
    D.Current.Kind=ESnowfordDirectorShot::Establishing;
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
    D.Current.Kind=ESnowfordDirectorShot::Ordnance;
    TestFalse(TEXT("No other wind-up may steal a projectile in flight"),D.CanFilmPreparation(10.));

    FSnowfordDirector Follow;
    Follow.Reset();
    Follow.bHasShot=true;
    Follow.Current.Kind=ESnowfordDirectorShot::Micro;
    Follow.Current.bSingleSubject=true;
    Follow.TransitionDuration=1.6f;
    Follow.LastCut=1.;
    Follow.ShotStarted=6.;
    TestFalse(TEXT("A protected hold cannot cut to another launcher"),Follow.CanFilmPreparation(6.7));
    TestTrue(TEXT("A launcher in the held subject position can continue without an edit"),
        Follow.CanFilmPreparation(6.7,true));
    auto Exchange=Follow;
    Exchange.Current.Kind=ESnowfordDirectorShot::Tactical;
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
    D.Current.Kind=ESnowfordDirectorShot::Micro;
    D.Current.Key=1;
    D.Current.Primary=0;
    D.Current.Secondary=1;
    D.Current.Focus=FVector::ZeroVector;
    D.Current.SecondaryFocus=FVector(1000.,0.,0.);
    D.DesiredPose={FVector::ZeroVector,FRotator(-18.,-90.,0.),340.,900.,45.f};
    FSnowfordDirector::FCandidate Reverse;
    Reverse.Kind=ESnowfordDirectorShot::Micro;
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
    FSnowfordDirector::FCandidate Ordnance;
    Ordnance.Kind=ESnowfordDirectorShot::Ordnance;
    Ordnance.Stage=1;
    TestTrue(TEXT("Launching spends rhythm budget"),D.ShotCost(Ordnance)>0.f);
    Ordnance.Stage=2;
    TestEqual(TEXT("Following that launch does not spend budget twice"),D.ShotCost(Ordnance),0.f);
    return true;
}
#endif
