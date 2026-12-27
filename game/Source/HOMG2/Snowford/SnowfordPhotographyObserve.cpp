#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"

namespace SnowfordLens
{
void FStudio::SampleTranslation(const FVector& Displacement,double Delta)
{
    if(Delta<=0.)
    {
        LastSpeed=LastAcceleration=LastJerk=-1.;
        PriorStep=LastStep=0.;
        Velocity=Acceleration=FVector::ZeroVector;
        return;
    }
    const FVector NewVelocity=Displacement/Delta;
    const FVector NewAcceleration=LastStep>0.?(NewVelocity-Velocity)*2./(LastStep+Delta):FVector::ZeroVector;
    LastJerk=PriorStep>0.?(NewAcceleration-Acceleration).Size()*.03/(PriorStep+LastStep+Delta):-1.;
    LastAcceleration=LastStep>0.?NewAcceleration.Size()*.01:-1.;
    LastSpeed=NewVelocity.Size()*.01;
    Velocity=NewVelocity;
    Acceleration=NewAcceleration;
    PriorStep=LastStep;
    LastStep=Delta;
}

void FStudio::Observe(FFrame& Frame)
{
    auto& Cine=Frame.Cine;
    const auto& Topic=Live.Question;
    const auto& Units=Frame.Battle.Units;
    const double Step=Stage.Mode.Enabled() && LastPointTime>=0. && Frame.Now-LastPointTime>=FPath::Discontinuity?
        0.:Frame.Step;
    LastError=FVector::Dist(Eye(Requested),Eye(Applied));
    AngleError=FMath::Max(FDirector::AngleDistance(Requested.Look.Yaw,Applied.Look.Yaw),
        FDirector::AngleDistance(Requested.Look.Pitch,Applied.Look.Pitch));
    if(LastError>6. || AngleError>.4)
    {
        Route={};
        Stop=TEXT("rig_adjusted");
        Cine.bTransitioning=false;
        Cine.TargetPose=Applied;
        bChanged=true;
    }
    const double Delta=Frame.Now-LastPointTime;
    bMeasured=!bAppliedCut && LastPointTime>=0. && Delta>0. && Delta<FPath::Discontinuity && Step>0.;
    const FVector PreviousEye=Eye(Frame.View),Actual=Eye(Applied);
    SampleTranslation(Actual-PreviousEye,bMeasured?Delta:0.);
    if(bMeasured)
    {
        LastAngular=(Applied.Look-Frame.View.Look).GetNormalized().Euler().Size()/Delta;
        const auto Here=Project(Applied,Actual,Anchor,Frame.Aspect);
        const auto Before=Project(Frame.View,PreviousEye,Anchor,Frame.Aspect);
        LastFlow=Here.Depth>0. && Before.Depth>0.?Here.Distance(Before,Frame.Aspect)/Delta:-1.;
    }
    else LastFlow=LastAngular=-1.;
    LastPointTime=Frame.Now;
    Screen=Read(Frame,Topic,Applied,false);
    if(!Topic.bPayload && !Topic.bRescue && !Topic.bContext && Units.IsValidIndex(Topic.Secondary) &&
        (Live.Reading.Bits&Relation))
    {
        PartnerLost=(Screen.Bits&Relation)?0.:PartnerLost+Step;
        if(PartnerLost>=.16 && Screen.Near.bPresent)bLostPartner=true;
    }
    Stage.Visible=Stage.Readable=0;
    for(const auto& Unit:Units)
    {
        auto& Track=Tracks[Unit.Id];
        const auto BodyRead=Unit.Id==Topic.Near()?Screen.Near:
            Unit.Id==(Topic.bReceiver?Topic.Primary:Topic.Secondary)?Screen.Far:
            Person(Frame,Applied,Unit.Id,false,false);
        const bool bPresent=BodyRead.bPresent;
        if(BodyRead.bOutcome)Frame.ResultFigures|=FCombatWitness::Bit(Unit.Id);
        Track.Visible=bPresent?Track.Visible+Step:0.;
        Track.Legible=bPresent && BodyRead.Size>=.055?Track.Legible+Step:0.;
        if(bPresent && BodyRead.Size>=.055)
        {
            Stage.Visible|=FCombatWitness::Bit(Unit.Id);
            if(Track.Legible>=.20-1.e-5)Stage.Readable|=FCombatWitness::Bit(Unit.Id);
        }
        if(Track.Visible>=.1999)Track.LastSeen=Frame.Time;
    }
    if(Units.IsValidIndex(Topic.Near()) && !Topic.bContext)
    {
        auto& Track=Tracks[Topic.Near()];
        const auto& Unit=Units[Topic.Near()];
        const auto Current=Project(Applied,Actual,AnchorPoint(Unit),Frame.Aspect);
        const double Horizontal=FMath::Abs(Current.Horizontal-Mark.Horizontal);
        const double Vertical=FMath::Abs(Current.Vertical-Mark.Vertical);
        const bool bDeparted=Track.bLeaving && Track.Reverse==0. &&
            FVector::Dist2D(Unit.Foot,Anchor)>85.;
        if(!bDeparted || (Horizontal<=.045 && Vertical<=.055))
        {
            bDrifting=false;
            Drift=0.;
        }
        else if(Horizontal>.085 || Vertical>.10)
        {
            Drift+=Step;
            bDrifting=Drift>=.28;
        }
        else if(!bDrifting)Drift=0.;
    }
    FSeen* Entry=Seen.FindByPredicate([&](const FSeen& Known){return Known.ActionId==Topic.Id;});
    if(!Entry)Entry=&Seen.AddDefaulted_GetRef();
    const uint32 BeforeBits=Entry->Learned;
    Entry->Observe(Topic,Topic.Impact()?Screen.Bits&~uint32(Result):Screen.Bits,Frame.Time,Step,bAppliedCut || bEntry);
    Entry->bFocused=true;
    Entry->bCutTo|=bAppliedCut;
    if(Topic.Impact())
    {
        if(auto* Story=Chain(Topic.Id))
        {
            const uint32 Answer=Stage.Mode.bStories && Stage.Mode.bRisk?Story->ResultSubjects(
                CurrentVictims(Topic.ProofId,Topic.Victims)):Topic.Victims;
            Entry->Seconds[4]=Story->ReadVictims(Screen.Victims,Step,Stage.Mode.Enabled() && bAppliedCut,Answer);
            if(Story->Observed&Answer)Entry->Learned|=Result;
        }
    }
    Cine.Viewer.Primary=Units.IsValidIndex(Topic.Primary)?Tracks[Topic.Primary].Visible:0.;
    Cine.Viewer.Secondary=Units.IsValidIndex(Topic.Secondary)?Tracks[Topic.Secondary].Visible:0.;
    Cine.Viewer.Pair=Entry->Seconds[2];
    Cine.Viewer.Outcome=Entry->Seconds[4];
    Cine.Viewer.bReadPair=Cine.Viewer.Pair>=.30f-1.e-5f;
    Cine.Viewer.bReadOutcome=Cine.Viewer.Outcome>=.40f-1.e-5f;
    if(Cine.Viewer.bReadPair)bLostPartner=false;
    if(Entry->Learned&~BeforeBits)LastAdvance=Frame.Time;
    if((Entry->Learned&Front) && (Screen.Bits&Front))
    {
        LastContext=Frame.Time;
        if(Topic.Debt)Debts.RemoveAll([&](const FDebt& Gap){return Gap.Id==Topic.Debt;});
    }
    const bool bReadable=Screen.bValid || Screen.bPeople || (Topic.bPayload &&
        (Screen.bLanding || (Topic.Impact() && Screen.bSector && Frame.Time-Topic.At<.65)));
    if(bReadable)
    {
        Edit.Read+=Step;
        ReadElapsed+=Step;
    }
    else ReadElapsed=0.;
    MainLost=bReadable?0.:MainLost+Step;
    bLost=MainLost>=.35;
    Cine.LostCompositionSeconds=float(MainLost);
    Cine.bTransitioning=Route.Moving();
    Cine.TransitionElapsed=Route.Elapsed;
    if(Topic.bPayload)
    {
        if(auto* Story=Chain(Topic.Id))
        {
            if(Topic.Preparation())
            {
                Story->ReadGesture=Screen.bValid?Story->ReadGesture+Step:0.;
                Story->bReadLaunch|=Story->ReadGesture>=.28-1.e-5;
            }
            if(Topic.Flight())
            {
                if(!Story->bReleaseChecked)
                {
                    Story->bReleaseChecked=true;
                    const auto Launch=Project(Applied,Actual,Story->Fact.From,Frame.Aspect);
                    Story->bSawRelease=Story->bReadLaunch && Frame.Time-Story->Fact.Release<=.12 &&
                        Launch.Inside(.04,.05,.96,.93) && Clear(Frame,Applied,Story->Fact.From) && (Screen.Bits&Direction);
                    Cine.bSawRelease=Story->bSawRelease;
                    if(Frame.bTrace && !Frame.bShadow)
                        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector release_in_frame t=%.3f primary=%d payload=%s visible=%d key=%llu event_uid=%llu"),
                            Story->Fact.Release,Topic.Primary,Story->bRocket?TEXT("rpg"):TEXT("frag"),
                            int32(Story->bSawRelease),Cine.Current.Key,Story->Id);
                }
                Story->ReadBall=Screen.bRelease?Story->ReadBall+Step:0.;
                Story->bBallReadable|=Story->ReadBall>=.16-1.e-5;
                const auto Original=Project(Applied,Actual,Story->FirstEnd,Frame.Aspect);
                const auto Latest=Project(Applied,Actual,Story->End,Frame.Aspect);
                if(Original.Depth>0. && Latest.Depth>0. && Original.Distance(Latest,Frame.Aspect)>.12)
                    Story->bDrifted=true;
                if(bEntry && Frame.bTrace && !Frame.bShadow)
                {
                    const auto Ball=Project(Applied,Actual,Story->Position,Frame.Aspect);
                    const bool bVisible=Ball.Inside(.02,.02,.98,.98) && Clear(Frame,Applied,Story->Position);
                    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector flight t=%.4f primary=%d payload=%s arrival=%.3f visible=%d rocketfr=%d landingvis=%d cut=%d angle=%s lane=%d forecast=(%.0f,%.0f,%.0f) camera=(%.0f,%.0f,%.0f) key=%llu event_uid=%llu earliest=%.4f latest=%.4f"),
                        Frame.Time,Topic.Primary,Story->bRocket?TEXT("rpg"):TEXT("frag"),Story->Fact.Arrival,
                        int32(bVisible),int32(Ball.Inside(.02,.02,.98,.98)),int32(Screen.bLanding),int32(bAppliedCut),
                        Topic.bReceiver?TEXT("receiving"):TEXT("shoulder"),int32(Topic.bReceiver),
                        Story->End.X,Story->End.Y,Story->End.Z,Actual.X,Actual.Y,Actual.Z,Cine.Current.Key,
                        Story->Id,Story->Window.Earliest,Story->Window.Latest);
                }
            }
            if(Topic.Impact())
            {
                if(!Story->bImpactChecked && bEntry && Frame.bTrace && !Frame.bShadow)
                {
                    Story->bImpactChecked=true;
                    const double Error=FVector::Dist(Story->FirstEnd,Story->End);
                    const bool bBurst=FDirector::BurstVisible(Frame.Controller,Frame.Battle,Cine.Current,Applied) &&
                        !FDirector::BackblastBlocks(Frame.Battle,Actual,Story->End+FVector(0,0,105.));
                    const bool bOnTime=Frame.Time-Story->Fact.At<=.12;
                    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector impact t=%.4f primary=%d victim=%d followed=%d lensvis=%d arrivalvis=%d cut=%d distance=%.0f yawdelta=%.1f forecast_error=%.0f key=%llu event_uid=%llu aimed=%d affected=%u groundvis=%d burstvis=%d observed_at=%.4f"),
                        Story->Fact.At,Topic.Primary,Topic.Secondary,int32(Story->bSawRelease),
                        int32(bOnTime && bBurst && !bAppliedCut),int32(bOnTime && bBurst && bAppliedCut),int32(bAppliedCut),
                        FVector::Dist(PreviousEye,Actual),FDirector::AngleDistance(Frame.View.Look.Yaw,Applied.Look.Yaw),
                        Error,Cine.Current.Key,Story->Id,Topic.Aimed,Story->Fact.Affected,int32(Screen.bLanding),int32(bBurst),Frame.Time);
                }
            }
        }
    }
    if(Stage.Mode.Enabled())StageObserve(Frame,Step);
    if(Stage.Mode.bStories)StageCoverage(Frame,Step);
    for(auto& Story:Chains)
    {
        if(!Story.Active() && !Story.bReported &&
            Frame.Time-Story.Fact.At>=Story.WindowLength(Stage.Mode.bStories && Stage.Mode.bRisk))
            RecordOutcome(Frame,Story);
    }
    ReportHits(Frame);
    if(Frame.bTrace)RecordFrame(Frame);
    if(Frame.bTrace && Stage.Mode.Enabled())StageSample(Frame);
}
}
