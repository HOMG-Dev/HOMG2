#pragma once

#include "Snowford/SnowfordDirector.h"
#include "Combat/CombatTypes.h"

namespace SnowfordLens
{
enum class ECard : uint8 {A01,A02,A03,A04,B01,B02,B03,B04,C01,C02,D01,D02,D03,E01,Player,Safe};
enum class EEvent : uint8 {Opening,Aim,Fire,Duel,Cross,Break,Rescue,AidResult,RpgReady,FragReady,Released,Impact,Wound,Down,Turn,Smoke,Finish};
enum class EPhase : uint8 {Quiet,Contest,Build,Crest,Settle};
enum class EMotion : uint8 {Reveal,Push,Run,Lift,District,Join,Hold};
enum class EChoice : uint8 {Hold,Move,Cut};
enum EProof : uint32 {Actor=1,Direction=2,Relation=4,Action=8,Result=16,Front=32,Landmark=64,Landing=128};

struct FRange
{
    double Default,Min,Max;
    double Limit(double Value) const {return FMath::Clamp(Value,Min,Max);}
};
struct FCard
{
    const TCHAR* Code;
    const TCHAR* Label;
    ESnowfordDirectorShot Kind;
    FRange Fov,Height,Depth,Azimuth;
    double Horizontal,Vertical,MinBar,MaxBar;
};
inline constexpr FCard Cards[]={
    {TEXT("A01"),TEXT("守墙口"),ESnowfordDirectorShot::Micro,{55,48,62},{1.6,1.15,2.1},{6,4.5,8},{32,20,58},0.34,0.55,0.32,0.62},
    {TEXT("A02"),TEXT("肩后瞄线"),ESnowfordDirectorShot::OverShoulder,{63,56,70},{1.9,1.55,2.45},{4.6,3.8,6.2},{16,8,25},0.28,0.57,0.39,0.72},
    {TEXT("A03"),TEXT("隔街压缩"),ESnowfordDirectorShot::Tactical,{37,24,42},{2.45,1.8,4.2},{15.05,12,26},{15,7,21},0.32,0.57,0.2,0.42},
    {TEXT("A04"),TEXT("斜看交火"),ESnowfordDirectorShot::Tactical,{52,44,60},{3.3,2.1,5.8},{11.5,8,19},{27,16,50},0.3,0.57,0.17,0.43},
    {TEXT("B01"),TEXT("柱边揭示"),ESnowfordDirectorShot::Micro,{50,42,58},{1.74,1.35,2.4},{6.5,5.5,11},{18,10,34},0.34,0.55,0.28,0.61},
    {TEXT("B02"),TEXT("迎面退拍"),ESnowfordDirectorShot::Micro,{60,52,68},{1.45,1.2,2.2},{6.8,5,10},{163,145,174},0.38,0.54,0.25,0.56},
    {TEXT("B03"),TEXT("并行交接"),ESnowfordDirectorShot::Tactical,{58,50,66},{1.6,1.2,3.6},{8.4,6,14},{88,68,110},0.36,0.54,0.18,0.48},
    {TEXT("B04"),TEXT("越墙展开"),ESnowfordDirectorShot::Tactical,{45,38,53},{1.75,1.4,3.5},{16,12,24},{20,10,38},0.36,0.59,0.14,0.36},
    {TEXT("C01"),TEXT("一街两线"),ESnowfordDirectorShot::Tactical,{48,36,60},{9,5,22},{34,23,70},{29,14,55},0.33,0.63,0.045,0.18},
    {TEXT("C02"),TEXT("两翼定向"),ESnowfordDirectorShot::Establishing,{55,44,72},{64,32,175},{145,75,305},{42,18,75},0.32,0.6,0.009,0.055},
    {TEXT("D01"),TEXT("举筒与落点"),ESnowfordDirectorShot::Ordnance,{64,56,70},{2.65,2.3,4.5},{6,4.6,8.5},{33,24,45},0.27,0.6,0.26,0.55},
    {TEXT("D02"),TEXT("扬臂越墙"),ESnowfordDirectorShot::Ordnance,{56,48,63},{1.95,1.55,2.6},{4.7,4.1,6.8},{26,18,49},0.3,0.56,0.36,0.7},
    {TEXT("D03"),TEXT("接收侧见证"),ESnowfordDirectorShot::Ordnance,{46,36,58},{2.45,1.55,5.5},{10.8,8,19},{50,26,76},0.6,0.55,0.16,0.46},
    {TEXT("E01"),TEXT("同框拖救"),ESnowfordDirectorShot::Rescue,{54,46,62},{1.45,1.1,3.2},{7.6,5.8,11},{66,36,105},0.38,0.54,0.23,0.52},
};
inline constexpr const TCHAR* CardName(ECard Card)
{
    return Card==ECard::Player?TEXT("玩家机位"):Card==ECard::Safe?TEXT("安全定向"):Cards[int32(Card)].Label;
}
inline constexpr const TCHAR* CardId(ECard Card)
{
    return Card==ECard::Player?TEXT("player"):Card==ECard::Safe?TEXT("safe"):Cards[int32(Card)].Code;
}
struct FEvent
{
    const TCHAR* Key;
    double Base,Confidence,TTL;
    const TCHAR* Label;
};
inline constexpr FEvent Events[]={
    {TEXT("opening"),44,1,0,TEXT("首次定向／真实路线变化")},
    {TEXT("aim"),18,0.62,1.2,TEXT("单向瞄准")},
    {TEXT("fire"),34,0.9,1.6,TEXT("在掩体处开火或有依据的单侧承压")},
    {TEXT("duel"),46,1,2,TEXT("互有确证的来火")},
    {TEXT("cross"),50,0.9,1.5,TEXT("当前正在穿越暴露路段")},
    {TEXT("break"),70,1,2.5,TEXT("可核验的突破或多人退让")},
    {TEXT("rescue"),54,1,0,TEXT("实际拖救或治疗")},
    {TEXT("aidResult"),62,1,2.5,TEXT("放下、救活或救治中断")},
    {TEXT("rpgReady"),52,0.65,0,TEXT("举筒，尚未发射")},
    {TEXT("fragReady"),50,0.65,0,TEXT("扬臂，尚未离手")},
    {TEXT("released"),68,1,0,TEXT("真实出手或已在飞行")},
    {TEXT("impact"),42,1,1.2,TEXT("爆炸，尚无人员战果")},
    {TEXT("wound"),66,1,2.2,TEXT("确认受伤")},
    {TEXT("down"),76,1,2.5,TEXT("确认倒地或失去战斗力")},
    {TEXT("turn"),84,1,3.2,TEXT("两个以上关联倒地或末名在战者受威胁")},
    {TEXT("smoke"),0,0,0,TEXT("无关联烟雾、空地、弹坑、战略点")},
    {TEXT("finish"),100,1,0,TEXT("交代战斗结果")}
};
struct FTiming
{
    const TCHAR* Name;
    double Read,Review,Passive,Settle;
};
inline constexpr FTiming Timing[]={
    {TEXT("平静"),3.2,6.8,2.2,1.15},
    {TEXT("对峙"),2.5,5.2,1.6,0.9},
    {TEXT("升级"),1.85,4,1.2,0.7},
    {TEXT("高潮"),1.35,2.8,0.85,0.55},
    {TEXT("余波"),2.4,4.6,1.6,1.05},
};
struct FLimits
{
    const TCHAR* Name;
    const TCHAR* Label;
    double Speed,Accel,Jerk,Turn,TurnAccel,TurnJerk,Flow,Shortest,Longest,Travel;
};
inline constexpr FLimits Limits[]={
    {TEXT("reveal"),TEXT("单程显露"),0.75,1,5,6,11,45,0.18,1.25,3.2,1.2},
    {TEXT("push"),TEXT("短推确认"),0.85,1.2,6,5,10,40,0.16,1.4,3.1,1},
    {TEXT("run"),TEXT("伴跑制动"),3.6,3.2,10,10,22,82,0.34,1.1,4.8,10},
    {TEXT("lift"),TEXT("越墙展开"),2.1,1.8,6,8,14,52,0.24,2.2,4.8,4.5},
    {TEXT("district"),TEXT("街区显露"),4.8,3.6,12,6,12,48,0.2,1.6,3.6,8},
    {TEXT("join"),TEXT("同场连接"),2.2,2.6,10,10,20,78,0.3,0.9,2.4,2.8},
    {TEXT("hold"),TEXT("守住机位"),0,0,0,0,0,0,0,0,0,0}
};
inline constexpr const TCHAR* ChoiceName(EChoice Choice)
{
    return Choice==EChoice::Hold?TEXT("hold"):Choice==EChoice::Move?TEXT("move"):TEXT("cut");
}

struct FRank
{
    double Base=0.,Confidence=0.,Fresh=0.,Urgency=0.,Gain=0.,Link=0.,Context=0.,Repeat=0.;
    double Value() const
    {
        return Base*Confidence*Fresh+16.*Urgency+14.*Gain+8.*Link+10.*Context-12.*Repeat;
    }
    static int32 Information(uint32 Bits)
    {
        return int32(bool(Bits&Actor))+int32(bool(Bits&Direction))+2*int32(bool(Bits&Relation))+
            2*int32(bool(Bits&Action))+3*int32(bool(Bits&Result))+3*int32(bool(Bits&Front));
    }
    static FRank Score(EEvent Event,double Age,double Remaining,uint32 NewBits,bool bLink,bool bContext,bool bRepeat,
        double Lifetime=-1.)
    {
        const auto& Row=Events[int32(Event)];
        const double Span=Lifetime>0.?Lifetime:Row.TTL;
        if(Row.Base<=0. || Age<-.001 || (Span>0. && Age>=Span) || Remaining<0.)return {};
        return {Row.Base,Row.Confidence,Span>0.?1.-.5*FMath::Max(0.,Age)/Span:1.,
            FMath::Clamp(1.-Remaining/1.2,0.,1.),FMath::Min(1.,Information(NewBits)/3.),
            double(bLink),double(bContext),double(bRepeat)};
    }
};

struct FTempo
{
    EPhase Phase=EPhase::Quiet,Pending=EPhase::Quiet;
    int32 Tick=0,Entered=0,TransitionCount=0,CrestCount=0,ExitCount=0;
    double Heat=0.,Raw=0.,Trend=0.,Forecast=0.;
    bool bBatch=false;
    const FTiming& Times() const {return Timing[int32(Phase)];}
    double Age() const {return .1*(Tick-Entered);}
    void Sample(double Signal,bool bAction,bool bMultiple);
    void Advance(double Time,TConstArrayView<FCombatWitness> Facts,bool bPreparing,bool bVerified=false);
};

struct FWindow
{
    double Earliest=-1.,Latest=-1.;
    static FWindow For(bool bRocket,double Released,double Expected)
    {
        return {Released+(bRocket?.18:.32),Expected-(bRocket?.36+.10:.65+.15)};
    }
    bool Contains(double Time) const {return Earliest>=0. && Time>=Earliest && Time<=Latest;}
};

struct FEdit
{
    double Credit=4.,Reserve=.6,Last=-100.,ProtectedUntil=-100.,Landed=-100.;
    TArray<double,TInlineAllocator<4>> Recent;
    double Read=0.,BurstAt=-100.,NextBurst=-100.;
    int32 BurstCuts=0,Number=0;
    void Refill(double Step,double Forecast,bool bPreparing);
    int32 Count(double Now) const
    {
        int32 Total=0;
        for(double At:Recent)if(Now-At<5.-1.e-5)++Total;
        return Total;
    }
    void EndBurst(double Now);
    struct FRequest
    {
        EChoice Choice=EChoice::Hold;
        bool bReset=false,bResult=false,bDue=false,bFlight=false,bBurst=false,bOverride=false,bOpening=false;
        bool bTravel=false;
        double Cost() const
        {
            const double Splice=Choice==EChoice::Cut && !bOpening?(bReset?1.6:1.):0.;
            return Splice+(Choice==EChoice::Move || bTravel?.35:0.);
        }
    };
    const TCHAR* Veto(const FRequest& Request,double Now,const FTempo& Tempo,bool bMoving) const;
    void Commit(const FRequest& Request,double Now);
};

struct FProjection
{
    double Horizontal=9.,Vertical=9.,Depth=-1.;
    bool Inside(double MinX=.12,double MinY=.12,double MaxX=.88,double MaxY=.86) const
    {
        return Depth>1. && Horizontal>=MinX && Horizontal<=MaxX && Vertical>=MinY && Vertical<=MaxY;
    }
    double Distance(const FProjection& Other,double Aspect) const
    {
        return FMath::Sqrt(FMath::Square(Horizontal-Other.Horizontal)+FMath::Square((Vertical-Other.Vertical)/Aspect));
    }
    double Margin() const
    {
        return FMath::Min(FMath::Min(Horizontal,1.-Horizontal),FMath::Min(Vertical,1.-Vertical));
    }
};

double MinimumTime(EMotion Move,double Metres,double Degrees);
FProjection Project(const FSnowfordDirectorPose& View,const FVector& Eye,const FVector& Point,double Aspect);
bool SeedLens(const FVector& Anchor,double Height,double Depth,double Bearing,double Fov,double Aspect,
    double Horizontal,double Vertical,FVector& Eye,FRotator& Look);
}
