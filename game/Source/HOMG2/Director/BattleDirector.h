#pragma once

#include "Director/Battlefield.h"

struct FDirectorDebugPanel
{
    struct FLine { FString Text; bool bHeading; };
    TArray<FLine> Lines;
    void Add(FString Text) {Lines.Add({MoveTemp(Text),false});}
    void Heading(FString Text) {Lines.Add({MoveTemp(Text),true});}
};

struct FBattleDirectorDebug
{
    static constexpr int32 PageCount=3;
    int32 Page=0,Scroll=0;
    bool bFrozen=false,bCompact=false,bRight=false;
    float BattleTime=0.f,CurrentFPS=0.f;
    FString Story,PrimaryLabel,SecondaryLabel;
    FDirectorDebugPanel Details;
    const TCHAR* Scene=TEXT("手动观察");
    const TCHAR* Move=TEXT("闲置 3 秒后接管");
    const TCHAR* PrimaryRole=TEXT("蓝线");
    const TCHAR* SecondaryRole=TEXT("红线");
    int32 Primary=INDEX_NONE,Secondary=INDEX_NONE;
    bool bTransitioning=false;
};

namespace BattleCinema
{
// Changing scale moves the existing rig. A reverse angle can be added
// only after the original frontal move has played through.
enum class EScale : uint8 { Overview, Front, Flank, Return, End };
inline constexpr double MaxDepression=52.;

struct FPass
{
    EScale Scale=EScale::Overview;
    int32 NearSide=INDEX_NONE;
    int32 Sequence=0;
    double Age=0.;
    double Dwell=0.;
    double Duration=0.;
    double Sweep=1.;
    double Axis=-90.;
    double BaseBearing=0.;
    double Elevation=0.;
    double Drift=0.;
    double Openness=1.;
    double Hidden=0.;
    double Settling=0.;
    bool bInside=false;
    bool bCrossing=false;
    bool bReverse=false;
};

struct FRig
{
    FBattleDirectorPose Pose;
    FVector Pan=FVector::ZeroVector;
    double Dolly=0.,Swing=0.,Crane=0.,Tilt=0.,Zoom=0.;
    double Lift=0.,Detour=0.;
    bool bBlocked=false;
    void Glide(const IDirectorObservation& Scene,const FBattleDirectorPose& Goal,double Dt);
};

struct FFraming
{
    FFraming(const FBattleDirectorPose& Pose,double Aspect);
    double RequiredRange(FVector Point,double Width,double Height) const;
    bool Contains(FVector Point,double Margin=1.) const;

    FVector Centre,Forward,Right,Up;
    double HalfWidth,HalfHeight,Distance;
};

FBattleDirectorPose Compose(const FField& Field,const FPass& Pass,double Aspect,double Lift=0.,double Detour=0.);
void Scout(const IDirectorObservation& Scene,const FField& Field,FPass& Pass,double Aspect);
void Anticipate(const IDirectorObservation& Scene,const FField& Field,const FPass& Pass,
    double Aspect,double Dt,FRig& Rig);
double Readability(const IDirectorObservation& Scene,const FField& Field,const FPass& Pass,
    const FBattleDirectorPose& Pose,double Aspect);
}

class FBattleDirector final
{
public:
    void Reset(double Now=0.);
    void MarkPlayerActivity(double Now);
    bool Tick(IDirectorCameraHost& Host,const IDirectorObservation* Scene,float Dt,double Now,
        bool bAllowed,bool bHoldOverview=false);
    bool IsActive() const {return bActive;}
    bool IsShowingGlobal() const {return bActive && bWide;}
    const FBattleDirectorPose& CurrentView() const {return Rig.Pose;}
    int32 Sightlines(FVector (&Points)[2]) const;
    FBattleDirectorDebug DescribeShot() const;
    FDirectorDebugPanel DescribePage(int32 Page) const;

private:
    void Begin(BattleCinema::EScale Scale,const IDirectorObservation& Scene);
    void Direct(const IDirectorObservation& Scene,double Dt,bool bHoldOverview);
    bool TryReverse(const IDirectorObservation& Scene);
    void Observe(const IDirectorObservation& Scene,double Dt);
    void Trace(IDirectorCameraHost& Host,const FCombatWorldState& World,float Dt) const;

    BattleCinema::FField Field;
    BattleCinema::FPass Pass;
    BattleCinema::FRig Rig;
    FBattleDirectorPose Goal;
    BattleCinema::FFormation LastWide;
    double LastActivity=0.,Elapsed=0.,SurveyClock=0.,SinceWide=0.,Aspect=16./9.;
    double Context=0.,Coverage=0.,FinishAge=0.;
    double LastCut=-1000.;
    bool bCut=false;
    int32 OnScreen[2]={};
    bool bActive=false,bWide=false,bFinishing=false,bTrace=false;
};
