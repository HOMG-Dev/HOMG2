#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Snowford/SnowfordPhotography.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnowfordDirectorPhotographyTest,"HOMG2.Snowford.DirectorPhotography",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FSnowfordDirectorPhotographyTest::RunTest(const FString&)
{
    using namespace SnowfordLens;
    FStudio Studio;
    TArray<FCombatBlastPuff> Puffs={{FVector3f::ZeroVector,1.f,1.42f,true}};
    const auto ParticleDepth=[&](FVector Start,FVector End,bool bLens=false)
    {
        return FStagePlume::OpticalDepth(Puffs,Start,End,bLens);
    };
    const double Across=ParticleDepth(FVector(-2,0,0),FVector(2,0,0));
    TestTrue(TEXT("Quartic particle integral equals a full unobstructed chord"),
        FMath::IsNearlyEqual(Across,1.42*16./15.,.00001));
    TestTrue(TEXT("Do not integrate beyond a casualty lying inside dust"),
        FMath::IsNearlyEqual(ParticleDepth(FVector(-2,0,0),FVector::ZeroVector)*2.,Across,.00001));
    TestTrue(TEXT("The flattened ground layer has a shorter vertical chord"),
        FMath::IsNearlyEqual(ParticleDepth(FVector(0,0,-3),FVector(0,0,3))*1.69,Across,.00001));
    TestEqual(TEXT("Dust behind the visible actor is harmless"),ParticleDepth(FVector(-5,0,0),FVector(-2,0,0)),0.);
    TestEqual(TEXT("A low layer does not mask an unobstructed upper body"),ParticleDepth(FVector(-2,0,.7),FVector(2,0,.7)),0.);
    TestTrue(TEXT("Dust on the lens alone can obscure the shot"),
        FMath::Exp(-ParticleDepth(FVector::ZeroVector,FVector::ZeroVector,true))<FStudio::MinTransmission);
    Puffs[0]={FVector3f::ZeroVector,1.f,2.85f,false};
    TestTrue(TEXT("Soot has a round and denser core than dust"),
        ParticleDepth(FVector(0,0,-2),FVector(0,0,2))>Across && ParticleDepth(FVector(-2,0,.7),FVector(2,0,.7))>0.);
    FTrack Runner;
    FCombatFighter Scout;
    TestTrue(TEXT("A low camera cannot be placed inside a stationary actor"),
        Runner.RunsInto(Scout,FVector(8.,7.,132.)));
    Runner.bLeaving=true;
    Runner.Fast=.5;
    Runner.Speed=FVector(400.,0.,0.);
    TestTrue(TEXT("A low camera on a runner's line would be struck after the normal forecast"),
        Runner.RunsInto(Scout,FVector(442.,-43.,156.)));
    TestFalse(TEXT("The camera may follow from behind"),Runner.RunsInto(Scout,FVector(-127.,0.,139.)));
    TestFalse(TEXT("A safe side-on pass is allowed"),Runner.RunsInto(Scout,FVector(410.,130.,137.)));
    TestFalse(TEXT("The camera can cross over the runner"),Runner.RunsInto(Scout,FVector(210.,25.,376.)));
    Scout.Path={FVector(90.,0.,0.),FVector(90.,600.,0.)};
    TestTrue(TEXT("A recovery anchor follows corners in the existing route"),
        Runner.PathOffset(Scout,1.).Equals(FVector(90.,310.,0.),.001));
    TestTrue(TEXT("A recovery prediction cannot inspect the full remaining route"),
        Runner.PathOffset(Scout,8.).Equals(FVector(90.,530.,0.),.001));
    TestTrue(TEXT("A short prediction stays on the first leg"),
        Runner.PathOffset(Scout,.1).Equals(FVector(40.,0.,0.),.001));
    Scout.Path.Last()=FVector(90.,100.,0.);
    TestTrue(TEXT("Do not extrapolate past the final assigned waypoint"),
        Runner.PathOffset(Scout,1.).Equals(Scout.Path.Last(),.001));
    Scout.Path.Last()=FVector(90.,600.,0.);
    TestTrue(TEXT("A corner in the current route can approach the lens"),Runner.RunsInto(Scout,FVector(90.,360.,151.)));
    TestFalse(TEXT("The current route supersedes straight extrapolation"),Runner.RunsInto(Scout,FVector(430.,0.,151.)));
    TestFalse(TEXT("Only the near part of the current route is used"),Runner.RunsInto(Scout,FVector(90.,530.,151.)));
    Scout.Move=FVector(376.,-65.,0.);
    TestTrue(TEXT("A lateral avoidance step can run into the lens despite an offset waypoint"),
        Runner.RunsInto(Scout,FVector(376.,-54.,155.)));
    Scout.Move=FVector::ZeroVector;
    Scout.Path.Reset();
    Runner.Reverse=.12;
    TestTrue(TEXT("Do not forecast around an unconfirmed turn"),Runner.PathOffset(Scout,1.).IsZero());
    TestFalse(TEXT("Do not extrapolate a turn"),Runner.RunsInto(Scout,FVector(401.,-3.,165.)));
    const FVector LowEye(-211.,325.,123.), LowAim(600.,-132.,-28.);
    const auto LowPose=FStudio::StageLens(LowEye,FVector(400.,118.,0.),LowAim,50.);
    TestTrue(TEXT("A low gate keeps the tested eye, not the clamped pivot height"),
        FStudio::Eye(LowPose).Equals(LowEye,.001) && LowPose.Look.Vector().Equals(LowAim.GetSafeNormal(),.00001));
    for(double Format:{4./3.,16./9.,21./9.})
    for(double DistanceCm:{6000.,14000.,22000.})
    for(double OffsetSign:{1.,-1.})
    {
        const FVector Shooter(0,0,105.),Receiver(DistanceCm,0.,125.);
        const auto Lens=FStudio::DepthLens(Shooter,Receiver,FVector::ZeroVector,Format,
            .33*OffsetSign,DistanceCm*.29,105.);
        const auto Position=FStudio::Eye(Lens);
        const auto Closer=Project(Lens,Position,Shooter,Format);
        const auto Further=Project(Lens,Position,Receiver,Format);
        const auto Height=Project(Lens,Position,Receiver-FVector(0,0,85.),Format).Vertical-
            Project(Lens,Position,Receiver+FVector(0,0,85.),Format).Vertical;
        TestTrue(TEXT("Depth composition puts distant opponents on different sides without a wide angle"),
            Closer.Inside() && Further.Inside() && (Further.Horizontal-Closer.Horizontal)*OffsetSign>.22 &&
            Height>.052 && Lens.FOV>=7.f && Lens.FOV<=34.f);
        const double Width=2.*Closer.Depth*FMath::Tan(FMath::DegreesToRadians(Lens.FOV*.5));
        const auto Finish=Position+Lens.Look.RotateVector(FVector::RightVector)*OffsetSign*Width*.105;
        const auto End=FStudio::DepthEnd(Lens,Finish,Shooter,Receiver,Format);
        const auto Front=Project(End,Finish,Shooter,Format);
        const auto Back=Project(End,Finish,Receiver,Format);
        TestTrue(TEXT("Parallax gives the far layer the centre without reversing sides or zooming"),
            Front.Inside(.13,.14,.87,.82) && Back.Inside(.15,.14,.85,.86) &&
            (Back.Horizontal-Front.Horizontal)*OffsetSign>.25 && (Back.Horizontal-.5)*OffsetSign>0. &&
            FMath::Abs(Further.Horizontal-.5)-FMath::Abs(Back.Horizontal-.5)>=.068 &&
            End.FOV==Lens.FOV && FStudio::Eye(End).Equals(Finish,.001));
    }
    double Clock=0.;
    for(double Step:{.028,.006,.0066,.042,.007,.009})
    {
        const double NextTime=Clock+Step;
        const double Displacement=100.*(NextTime*NextTime*NextTime-Clock*Clock*Clock);
        Studio.SampleTranslation(FVector(Displacement,0.,0.),Step);
        if(Clock>=.034-1.e-8)
            TestTrue(TEXT("Unequal frame intervals recover the same cubic jerk"),FMath::Abs(Studio.LastJerk-6.)<1.e-7);
        else TestTrue(TEXT("Jerk needs three uninterrupted frame intervals"),Studio.LastJerk<0.);
        Clock=NextTime;
    }
    Studio.SampleTranslation(FVector(10000.,0.,0.),0.);
    Studio.SampleTranslation(FVector::ZeroVector,.017);
    TestTrue(TEXT("A cut starts a new derivative history"),Studio.LastJerk<0. && Studio.LastAcceleration<0.);
    FPath Cadence;
    Cadence.Motion=EMotion::Run;
    Cadence.Cruise=1.75;
    Cadence.Brake=1.5;
    Cadence.Duration=Cadence.Cruise+Cadence.Brake;
    Cadence.Speed=2.68458;
    Cadence.Distance=(Cadence.Cruise+.5*Cadence.Brake)*Cadence.Speed;
    Studio.SampleTranslation(FVector::ZeroVector,0.);
    for(double Step:{.061024,.006061,.006257,1./15.,1./60.,.10275,.008077,.012607,.14999})
    {
        const double Before=Cadence.Fraction(Cadence.Elapsed);
        const int32 Steps=FPath::Substeps(Step);
        for(int32 Index=0;Index<Steps;++Index)Cadence.Advance(Step/Steps);
        const double Travel=(Cadence.Fraction(Cadence.Elapsed)-Before)*Cadence.Distance;
        Studio.SampleTranslation(FVector(100.*Travel,0.,0.),Step);
        TestTrue(TEXT("A long first visible frame does not slow and then reaccelerate a running entry"),
            FMath::Abs(Studio.LastSpeed-Cadence.Speed)<1.e-7 && Studio.LastAcceleration<1.e-6 && Studio.LastJerk<1.e-5);
    }
    const double BeforeHitch=Cadence.Elapsed;
    TestTrue(TEXT("A discontinuity is not replayed as missed substeps"),
        FPath::Substeps(.15)==1 && FPath::Substeps(.28)==1 && FPath::Substeps(.10275)==2);
    Cadence.Advance(0.);
    TestEqual(TEXT("Paused shots stay at the same point"),Cadence.Elapsed,BeforeHitch);
    Cadence.Advance(.28);
    TestTrue(TEXT("A real hitch advances at most a twelfth of a second"),
        FMath::Abs(Cadence.Elapsed-BeforeHitch-1./12.)<1.e-7);
    Cadence.Advance(.006);
    TestTrue(TEXT("No catch-up jump on the next delivered frame"),
        FMath::Abs(Cadence.Elapsed-BeforeHitch-1./12.-.006)<1.e-7);
    Studio.Live.Question.bPayload=true;
    Studio.Live.Question.Stage=EFact::Prepare;
    Studio.Live.Question.Event=EEvent::FragReady;
    Studio.Route.Motion=EMotion::Reveal;
    Studio.Route.Duration=2.5;
    TestFalse(TEXT("A newly composed grenade slide waits until release"),Studio.MovingNow());
    Studio.Route.Elapsed=1.2;
    TestTrue(TEXT("A grenade cannot freeze a reveal already at speed"),Studio.MovingNow());
    Studio.Route.Elapsed=0.;
    Studio.Live.Question.Event=EEvent::RpgReady;
    TestTrue(TEXT("A validated launch slide can start during a rocket wind-up"),Studio.MovingNow());
    const FQuat FallenTurn=FQuat::FindBetweenNormals(FVector::UpVector,-FVector::ForwardVector);
    const FVector Root(1500.,0.,30.),CrownCentre(0.,0.,850.),Branches(240.,200.,590.);
    const FFallenCrown Fallen[]={{FTransform(FallenTurn,Root,FVector(1.,.8,1.3)),CrownCentre,Branches}};
    const FVector StreetEye(-700.,0.,142.),Subject(1100.,0.,142.);
    TestTrue(TEXT("A fallen crown blocks a low camera even after its trunk no longer blocks the ray"),
        FStudio::FallenBlocks(Fallen,StreetEye,Subject));
    TestTrue(TEXT("A lens inside outlying twig cards must not open a shot"),
        FStudio::FallenBlocks(Fallen,Fallen[0].Pose.TransformPosition(CrownCentre+Branches*.92),StreetEye));
    TestFalse(TEXT("Foliage beyond the subject is not on the finite sightline"),
        FStudio::FallenBlocks(Fallen,StreetEye,FVector(-620.,0.,142.)));
    TestFalse(TEXT("An alternative angle clear of the horizontal crown remains usable"),
        FStudio::FallenBlocks(Fallen,StreetEye+FVector(0.,350.,0.),Subject+FVector(0.,350.,0.)));
    TestFalse(TEXT("After restoration no previous fallen transform remains active"),
        FStudio::FallenBlocks({},StreetEye,Subject));
    const FCombatSmoke Clouds[]={{FVector::ZeroVector,12.f}};
    const FVector Behind(-1600.,440.,135.),Ahead(1600.,440.,135.);
    TestFalse(TEXT("An incipient cloud leaves the lane open at selection"),
        FStudio::SmokeBlocks(Clouds,Behind,Ahead,12.15));
    TestTrue(TEXT("A growing cloud closes the lane by the projected arrival"),
        FStudio::SmokeBlocks(Clouds,Behind,Ahead,14.4));
    TestFalse(TEXT("A cloud behind the actor cannot mask a shorter shot"),
        FStudio::SmokeBlocks(Clouds,Behind,FVector(-950.,440.,135.),14.4));
    TestFalse(TEXT("A dispersed screen does not permanently veto the lane"),
        FStudio::SmokeBlocks(Clouds,Behind,Ahead,31.));
    const FCombatWake Trails[]={{FVector(7473,-865,156),FVector(-8306,519,0),86.067f,86.77f,false}};
    const FVector Wind(117,-57,0),Lens(7007,-682,266),Muzzle(6228,-878,157);
    TestTrue(TEXT("A previous rocket wake crosses the launch view before release"),
        FStudio::TrailBlocks(Trails,Wind,Lens,Muzzle,87.567));
    TestTrue(TEXT("The advected trail still obstructs the muzzle at release"),
        FStudio::TrailBlocks(Trails,Wind,Lens,Muzzle,88.067));
    TestFalse(TEXT("A view from the other shoulder clears the wake"),
        FStudio::TrailBlocks(Trails,Wind,FVector(6840,-1440,309),Muzzle,87.567));
    TestFalse(TEXT("A trail beyond the subject cannot occlude a short line of sight"),
        FStudio::TrailBlocks(Trails,Wind,Lens,FMath::Lerp(Lens,Muzzle,.08),87.567));
    TestFalse(TEXT("A dissipated trail no longer blocks a fresh take"),
        FStudio::TrailBlocks(Trails,Wind,Lens,Muzzle,92.));
    const FCombatWake AcrossLens[]={{FVector(-2500.,0.,145.),FVector(2500.,0.,145.),1.f,1.23f,false}};
    const FVector Inside(0.,2.,149.);
    TestTrue(TEXT("A rocket crossing the camera still veils a different subject"),
        FStudio::TrailBlocks(AcrossLens,FVector::ZeroVector,Inside,Inside,1.37) &&
        FStudio::TrailBlocks(AcrossLens,FVector::ZeroVector,Inside,Inside+FVector(0,600.,0),1.37));
    TestFalse(TEXT("The lens is clear before the trail arrives"),
        FStudio::TrailBlocks(AcrossLens,FVector::ZeroVector,Inside,Inside,1.08));
    TestFalse(TEXT("A wake does not force a cut after it drifts away"),
        FStudio::TrailBlocks(AcrossLens,FVector(0.,330.,0.),Inside,Inside,2.4));
    FReading Detail;
    Detail.Near.bPresent=true;
    Detail.Near.Size=.024;
    Detail.Bits=Actor|Action;
    TestFalse(TEXT("A visible speck in a wide shot cannot initiate a close tracking shot"),Detail.DetailScale());
    Detail.Near.Size=.106;
    TestTrue(TEXT("A readable runner can start a following move"),Detail.DetailScale());
    Detail.Near.bPresent=false;
    TestFalse(TEXT("A hidden runner is not a tracking anchor"),Detail.DetailScale());
    TestEqual(TEXT("Fourteen authored Snowford shot cards are registered"),int32(UE_ARRAY_COUNT(Cards)),14);
    TestEqual(TEXT("Six authored camera moves and hold are registered"),int32(UE_ARRAY_COUNT(Limits)),7);
    TestEqual(TEXT("All sixteen scored events and finish resolve"),int32(UE_ARRAY_COUNT(Events)),17);

    for(int32 Index=0;Index<UE_ARRAY_COUNT(Cards);++Index)
    {
        const auto& Card=Cards[Index];
        TestTrue(FString::Printf(TEXT("%s has an ordered FOV range"),Card.Code),
            Card.Fov.Min<=Card.Fov.Default && Card.Fov.Default<=Card.Fov.Max);
        TestTrue(FString::Printf(TEXT("%s has an ordered height range"),Card.Code),
            Card.Height.Min<=Card.Height.Default && Card.Height.Default<=Card.Height.Max);
        TestTrue(FString::Printf(TEXT("%s keeps its visual anchor on screen"),Card.Code),
            Card.Horizontal>=.20 && Card.Horizontal<=.80 && Card.Vertical>=.10 && Card.Vertical<=.90);
        TestTrue(FString::Printf(TEXT("%s keeps the seed marker inside its permitted scale"),Card.Code),
            Card.MinBar>0. && Card.MinBar<=Card.MaxBar && Card.MaxBar<=1.);
    }

    for(int32 Index=0;Index<UE_ARRAY_COUNT(Cards);++Index)
    {
        const auto& Card=Cards[Index];
        const double Height=Card.Height.Default;
        const double Depth=Card.Depth.Default;
        const double Fov=Card.Fov.Default;
        const double Aspect=16./9.;
        const FVector Anchor(620.,-340.,115.);
        FVector Eye;
        FRotator Look;
        const bool bSolved=SeedLens(Anchor,Anchor.Z+Height*100.,Depth*100.,27.,Fov,Aspect,
            Card.Horizontal,Card.Vertical,Eye,Look);
        TestTrue(FString::Printf(TEXT("%s seed geometry has a forward solution"),Card.Code),bSolved);
        if(!bSolved)continue;
        FSnowfordDirectorPose Pose;
        Pose.FOV=float(Fov);
        Pose=FStudio::At(Pose,Eye,Look);
        const auto Point=Project(Pose,FStudio::Eye(Pose),Anchor,Aspect);
        TestTrue(FString::Printf(TEXT("%s inverse projection returns its horizontal anchor"),Card.Code),
            FMath::Abs(Point.Horizontal-Card.Horizontal)<1.e-5);
        TestTrue(FString::Printf(TEXT("%s inverse projection returns its vertical anchor"),Card.Code),
            FMath::Abs(Point.Vertical-Card.Vertical)<1.e-5);
    }

    const auto ShortRocket=FWindow::For(true,12.,12.529);
    TestTrue(TEXT("The short historical RPG flight does not fabricate a receiving cut"),
        ShortRocket.Latest<ShortRocket.Earliest && !ShortRocket.Contains(12.264));
    const auto LongRocket=FWindow::For(true,12.,13.175);
    TestTrue(TEXT("A long rocket flight preserves both timing margins"),
        FMath::Abs(LongRocket.Earliest-12.18)<1.e-9 && FMath::Abs(LongRocket.Latest-12.715)<1.e-9);
    const auto Frag=FWindow::For(false,10.,11.2);
    TestTrue(TEXT("A grenade waits for the receiving-side pre-read and fuse margin"),
        FMath::Abs(Frag.Earliest-10.32)<1.e-9 && FMath::Abs(Frag.Latest-10.4)<1.e-9);

    const FRank Duel=FRank::Score(EEvent::Duel,.2,100.,Actor|Direction|Relation|Action,false,false,false);
    TestTrue(TEXT("Fire value is freshness-weighted and facts are capped"),Duel.Value()>45. && Duel.Value()<60.);
    TestTrue(TEXT("Expired and smoke-only items never enter the ranked queue"),
        FRank::Score(EEvent::Smoke,0.,100.,Actor,false,false,false).Value()==0. &&
        FRank::Score(EEvent::Fire,1.6,100.,Actor,false,false,false).Value()==0.);
    TestEqual(TEXT("Roster bitfields preserve the alternating heavy pair"),FCombatWitness::Bit(14),1u<<14);
    TestEqual(TEXT("Roster bitfields retain the last soldier"),FCombatWitness::Bit(15),1u<<15);

    FCombatWitnessStream Stream;
    const auto Generation=Stream.Generation();
    for(int32 Index=0;Index<513;++Index)
    {
        FCombatWitness Fact;
        Fact.Kind=ECombatWitnessKind::Shot;
        Fact.Source=Index%FCombatRoster::Total;
        Fact.At=Index*.01f;
        Stream.Add(Fact);
    }
    TestEqual(TEXT("The witness stream retains exactly its bounded history"),int32(Stream.Last()-512),1);
    TestNull(TEXT("A wrapped witness is rejected rather than misattributed"),Stream.Find(1));
    TestNotNull(TEXT("The newest witness remains addressable"),Stream.Find(513));
    Stream.Reset();
    TestTrue(TEXT("Round reset invalidates every prior witness ID"),Stream.Generation()!=Generation && Stream.Find(513)==nullptr);

    TestTrue(TEXT("The six-metre join cannot disguise an overlong move"),
        MinimumTime(EMotion::Join,6.,0.)>Limits[int32(EMotion::Join)].Longest);
    TestTrue(TEXT("A measured quarter-metre reveal fits the validated move envelope"),
        MinimumTime(EMotion::Reveal,.25,2.)<Limits[int32(EMotion::Reveal)].Longest);
    FPath Slide;
    Slide.Motion=EMotion::Reveal;
    Slide.Duration=2.8;
    Slide.Distance=.55;
    Slide.Elapsed=.9;
    const double AtBrake=Slide.Fraction(Slide.Elapsed);
    const double BeforeBrake=Slide.Fraction(Slide.Elapsed-.001);
    TestTrue(TEXT("A mid-reveal stop shortens the committed path"),Slide.SoftenStop() &&
        Slide.Fraction(Slide.Duration)<1. && Slide.Duration<2.8);
    TestTrue(TEXT("A reveal brake preserves lens position and initial velocity"),
        FMath::Abs(Slide.Fraction(Slide.Elapsed)-AtBrake)<1.e-9 &&
        FMath::Abs(Slide.Fraction(Slide.Elapsed+.001)-2.*AtBrake+BeforeBrake)<.00001);
    double Previous=AtBrake;
    bool bMonotone=true;
    for(int32 Step=1;Step<=100;++Step)
    {
        const double Position=Slide.Fraction(FMath::Lerp(Slide.Elapsed,Slide.Duration,Step*.01));
        bMonotone&=Position>=Previous-1.e-9;
        Previous=Position;
    }
    TestTrue(TEXT("An early stop never reverses or snaps to the former end"),
        bMonotone && FMath::Abs(Previous-Slide.Fraction(Slide.Duration+.1))<1.e-9 &&
        FMath::Abs(Previous-Slide.Fraction(Slide.Duration-.001))<1.e-6);
    FPath District;
    District.Motion=EMotion::District;
    District.Distance=4.62;
    District.Duration=2.848;
    District.Elapsed=1.8;
    const double OriginalPosition=District.Fraction(District.Elapsed);
    District.SoftenStop();
    const double Interval=1./120.;
    double PeakAccel=0.,PeakJerk=0.;
    for(double At=District.Elapsed;At<District.Duration+3.*Interval;At+=Interval)
    {
        const double Current=District.Fraction(At);
        const double Last=District.Fraction(At-Interval);
        const double Earlier=District.Fraction(At-2.*Interval);
        const double Oldest=District.Fraction(At-3.*Interval);
        PeakAccel=FMath::Max(PeakAccel,FMath::Abs(Current-2.*Last+Earlier)*District.Distance/(Interval*Interval));
        PeakJerk=FMath::Max(PeakJerk,FMath::Abs(Current-3.*Last+3.*Earlier-Oldest)*District.Distance/
            (Interval*Interval*Interval));
    }
    TestTrue(TEXT("A late street brake stays within both derivatives without moving the lens on request"),
        FMath::Abs(District.Fraction(District.Elapsed)-OriginalPosition)<1.e-9 &&
        PeakAccel<=Limits[int32(EMotion::District)].Accel+.001 && PeakJerk<=Limits[int32(EMotion::District)].Jerk+.001);
    FPath Chase;
    Chase.Motion=EMotion::Run;
    Chase.Speed=1.75;
    Chase.Brake=1.5;
    Chase.Cruise=1.75;
    Chase.Distance=4.375;
    Chase.Duration=3.25;
    Chase.Elapsed=.65;
    const double Covered=Chase.Distance*Chase.Fraction(Chase.Elapsed);
    TestTrue(TEXT("A runner keeps the measured speed but stops on the validated shorter line"),
        Chase.SoftenStop() && FMath::Abs(Chase.Distance-Covered-1.3125)<1.e-6 &&
        FMath::Abs(Covered-Chase.Distance*Chase.Fraction(Chase.Elapsed))<1.e-6);

    FTempo Tempo;
    Tempo.Sample(1.,true,false);
    Tempo.Sample(1.,true,false);
    Tempo.Sample(1.,true,false);
    Tempo.Sample(1.,true,false);
    TestEqual(TEXT("A verified rapid exchange enters crest only after two confirmed samples"),
        int32(Tempo.Phase),int32(EPhase::Crest));
    Tempo.Sample(0.,false,false);
    TestEqual(TEXT("A live crest cannot exit on its first quieter sample"),
        int32(Tempo.Phase),int32(EPhase::Crest));

    FEdit Cuts;
    FTempo Calm;
    Cuts.Read=3.;
    FEdit::FRequest Cut;
    Cut.Choice=EChoice::Cut;
    Cuts.Read=Calm.Times().Read;
    TestTrue(TEXT("A readable, affordable establishing cut is licensed"),Cuts.Veto(Cut,1.,Calm,false)==nullptr);
    Cuts.Commit(Cut,1.);
    Cuts.Read=Calm.Times().Read;
    TestTrue(TEXT("One cut leaves the next edit available"),Cuts.Veto(Cut,2.,Calm,false)==nullptr);
    Cuts.Commit(Cut,2.);
    Cuts.Read=Calm.Times().Read;
    TestEqual(TEXT("A third cut inside five seconds is rejected"),FCString::Strcmp(Cuts.Veto(Cut,4.,Calm,false),TEXT("cut_cap")),0);
    Cuts.Credit=0.;
    Cut.bOverride=true;
    TestTrue(TEXT("The hard safety handoff remains available with an empty budget"),
        Cuts.Veto(Cut,4.,Calm,false)==nullptr);
    Cuts.Commit(Cut,4.);
    TestTrue(TEXT("Recovery cuts are counted even above the ordinary two-cut budget"),
        Cuts.Count(4.5)==3 && Cuts.Count(6.)==2 && Cuts.Count(7.)==1 && Cuts.Count(9.)==0);
    FEdit::FRequest Entry;
    Entry.Choice=EChoice::Cut;
    Entry.bTravel=true;
    TestTrue(TEXT("A moving entry pays for both the cut and its track exactly once"),
        FMath::Abs(Entry.Cost()-1.35)<1.e-6);
    FSeen Memory;
    FQuestion Exchange;
    Exchange.Id=100;
    Exchange.Event=EEvent::Duel;
    Exchange.Primary=0;
    Exchange.Secondary=3;
    for(int32 Step=0;Step<3;++Step)Memory.Observe(Exchange,Actor|Relation,Step*.08,.08,Step==0);
    TestTrue(TEXT("A person may be recognized before the relationship is established"),
        (Memory.Learned&Actor) && !(Memory.Learned&Relation));
    Memory.Observe(Exchange,Actor,.24,.08,false);
    Memory.Observe(Exchange,Actor|Relation,.32,.08,false);
    TestFalse(TEXT("A hidden partner interrupts the continuous reading window"),bool(Memory.Learned&Relation));
    Exchange.Secondary=4;
    Memory.Observe(Exchange,Actor|Relation,.4,.08,false);
    TestTrue(TEXT("Changing opponent resets the relation proof but retains the visible subject"),
        Memory.Subject==0 && Memory.Partner==4 && (Memory.Learned&Actor) && !(Memory.Learned&Relation));
    Exchange.Primary=1;
    Memory.Observe(Exchange,Actor|Relation,.48,.08,false);
    TestTrue(TEXT("Changing the visible subject resets its actor proof"),
        Memory.Subject==1 && !(Memory.Learned&Actor) && !(Memory.Learned&Relation));
    FQuestion Rest;
    Rest.bRest=true;
    TestEqual(TEXT("The no-action bridge is named as an idle beat rather than a combat event"),
        FCString::Strcmp(Rest.Name(),TEXT("rest")),0);
    FQuestion Hit;
    Hit.Id=304;
    Hit.ProofId=21;
    Hit.Primary=12;
    Hit.Secondary=14;
    Hit.Event=EEvent::Wound;
    Hit.Victims=FCombatWitness::Bit(12);
    FSeen Response;
    for(int32 Step=0;Step<5;++Step)Response.Observe(Hit,Actor|Result,Step*.08,.08,Step==0);
    TestTrue(TEXT("A read hit cannot repeatedly displace the same runner"),Response.AnsweredHit(Hit));
    ++Hit.ProofId;
    TestFalse(TEXT("A second hit on the same soldier remains eligible"),Response.AnsweredHit(Hit));
    --Hit.ProofId;
    Hit.bPayload=true;
    TestFalse(TEXT("A separate victim mask controls each explosion"),Response.AnsweredHit(Hit));
    FChain Round;
    FCombatWitness Prepare;
    Prepare.Source=3;
    Prepare.Target=9;
    Prepare.Kind=EFact::Prepare;
    Prepare.Payload=ECombatPayload::RPG;
    Prepare.Serial=4;
    Prepare.Stamp=3.75f;
    Round.Update(Prepare);
    FCombatWitness Next=Prepare;
    Next.Kind=EFact::Release;
    Next.Stamp=3.751f;
    TestFalse(TEXT("A nearby second launch cannot complete another preparation"),Round.Matches(Next));
    Next.Stamp=Prepare.Stamp;
    Next.Kind=EFact::Cancel;
    Round.Update(Next);
    TestTrue(TEXT("Cancellation has no release or receiving window"),!Round.Active() &&
        !Round.bReleased && !Round.Window.Contains(4.));
    FChain Miss;
    Miss.Update(Prepare);
    Next.Kind=EFact::Release;
    Miss.Update(Next);
    Next.Kind=EFact::Expired;
    TestTrue(TEXT("A spent rocket keeps its own identity instead of inventing a cancellation"),Miss.Matches(Next));
    Miss.Update(Next);
    TestTrue(TEXT("A spent rocket did launch but did not hit"),Miss.bReleased && !Miss.Impact() &&
        !Miss.Active() && !Miss.Window.Contains(4.));
    FChain Impact;
    Impact.Fact.Affected=FCombatWitness::Bit(3)|FCombatWitness::Bit(12);
    for(int32 Step=0;Step<6;++Step)Impact.ReadVictims(FCombatWitness::Bit(Step<3?3:12),.08);
    TestEqual(TEXT("Two briefly visible casualties cannot be combined into one result"),Impact.Observed,0u);
    for(int32 Step=0;Step<2;++Step)Impact.ReadVictims(FCombatWitness::Bit(12),.08);
    TestEqual(TEXT("Only the casualty visible continuously for 400 ms is credited"),
        Impact.Observed,FCombatWitness::Bit(12));
    for(int32 Step=0;Step<6;++Step)Impact.ReadVictims(FCombatWitness::Bit(7),.08);
    TestEqual(TEXT("A bystander cannot inherit the impact"),Impact.Observed,FCombatWitness::Bit(12));
    FCombatWitness Rifle;
    Rifle.At=11.475f;
    Rifle.Serial=50;
    Rifle.Source=0;
    Rifle.Target=12;
    Rifle.Affected=FCombatWitness::Bit(12);
    Studio.Ingest(Rifle);
    FCombatWitness Blast=Prepare;
    Blast.Kind=EFact::Impact;
    Blast.At=12.6333f;
    Blast.Serial=61;
    Blast.Affected=FCombatWitness::Bit(8)|FCombatWitness::Bit(12)|FCombatWitness::Bit(13);
    Blast.Fallen=FCombatWitness::Bit(12);
    Studio.Ingest(Blast);
    TestEqual(TEXT("A later blast cannot complete the earlier rifle wound"),
        Studio.CurrentVictims(Rifle.Serial,Rifle.Affected),0u);
    FCombatWitness Followup=Rifle;
    Followup.At=Blast.At;
    Followup.Serial=62;
    Followup.Source=1;
    Followup.Target=8;
    Followup.Affected=FCombatWitness::Bit(8);
    Studio.Ingest(Followup);
    FCombatWitness MissedShot=Followup;
    MissedShot.Serial=63;
    MissedShot.Target=13;
    MissedShot.Affected=0;
    Studio.Ingest(MissedShot);
    TestEqual(TEXT("Equal timestamps use event order; a miss leaves other blast victims eligible"),
        Studio.CurrentVictims(Blast.Serial,Blast.Affected),FCombatWitness::Bit(12)|FCombatWitness::Bit(13));
    TestEqual(TEXT("The latest injury remains eligible"),
        Studio.CurrentVictims(Followup.Serial,Followup.Affected),FCombatWitness::Bit(8));
    FCombatWitness Revived=Rifle;
    Revived.At=13.3f;
    Revived.Serial=64;
    Revived.Kind=EFact::Revive;
    Revived.Affected=0;
    Studio.Ingest(Revived);
    const uint32 Remaining=Studio.CurrentVictims(Blast.Serial,Blast.Affected);
    TestEqual(TEXT("Recovery retires only the revived person's visual evidence"),Remaining,FCombatWitness::Bit(13));
    Impact.Fact=Blast;
    for(int32 Step=0;Step<5;++Step)Impact.ReadVictims(Remaining,.08);
    TestTrue(TEXT("Retiring visual evidence preserves the full damage record and previous valid reads"),
        Impact.Fact.Affected==Blast.Affected && Impact.Observed==(FCombatWitness::Bit(12)|FCombatWitness::Bit(13)));
    FCombatWitness Blind;
    Blind.Sight=ECombatSight::Blind;
    Blind.Affected=FCombatWitness::Bit(14);
    TestFalse(TEXT("A lucky blind hit is not evidence of a visual exchange"),Blind.VisualFire());
    Blind.Sight=ECombatSight::Visual;
    Blind.bWallStopped=true;
    TestFalse(TEXT("The wall terminates a visual line"),Blind.VisualFire());
    Blind.bWallStopped=false;
    TestTrue(TEXT("An unblocked sighted shot supports an exchange"),Blind.VisualFire());
    FStudio Latest;
    Latest.Stage.Mode.bStories=true;
    Blind.Kind=EFact::Shot;
    Blind.Source=1;
    Blind.Target=14;
    Blind.Serial=11;
    Blind.At=1.f;
    Latest.Ingest(Blind);
    Blind.Serial=12;
    Blind.At=1.12f;
    Blind.Sight=ECombatSight::Blind;
    Latest.Ingest(Blind);
    TestTrue(TEXT("A blind follow-up cannot inherit a visual target or erase the prior record"),
        Latest.Tracks[1].Shot.Serial==12 && !Latest.Tracks[1].Shot.VisualFire() &&
        Latest.Tracks[1].LastVisual.Serial==11 && Latest.Tracks[1].LastVisual.VisualFire());
    FCombatWitnessStream Counted;
    FCombatThrow Flight;
    Flight.Owner=14;
    Flight.Kind=ECombatPayload::RPG;
    Flight.Purpose=ECombatRequest::PlayerStrike;
    Flight.StoryStamp=42.f;
    FCombatBlast Collapse;
    Collapse.Born=43.f;
    Collapse.Kind=Flight.Kind;
    Collapse.Owner=Flight.Owner;
    Collapse.StoryStamp=Flight.StoryStamp;
    Counted.Payload(EFact::Impact,43.f,Flight,&Collapse);
    Counted.Add({EFact::Abort,43.f,5,6});
    FCombatStageChange Loss;
    Loss.LostCover=FCombatWitness::Bit(15);
    Counted.AttachGeometry(Collapse,Loss);
    TestTrue(TEXT("Geometry is attached to its blast even if a rescue was interrupted"),
        Counted.Last()==2 && Counted.Find(1)->bPlayerStrike && Counted.Find(1)->Change.LostCover==Loss.LostCover &&
        Counted.Find(2)->Change.LostCover==0);
    FChain Risk;
    Risk.Update(Prepare);
    const uint32 Near=FCombatWitness::Bit(15),Distant=FCombatWitness::Bit(4);
    Risk.Assess(Near|Distant,Near,1.);
    Risk.Assess(Near|Distant,Near,1.001);
    TestEqual(TEXT("The same risk sample cannot buy a reservation"),Risk.Scope(Near),1);
    Risk.Assess(Near|Distant,Distant,1.1);
    TestEqual(TEXT("A different person cannot confirm the previous estimate"),Risk.Scope(Near),1);
    Risk.Assess(Near|Distant,Distant,1.2);
    TestTrue(TEXT("One stable receiver earns one beat; a known one can earn a scene"),
        Risk.Scope(Near)==2 && Risk.Scope(Distant)==3);
    Risk.Fact.Payload=ECombatPayload::Frag;
    TestEqual(TEXT("Changing weapon labels does not rewrite stable evidence"),Risk.Scope(Distant),3);
    Risk.Fact.Kind=EFact::Cancel;
    TestEqual(TEXT("Cancellation immediately loses scope"),Risk.Scope(Distant),1);
    Risk.Fact.Kind=EFact::Impact;
    Risk.Fact.Affected=Near|Distant;
    Risk.Fact.Fallen=Distant;
    TestEqual(TEXT("An incidental wound cannot substitute for the fallen subject of a shared impact"),
        Risk.ResultSubjects(Near|Distant),Distant);
    TestEqual(TEXT("Exclude a casualty superseded by later evidence"),Risk.ResultSubjects(Near),Near);
    for(int32 Sample=0;Sample<5;++Sample)Risk.ReadVictims(Distant,.05);
    for(int32 Sample=0;Sample<4;++Sample)Risk.ReadVictims(Distant,.05,Sample==0);
    TestEqual(TEXT("Partial glimpses across a cut do not add up to a readable outcome"),Risk.Observed,0u);
    FQuestion AfterDust;
    AfterDust.Event=EEvent::Down;
    AfterDust.bPayload=true;
    AfterDust.Stage=EFact::Impact;
    AfterDust.Fallen=Distant;
    AfterDust.At=3.;
    AfterDust.Due=AfterDust.At+Risk.WindowLength(true);
    TestTrue(TEXT("A fallen subject can be shown when impact dust clears, not after confirmation"),
        AfterDust.Lifetime(true)>4. && AfterDust.Lifetime(false)==2.5 && Risk.Hold()<=1.7);
    Risk.Fact.Affected=Risk.Fact.Fallen=Near|Distant;
    TestEqual(TEXT("An unselected multi-down earns a fresh review"),Risk.Scope(0),4);
    TestTrue(TEXT("Reading one casualty does not shorten the unanswered multi-down window"),
        Risk.WindowLength(true)>3.19);
    Risk.Observed=Near;
    TestTrue(TEXT("The second person still has an opportunity"),Risk.WindowLength(true)>3.19);
    Risk.Observed|=Distant;
    TestEqual(TEXT("A complete answer releases the extra time"),Risk.WindowLength(true),Risk.Hold());
    FCastVote Cast;
    TestTrue(TEXT("Two evaluations in the same sample cannot recast the second role"),
        !Cast.Confirm(3,1.) && !Cast.Confirm(3,1.) && Cast.Confirm(3,1.1));
    TestTrue(TEXT("A returning candidate must earn a fresh second vote"),
        !Cast.Confirm(4,1.2) && !Cast.Confirm(3,1.3) && !Cast.Confirm(3,1.7));
    FChain Rescue;
    for(int32 Frame=0;Frame<9;++Frame)Rescue.ObserveHelp(true,false,1.+Frame*.05,.05);
    TestTrue(TEXT("A visible pair alone is not treatment"),Rescue.Explained<0.);
    Rescue.ObserveHelp(false,false,2.,.05);
    for(int32 Frame=0;Frame<8;++Frame)Rescue.ObserveHelp(true,true,2.+Frame*.05,.05);
    TestTrue(TEXT("The pair clock restarts after occlusion"),Rescue.Explained<0.);
    Rescue.ObserveHelp(true,true,2.4,.05);
    TestEqual(TEXT("The first legible aid action releases attention"),Rescue.Explained,2.4);
    FStageReading Relay;
    FQuestion FallenFact;
    FallenFact.Fallen=1;
    FallenFact.Event=EEvent::Down;
    TestTrue(TEXT("The battle witness, shot score and result review share one deadline"),
        FRank::Score(FallenFact.Event,2.75,.45,Result,false,false,false,FallenFact.Lifetime(true)).Base>0. &&
        FRank::Score(FallenFact.Event,2.75,.45,Result,false,false,false,FallenFact.Lifetime(false)).Base==0.);
    for(int32 Frame=0;Frame<5;++Frame)Relay.Sample(true,false,false,false,.05);
    for(int32 Frame=0;Frame<7;++Frame)Relay.Sample(false,true,false,false,.05);
    TestTrue(TEXT("Successive faces alone do not establish a shared bridge"),Relay.bFirst && Relay.bSecond && !Relay.bShared);
    for(int32 Frame=0;Frame<4;++Frame)Relay.Sample(true,true,true,false,.05);
    TestTrue(TEXT("A shared, separated pair can bridge a transfer"),Relay.bShared);
    FStageReading Via;
    for(int32 Frame=0;Frame<7;++Frame)Via.Sample(true,false,false,true,.05);
    Via.Sample(false,false,false,false,.05);
    for(int32 Frame=0;Frame<6;++Frame)Via.Sample(false,true,false,true,.05);
    TestFalse(TEXT("An intervening occlusion breaks the landmark bridge"),Via.Bridge());
    for(int32 Frame=0;Frame<7;++Frame)Via.Sample(true,false,false,true,.05);
    for(int32 Frame=0;Frame<8;++Frame)Via.Sample(false,true,false,true,.05,true,false);
    TestFalse(TEXT("A distant person cannot use an unrelated landmark"),Via.Bridge());
    for(int32 Frame=0;Frame<6;++Frame)Via.Sample(false,true,false,true,.05);
    TestFalse(TEXT("Each end must be readable at the landmark for 350 ms"),Via.Bridge());
    Via.Sample(false,true,false,true,.05);
    TestTrue(TEXT("A continuously visible shared position can connect successive people"),Via.bVia && !Via.bShared);
    FSceneThread Contest;
    Contest.Observe(Near|Distant,1.,.1);
    TestTrue(TEXT("A live exchange is not an unrelated duel or a permanent reservation"),
        Contest.Watches(Near|Distant,1.5) && !Contest.Watches(Near,1.5) && !Contest.Watches(Near|Distant,4.));
    for(double Mirror:{-1.,1.})
    {
        const FVector Axis(Mirror,0.,0.);
        TestTrue(TEXT("Mirrored parting motion without any combat event"),
            FRelationDelta::Movement(Axis*510.,Axis*300.,Axis*210.,FVector::ZeroVector,true)==EChange::Divide);
        TestTrue(TEXT("Opposing travel is spatial, not a claim of crossfire"),
            FRelationDelta::Movement(Axis*290.,Axis*530.,Axis*-120.,Axis*120.,false)==EChange::Counterflow);
        TestTrue(TEXT("Stationary people do not manufacture movement"),
            FRelationDelta::Movement(Axis*300.,Axis*300.,FVector::ZeroVector,FVector::ZeroVector,true)==EChange::None);
    }
    FPath Passage;
    TestTrue(TEXT("Only a real constriction or indoor crossing warrants the passage label"),
        FBlocking::Threshold(2,1,false,false)==EForm::Passage &&
        FBlocking::Threshold(1,0,true,false)==EForm::Passage &&
        FBlocking::Threshold(1,0,false,true)==EForm::Edge &&
        FBlocking::Threshold(1,0,false,false)==EForm::Still &&
        FBlocking::Threshold(2,2,true,true)==EForm::Still);
    const FPassageHint Opening{90,3,4,8,7.2,FVector(0,320.,175.),FVector::RightVector};
    TestTrue(TEXT("A second vote can re-survey the same physical aperture"),
        Opening.Matches(90,3,4,8,7.3));
    TestFalse(TEXT("A different actor, question, revision or late vote cannot inherit an aperture"),
        Opening.Matches(90,3,8,4,7.3) || Opening.Matches(91,3,4,8,7.3) || Opening.Matches(90,4,4,8,7.3) ||
        Opening.Matches(90,3,4,INDEX_NONE,7.3) || Opening.Matches(90,3,4,8,7.5) || Opening.Matches(90,3,4,8,7.1));
    Passage.Motion=EMotion::Reveal;
    Passage.Distance=.80;
    Passage.BodyDuration=2.40;
    Passage.GazeStart=.40;
    Passage.GazeDuration=2.20;
    Passage.Duration=2.60;
    Passage.Start=FStudio::At({},FVector::ZeroVector,FRotator(0.,178.,0.));
    Passage.End=FStudio::At({},FVector(0.,80.,0.),FRotator(0.,-177.,0.));
    TestTrue(TEXT("The rehearsal's independent 80 cm / 5 degree move is feasible"),Passage.FitsKinematics());
    TestTrue(TEXT("Body moves first, gaze comes to rest last"),Passage.Fraction(.30)>0. && Passage.Gaze(.30)==0. &&
        Passage.Fraction(2.45)==1. && Passage.Gaze(2.45)<1.);
    const auto Delayed=Studio.PoseAt(Passage,2.45);
    TestTrue(TEXT("Looking across north never takes the long way"),
        FMath::Abs(Delayed.Look.Yaw+177.)<.1 && FMath::Abs(Delayed.Look.Yaw+177.)>.001);
    Passage.BodyDuration=.70;
    TestFalse(TEXT("A short deadline cannot accelerate the same reveal"),Passage.FitsKinematics());
    Passage.BodyDuration=2.40;
    Passage.Motion=EMotion::Join;
    Passage.Axis=FVector::RightVector;
    Passage.Bend=FVector::ForwardVector;
    Passage.ArcRadians=.4;
    Passage.Distance=.80*.2/FMath::Sin(.2);
    const auto ArcPoint=[&](double Fraction){return Passage.Position(FVector::ZeroVector,FVector(0.,80.,0.),Fraction);};
    TestTrue(TEXT("Arc has constant distance increments and no endpoint jump"),
        ArcPoint(.5).X>3. && ArcPoint(0.).IsNearlyZero() && ArcPoint(1.).Equals(FVector(0.,80.,0.),1.e-6) &&
        FMath::Abs(FVector::Dist(ArcPoint(0.),ArcPoint(.1))-FVector::Dist(ArcPoint(.45),ArcPoint(.55)))<1.e-6);
    Passage.Elapsed=.72;
    const double BodyBefore=Passage.Fraction(Passage.Elapsed),GazeBefore=Passage.Gaze(Passage.Elapsed);
    TestTrue(TEXT("A stopped relay preserves both clocks and never pursues the abandoned end"),
        Passage.SoftenStop() && Passage.Fraction(.72)==BodyBefore && Passage.Gaze(.72)==GazeBefore &&
        Passage.Fraction(Passage.Duration)<1. && Passage.Gaze(Passage.Duration)<1.);
    FPath Tail;
    Tail.Motion=EMotion::Join;
    Tail.Duration=Tail.GazeDuration=Tail.BodyDuration=2.35;
    Tail.Elapsed=2.23;
    Tail.Distance=1.;
    TestTrue(TEXT("Finishing an existing ease-out is not a new brake"),
        !Tail.SoftenStop() && !Tail.bBraking && Tail.Duration==2.35 && Tail.Fraction(Tail.Duration)==1.);
    FStaging Audience;
    Audience.Read=Relay;
    Audience.Remember(50);
    Audience.LastAngle=Near|Distant;
    Audience.Reservation={101,14,5.};
    Audience.ResetView();
    TestTrue(TEXT("Player takeover clears handoffs, previous cuts and named reservations"),
        !Audience.Read.bShared && !Audience.Reservation.Held(2.) && !Audience.Already(50) && !Audience.LastAngle);
    return true;
}
#endif
