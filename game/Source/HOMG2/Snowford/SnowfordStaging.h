#pragma once

#include "Snowford/SnowfordLens.h"

namespace SnowfordLens
{
enum class EChange : uint8
{
    None,Orient,Approach,Divide,Counterflow,Replace,Exchange,Pause,Pressure,Exposure,Risk,Rescue,Consequence,Last,
    Advance,Incoming,Continuity
};
enum class EOrder : uint8 {Stay,Open,Pass,Watch,Compare,Answer};
enum class EForm : uint8 {Still,Follow,Pan,Slide,Arc,Height,Passage,Press,Release,Edge};

struct FStageLabel
{
    const TCHAR* Key;
    const TCHAR* Title;
};

inline constexpr FStageLabel Changes[]={
    {TEXT("none"),TEXT("等待局面变化")},{TEXT("orient"),TEXT("两翼与通路")},
    {TEXT("approach"),TEXT("两股人正在靠近")},{TEXT("divide"),TEXT("队形正在拉开")},
    {TEXT("counterflow"),TEXT("相反方向的走位")},{TEXT("replace"),TEXT("同一掩体换人")},
    {TEXT("exchange"),TEXT("交火的两端")},{TEXT("pause"),TEXT("火力间隙，谁先行动？")},
    {TEXT("pressure"),TEXT("不同方向的来火")},{TEXT("exposure"),TEXT("原有掩护或路线失效")},
    {TEXT("risk"),TEXT("谁在可能的落区？")},{TEXT("rescue"),TEXT("接应与拖救")},
    {TEXT("consequence"),TEXT("谁真正受到影响？")},{TEXT("last"),TEXT("最后一人承压")},
    {TEXT("advance"),TEXT("转移路线与接应")},{TEXT("incoming"),TEXT("来火方向与移动中的人")},
    {TEXT("continuity"),TEXT("留在现场，看下一步行动")}
};
inline constexpr FStageLabel Orders[]={
    {TEXT("stay"),TEXT("让动作自己发生")},{TEXT("open"),TEXT("由近及远，展开第二层")},
    {TEXT("pass"),TEXT("让后来者接过画面")},{TEXT("watch"),TEXT("停下来目送")},
    {TEXT("compare"),TEXT("在同一地点看变化")},{TEXT("answer"),TEXT("先交代实际后果")}
};
inline constexpr FStageLabel Forms[]={
    {TEXT("still"),TEXT("守住参照")},{TEXT("follow"),TEXT("顺势伴行")},
    {TEXT("pan"),TEXT("定点摆渡")},{TEXT("slide"),TEXT("侧开显露")},
    {TEXT("arc"),TEXT("短弧分层")},{TEXT("height"),TEXT("斜升展开")},
    {TEXT("passage"),TEXT("净空穿越")},{TEXT("press"),TEXT("靠近动作")},
    {TEXT("release"),TEXT("脱离与目送")},{TEXT("edge"),TEXT("擦过前景，显露纵深")}
};

struct FStageMode
{
    bool bDepth=false;
    bool bStories=false,bMotion=false,bEcho=false,bAid=false,bRisk=false,bArc=false,bPassage=false,bPan=false;
    bool Enabled() const {return bStories || bMotion;}
    static FStageMode Options(bool bRehearsal);
};

struct FRelationDelta
{
    EChange Kind=EChange::None;
    int32 First=INDEX_NONE,Second=INDEX_NONE,Slot=INDEX_NONE;
    uint64 Id=0,Evidence=0;
    uint32 Group=0;
    double At=0.,Until=0.,Before=0.,After=0.,Updated=0.;
    bool bThreat=false;
    static EChange Movement(const FVector& Separation,const FVector& Earlier,const FVector& FirstMove,
        const FVector& SecondMove,bool bAlly);
};

struct FStageIntent
{
    EChange Change=EChange::None;
    EOrder Order=EOrder::Stay;
    uint32 Group=0,Risk=0;
    int32 Level=2;
    bool bTableau=false,bEcho=false,bKnown=false,bHot=false,bCutUsed=false,bSite=false,bInPlace=false;
    FVector Site=FVector::ZeroVector,Normal=FVector::ZeroVector;
    bool Pair() const {return bTableau && !bSite && FMath::CountBits(Group)>=2;}
};

struct FBlocking
{
    EForm Form=EForm::Still;
    EOrder Order=EOrder::Stay;
    int32 From=INDEX_NONE,To=INDEX_NONE;
    double Merit=0.,Still=0.,RevealAt=0.;
    bool bBridge=false,bNatural=false,bFallback=false,bReveal=false;
    bool bDepth=false;
    static EForm Threshold(int32 Sides,int32 ExitSides,bool bIndoorChange,bool bOccluded)
    {
        if(ExitSides>=Sides)return EForm::Still;
        if(Sides==2 || (bIndoorChange && Sides==1))return EForm::Passage;
        return Sides==1 && bOccluded?EForm::Edge:EForm::Still;
    }
};

struct FStageReading
{
    double First=0.,Second=0.,Overlap=0.,Common=0.;
    double MarkFrom=0.,MarkTo=0.,BestOverlap=0.,LastShared=9.;
    double InitialFrom=9.,InitialTo=9.,BestFrom=0.,BestTo=0.;
    bool bFirst=false,bSecond=false,bShared=false,bPassed=false,bVia=false;
    bool Bridge() const {return bShared || bVia;}
    void Sample(bool bFrom,bool bTo,bool bPair,bool bLandmark,double Step,bool bNearMark=true,bool bFarMark=true);
};

struct FSceneSample
{
    double Time=-100.;
    FVector Foot[FCombatRoster::Total]={};
    uint32 Active=0,Moving=0;
};

struct FViewerMark
{
    uint64 Subject=0;
    uint32 Actors=0;
    int32 Slot=INDEX_NONE,Focus=INDEX_NONE;
    FVector Place=FVector::ZeroVector;
    EChange Change=EChange::None;
    double At=-100.;
};

struct FCastVote
{
    int32 Candidate=INDEX_NONE,Count=0;
    double At=-100.;
    bool Confirm(int32 Proposed,double Sample)
    {
        if(Candidate!=Proposed || Sample-At>.26)
        {
            Candidate=Proposed;
            Count=0;
            At=-100.;
        }
        if(Sample>At+.09){++Count;At=Sample;}
        return Count>=2;
    }
};

struct FReservation
{
    uint64 Id=0;
    int32 Receiver=INDEX_NONE;
    double Until=-1.;
    bool Held(double Time) const {return Id!=0 && Time<=Until;}
};

struct FSceneThread
{
    uint32 Cast=0;
    double Entered=-100.,LastEvidence=-100.,Work=0.;
    bool Watches(uint32 Group,double Time) const
    {
        return Cast && (Cast&Group)==Cast && Time-LastEvidence<2.25 && Time-Entered<7.5;
    }
    void Observe(uint32 Group,double Time,double Step)
    {
        if(Group!=Cast || Time-LastEvidence>2.25)
        {
            Cast=Group;
            Entered=Time;
            Work=0.;
        }
        LastEvidence=Time;
        Work+=Step;
    }
};

struct FPassageHint
{
    uint64 Question=0,Geometry=0;
    int32 First=INDEX_NONE,Second=INDEX_NONE;
    double At=-100.;
    FVector Exit=FVector::ZeroVector,Heading=FVector::ZeroVector;

    bool Matches(uint64 Issue,uint64 Revision,int32 Lead,int32 Partner,double Now) const
    {
        return Question && Issue==Question && Revision==Geometry && First==Lead && Second==Partner &&
            Now>=At && Now-At<=.24 && !Heading.IsNearlyZero();
    }
};

struct FStaging
{
    FStageMode Mode;
    FReservation Reservation;
    FPassageHint Opening;
    TArray<FSceneSample> Recent;
    TArray<FRelationDelta> Relations;
    TArray<FViewerMark> Echoes;
    TArray<EForm> Forms;
    TArray<uint64> Used;
    FStageReading Read;
    FBlocking Blocking;
    FCastVote Cast;
    FSceneThread Thread;
    double Load=0.,LastShift=-100.;
    double LastDepth=-100.;
    uint32 Contested=0;
    uint32 LastAngle=0;
    double AngleAt=-100.;
    EChange LastIssue=EChange::None;
    FVector Reference=FVector::ZeroVector;
    bool bReference=false;
    double SampleAt=-100.,Started=-100.,PassedAt=-100.,LastAid=-100.,LastEvent=-100.;
    uint64 Geometry=0,Episode=0,RunnerUp=0,OnAir=0,Transferred=0;
    int32 Beat=0,Seq=0,Place=INDEX_NONE;
    uint32 Visible=0,Readable=0;
    int32 LastSlot[FCombatRoster::Total]={};
    double Vacated[FCombatRoster::Total]={};
    bool bShadow=false,bGeometryRisk=false;
    void ResetView();
    void Remember(uint64 Id);
    bool Already(uint64 Id) const {return Used.Contains(Id);}
};
}
