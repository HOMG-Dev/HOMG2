#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"
#include "CoreGlobals.h"

namespace SnowfordLens
{
const TCHAR* Motivation(const TCHAR* Reason)
{
    struct FReason {const TCHAR* Key; const TCHAR* Text;};
    static constexpr FReason Reasons[]={
        {TEXT("reading"),TEXT("先让观众看清")},{TEXT("confirm"),TEXT("再等一次独立采样")},
        {TEXT("reserve"),TEXT("为即将出现的动作留预算")},{TEXT("credit"),TEXT("剪辑预算不足")},
        {TEXT("moving"),TEXT("当前轨迹尚未落稳")},{TEXT("cut_cap"),TEXT("五秒内已经切过两次")},
        {TEXT("settling"),TEXT("保护落幅")},{TEXT("answer"),TEXT("保留真实后果")},
        {TEXT("answered"),TEXT("同一次受击已看清")},{TEXT("rest"),TEXT("上一拍收束，原位观察")},
        {TEXT("committed"),TEXT("当前投射尚未结束")},{TEXT("evacuation"),TEXT("保持救援动作连续")},
        {TEXT("repeat"),TEXT("同一角度没有新信息")},{TEXT("deadline"),TEXT("赶在动作发生前")},
        {TEXT("late"),TEXT("已错过可用窗口")},{TEXT("safety"),TEXT("恢复可读安全机位")},
        {TEXT("axis"),TEXT("拒绝越轴")},{TEXT("release_unseen"),TEXT("没有拍清真实出手")},
        {TEXT("wait_result"),TEXT("先核实真实结果")},{TEXT("pair_hidden"),TEXT("交火两端无法同时辨认")},
        {TEXT("wait_dust"),TEXT("保持因果线，等烟尘露出实际后果")},
        {TEXT("arm_hidden"),TEXT("手或武器被挡")},{TEXT("missing_result"),TEXT("看不清实际伤者")},
        {TEXT("too_small"),TEXT("主体过小或轮廓受挡")},{TEXT("hidden"),TEXT("主体不可见")},
        {TEXT("hold"),TEXT("维持当前构图")},{TEXT("cut"),TEXT("直切到可读角度")},
        {TEXT("move"),TEXT("一次移动交代新信息")},{TEXT("no_reveal"),TEXT("移动不能揭示新信息")},
        {TEXT("no_gain"),TEXT("维持原镜即可")},{TEXT("opening"),TEXT("建立空间方向")},
        {TEXT("no_progress"),TEXT("复查后暂无更好的行动")},{TEXT("next_beat"),TEXT("同一行动进入下一拍")},
        {TEXT("finish"),TEXT("战斗结算")},{TEXT("district"),TEXT("跨战区需先建立方向")},
        {TEXT("receiver"),TEXT("转入接收侧")},{TEXT("burst"),TEXT("同线短组")},
        {TEXT("no_runway"),TEXT("没有留出跟随和减速空间")},{TEXT("unstable_return"),TEXT("不重切刚丢失的人物")},
        {TEXT("no_follow_through"),TEXT("出膛后看不到落区或后续动作")},{TEXT("incoming_hidden"),TEXT("接收机位看不见来弹")},
        {TEXT("no_receiver"),TEXT("预计落区附近没有可辨人物")},
        {TEXT("late_result"),TEXT("剩余时间不足以看清真实受击者")},
        {TEXT("safe_read"),TEXT("保护刚刚恢复的可读机位")},
        {TEXT("front_hidden"),TEXT("双方位置或通路不清楚")},{TEXT("partner_hidden"),TEXT("施救者与伤员未能同时看清")},
        {TEXT("front_departing"),TEXT("战线即将被遮挡，候选角度不稳定")},
        {TEXT("same_exchange"),TEXT("同一对手的下一轮射击，原地继续看")},
        {TEXT("wait_response"),TEXT("双方都在画面内，给反应和结果留一刀")},
        {TEXT("seek_result"),TEXT("已有确认倒地，短等烟尘和遮挡让开")},
        {TEXT("lane_hidden"),TEXT("火线方向不清楚")},{TEXT("landing_hidden"),TEXT("落区与人物无法同时辨认")},
        {TEXT("departure"),TEXT("主体即将离开当前画面")},{TEXT("exit_risk"),TEXT("主体很快会离开候选画面")},
        {TEXT("no_subject"),TEXT("没有有效主体")},{TEXT("no_fact"),TEXT("没有可拍的行动或后果")},
        {TEXT("event_mismatch"),TEXT("无法核实行动身份")},{TEXT("before_wall"),TEXT("手雷尚未越过障碍")},
        {TEXT("trail"),TEXT("接收机位太靠近火箭尾迹")},{TEXT("release_read"),TEXT("先让观众看清出手")},
        {TEXT("no_handoff"),TEXT("缺少接应关系")},{TEXT("single_front"),TEXT("只看清了一条火线")},
        {TEXT("repeat_wide"),TEXT("近期已经交代过全景")},{TEXT("jump"),TEXT("同一人物角度与大小变化过小")},
        {TEXT("minimum"),TEXT("价值不足以另切一镜")},{TEXT("read_anchor"),TEXT("先看清起始参照")},
        {TEXT("burst_entry"),TEXT("短组启动条件不足")},{TEXT("burst_gap"),TEXT("短组切点不在许可区间")},
        {TEXT("recall"),TEXT("重访之前的机位")},{TEXT("no_safe_view"),TEXT("尚无安全的替代机位")},
        {TEXT("world_anchor"),TEXT("固定在场景中")},{TEXT("rig_adjusted"),TEXT("实机位置发生修正")},
        {TEXT("end_beat"),TEXT("行动收束")},{TEXT("cancelled"),TEXT("行动取消")},
        {TEXT("reverse"),TEXT("人物转向")},{TEXT("stopped"),TEXT("人物停步")},
        {TEXT("path_risk"),TEXT("前方路径有风险")},{TEXT("blocked"),TEXT("路径受阻")},
        {TEXT("settle_end"),TEXT("沿验证过的原曲线自然落稳")},{TEXT("guard_path"),TEXT("逐段检查净空，必要时急停")},
        {TEXT("landed"),TEXT("到达落幅")},
        {TEXT("incidental"),TEXT("顺带交代即可，不另占一镜")},
        {TEXT("one_beat"),TEXT("已经给过一次完整交代")},
        {TEXT("foreground_risk"),TEXT("镜头即将被挡，另找入口")},
        {TEXT("unstable_foreground"),TEXT("收不住人物或第二层")},
        {TEXT("completing"),TEXT("先让这一拍走完")},
        {TEXT("read_beat"),TEXT("先交代正在看的动作")},
        {TEXT("wait_exchange"),TEXT("让交火双方有时间回应")},
        {TEXT("reserved_action"),TEXT("守住已确认风险的出手窗口")},
        {TEXT("viewer_load"),TEXT("刚刚重认过方位，先缓一拍")},
        {TEXT("wait_answer"),TEXT("留出交代正在发生的变化的机会")},
        {TEXT("no_bridge"),TEXT("不把无关的枪声和伤者接在一起")},
        {TEXT("handoff_lost"),TEXT("接手者消失，回到已验证的停点")},
        {TEXT("fallen_canopy"),TEXT("倒树枝叶遮住了机位或人物")},
        {TEXT("smoke_forecast"),TEXT("已出现的烟幕将挡住出手或短航程落区")},
        {TEXT("trail_forecast"),TEXT("前一发的残留尾烟将遮住射手或筒口")},
        {TEXT("stale_target"),TEXT("原交火对象已变")},{TEXT("path_unsafe"),TEXT("路径或画速不合格")}
    };
    if(!Reason)return TEXT("可用");
    for(const auto& Pair:Reasons)if(FCString::Strcmp(Reason,Pair.Key)==0)return Pair.Text;
    return Reason;
}

const TCHAR* QuestionText(const FQuestion& Topic)
{
    if(Topic.bRest)return TEXT("上一拍已结束，守住人物等待新动作");
    if(Topic.bCancelled)return TEXT("动作已取消，只保留人物反应");
    if(Topic.Finishing())return TEXT("战斗结束，哪些人仍在场？");
    if(Topic.bRescue)
    {
        switch(Topic.Stage)
        {
            case EFact::Drag:return TEXT("能把伤员拖到掩体后吗？");
            case EFact::Drop:return TEXT("已经放下，能否开始施救？");
            case EFact::Aid:return TEXT("治疗能否完成？");
            case EFact::Revive:return TEXT("确认伤员已经获救");
            case EFact::Abort:return TEXT("救援中断，谁还在场？");
            default:return TEXT("施救者能否接近伤员？");
        }
    }
    if(Topic.Preparation())return TEXT("能否出手？射向哪里？");
    if(Topic.Flight())return TEXT("落区里的人来得及躲开吗？");
    if(Topic.Impact())return Topic.Victims?TEXT("实际波及的是谁？"):TEXT("未记录人员受伤，保留落区参照");
    if(Topic.SecondLine)return TEXT("两条火线如何相互牵制？");
    if(Topic.bCrossing)return TEXT("谁已穿过路沿，对面还有谁在守？");
    if(Topic.bContext)return TEXT("双方位置与通路发生了什么变化？");
    if(Topic.bLastMan)return TEXT("最后一名在战者能否躲开来火？");
    if(Topic.Outcome())return TEXT("看清实际受击者的反应");
    if(Topic.Intent.bTableau || Topic.Intent.Change==EChange::Incoming)return Changes[int32(Topic.Intent.Change)].Title;
    if(Topic.bMoving)return TEXT("他要穿过哪里，谁在接应？");
    return Topic.bReply?TEXT("谁在还击？"):Topic.Event==EEvent::Duel?TEXT("谁先从掩体撤回？"):TEXT("谁在向哪一侧开火？");
}

void FStudio::Describe(FSnowfordDirectorDebug& Out) const
{
    const auto& Topic=Live.Question;
    Out.Story+=FString::Printf(TEXT("  ·  %s  %s"),CardId(Live.Card),Tempo.Times().Name);
    Out.Scene=Topic.Finishing()?TEXT("战果"):Topic.bRest?TEXT("留镜观察"):Topic.bCancelled?TEXT("取消投射"):
        Topic.Impact()?TEXT("核实爆炸后果"):Topic.Flight()?TEXT("飞行与落区"):CardName(Live.Card);
    Out.Move=Route.Moving()?Limits[int32(Route.Motion)].Label:QuestionText(Topic);
    if(Topic.bPayload)Out.SecondaryRole=Topic.Impact()?TEXT("实际受击"):Topic.bReceiver?TEXT("落区附近"):TEXT("瞄准");
    if(!Topic.bPayload && Topic.Outcome() && !Topic.bRescue && !Topic.bLastMan)
    {
        Out.PrimaryRole=Topic.Fallen?TEXT("倒地"):TEXT("受击");
        Out.SecondaryRole=TEXT("射手");
    }
    if(!Stage.Mode.Enabled() || Topic.bRest || Topic.Finishing())return;
    Out.Story+=FString::Printf(TEXT("  ·  L%d / 拍%d"),Topic.Intent.Level,Stage.Beat);
    if(Topic.Intent.bTableau)
    {
        Out.Scene=Changes[int32(Topic.Intent.Change)].Title;
        Out.PrimaryRole=TEXT("前景");
        Out.SecondaryRole=TEXT("另一端");
    }
    if(Route.Staged() && Route.Moving())Out.Move=Forms[int32(Route.Blocking.Form)].Title;
    else if(!Route.Moving() && !Topic.bPayload && !Topic.bRescue)
        Out.Move=Stage.Read.bPassed?TEXT("第二层已接手，留住动作"):Orders[int32(Stage.Blocking.Order)].Title;
}

FSnowfordDebugPanel FStudio::Page(const FDirector& Director,int32 PageIndex,double Now,
    const ACombatBattleSimulation& Battle) const
{
    FSnowfordDebugPanel Panel;
    const auto& Topic=Live.Question;
    const auto* Known=Memory(Topic.Id);
    const auto People=[](uint32 Mask)
    {
        TArray<FString> Names;
        for(int32 Id=0;Id<FCombatRoster::Total;++Id)
            if(Mask&FCombatWitness::Bit(Id))Names.Add(FDirector::SoldierName(Id));
        return Names.IsEmpty()?FString(TEXT("无")):FString::Join(Names,TEXT("、"));
    };
    const auto Proof=[](uint32 Mask)
    {
        static constexpr const TCHAR* Labels[]={TEXT("人物"),TEXT("来向"),TEXT("关系"),TEXT("动作"),
            TEXT("后果"),TEXT("局势"),TEXT("地标"),TEXT("落区")};
        TArray<FString> Names;
        for(int32 Index=0;Index<UE_ARRAY_COUNT(Labels);++Index)
            if(Mask&(1u<<Index))Names.Add(Labels[Index]);
        return Names.IsEmpty()?FString(TEXT("尚未确认")):FString::Join(Names,TEXT("、"));
    };
    const auto Yes=[](bool Value){return Value?TEXT("是"):TEXT("否");};
    Panel.Heading(FString::Printf(TEXT("%s   %s · %s    计划 %d   切点 %d"),Stage.Mode.Enabled()?TEXT("调度 v2"):TEXT("摄影 v1"),
        CardId(Live.Card),CardName(Live.Card),PlanId,Edit.Number));
    Panel.Add(FString::Printf(TEXT("%s   ·   %s"),QuestionText(Topic),Motivation(Gate)));
    switch(PageIndex)
    {
        case 0:
            if(Stage.Mode.Enabled())
            {
                Panel.Heading(FString::Printf(TEXT("第 %d 拍  L%d  %s"),Stage.Beat,Topic.bRest?0:Topic.Intent.Level,
                    Changes[int32(Topic.Intent.Change)].Title));
                Panel.Add(FString::Printf(TEXT("%s  ·  %s  →  %s"),Orders[int32(Stage.Blocking.Order)].Title,
                    *FDirector::SoldierName(Stage.Blocking.From),*FDirector::SoldierName(Stage.Blocking.To)));
                Panel.Add(FString::Printf(TEXT("起幅 %.2f s    同屏 %.2f s    接收 %.2f s   已接手 %s"),
                    Stage.Read.BestFrom,Stage.Read.Overlap,Stage.Read.BestTo,Yes(Stage.Read.bPassed)));
                Panel.Add(FString::Printf(TEXT("观众已见 %s    地点 %d   回访 %s"),*People(Stage.Readable),
                    Stage.Place,Yes(Topic.Intent.bEcho)));
                Panel.Add(FString::Printf(TEXT("另选 %llu    可回访 %d/2    空间变化 %d"),Stage.RunnerUp,
                    Stage.Echoes.Num(),Stage.Relations.Num()));
                Panel.Add(FString::Printf(TEXT("同框 %s   地标接力 %s   负担 %.2f   持续交锋 %s"),
                    Yes(Stage.Read.bShared),Yes(Stage.Read.bVia),Stage.Load,*People(Stage.Thread.Cast)));
            }
            Panel.Add(FString::Printf(TEXT("问题 %llu   证据 %llu   故事线 %d"),Topic.Id,Topic.ProofId,Director.EditorialThread));
            Panel.Add(Director.Diagnostics.Link);
            Panel.Add(TEXT("要交代：")+Proof(Topic.Wanted));
            Panel.Add(TEXT("已确认：")+Proof(Known?Known->Learned:0));
            Panel.Add(TEXT("下一拍：")+Proof(Topic.Relevant()&~(Known?Known->Learned:0)));
            if(Topic.Due<1000000.)Panel.Add(FString::Printf(TEXT("动作截止 %.3f 秒   还剩 %.2f 秒"),Topic.Due,Topic.Due-Battle.Time));
            Panel.Add(FString::Printf(TEXT("待核战区 %d   已过期或漏播 %d"),Debts.Num(),Missed));
            Panel.Heading(TEXT("实际播出记录"));
            for(const auto& Line:Director.Diagnostics.Timeline)Panel.Add(Line);
            break;
        case 1:
            Panel.Add(FString::Printf(TEXT("原定对象 %s    当前关联 %s   反打许可 %s"),
                *FDirector::SoldierName(Topic.Aimed),*FDirector::SoldierName(Topic.Secondary),Yes(Topic.bReply)));
            for(const auto& Unit:Battle.Units)
            {
                const auto& Track=Tracks[Unit.Id];
                if(!Topic.Includes(Unit.Id) && (!Track.Shot.Serial || Battle.Time-Track.Shot.At>3.5))continue;
                Panel.Heading(FString::Printf(TEXT("%s   巷道 %d   掩体 %d   屏内连续 %.2f 秒"),
                    *FDirector::SoldierName(Unit.Id),Unit.Lane,Unit.Position.Slot,Track.Visible));
                Panel.Add(FString::Printf(TEXT("最近开火 → %s  %.3f 秒   来袭 ← %s  %.3f 秒"),
                    *FDirector::SoldierName(Track.Shot.Target),Track.Shot.Serial?Track.Shot.At:-1.f,
                    *FDirector::SoldierName(Unit.LastIncomingFrom),Unit.LastIncoming));
            }
            for(const auto& Gap:Debts)
                Panel.Add(FString::Printf(TEXT("待核实 %s / %s    %.2f 秒后过期"),*People(Gap.People),*People(Gap.Other),Gap.At+8.-Battle.Time));
            break;
        case 2:
            Panel.Add(FString::Printf(TEXT("决策 %d   当前 %.1f   挑战 %.1f   领先 %+.1f   确认 %d/2"),
                Decision,CurrentValue,Challenger,Margin,Confirmation));
            Panel.Add(TEXT("B 基础 C 可信 F 保鲜 U 紧迫 G 新增 L 续接 M 战区 R 重复"));
            Panel.Lines.Append(Comparison.Lines);
            break;
        case 3:
            Panel.Add(FString::Printf(TEXT("本帧 %s    连续可读 %.2f 秒    丢失 %.2f 秒"),
                Motivation(Screen.Reject),ReadElapsed,MainLost));
            Panel.Add(TEXT("本帧证据：")+Proof(Screen.Bits));
            for(const auto* BodyRead:{&Screen.Near,&Screen.Far})
            {
                Panel.Add(FString::Printf(TEXT("%s   锚 (%.3f, %.3f)   体量 %.1f%%   可见 %d/3"),
                    BodyRead==&Screen.Near?TEXT("近端"):TEXT("另一端"),BodyRead->Centre.Horizontal,
                    BodyRead->Centre.Vertical,BodyRead->Size*100.,int32(BodyRead->Points)));
                Panel.Add(FString::Printf(TEXT("轮廓 %s    手势 %s    结果尺寸 %s    边距 %.3f"),
                    Yes(BodyRead->bClear),Yes(BodyRead->bHand),Yes(BodyRead->bOutcome),BodyRead->Margin));
            }
            if(Known)Panel.Add(FString::Printf(TEXT("关系 %.2f / 0.30   后果 %.2f / 0.40   局势 %.2f / 0.50"),
                Known->Seconds[2],Known->Seconds[4],Known->Seconds[5]));
            Panel.Lines.Append(Director.Diagnostics.Frame.Lines);
            break;
        case 4:
            if(Stage.Mode.bMotion)
            {
                if(Stage.Blocking.bDepth)
                {
                    const auto Height=[&](int32 Id)
                    {
                        if(Id==Topic.Near())return Screen.Near.Size*100.;
                        return Id==(Topic.bReceiver?Topic.Primary:Topic.Secondary)?Screen.Far.Size*100.:0.;
                    };
                    Panel.Add(FString::Printf(TEXT("长焦纵深  %.1f°    前后层 %d / %d    现场占高 %.1f%% / %.1f%%"),
                        Applied.FOV,Stage.Blocking.From,Stage.Blocking.To,Height(Stage.Blocking.From),Height(Stage.Blocking.To)));
                }
                Panel.Add(FString::Printf(TEXT("调度 %s    守 %.2f   当前 %.2f    可留原端 %s"),
                    Forms[int32(Stage.Blocking.Form)].Title,Stage.Blocking.Still,Stage.Blocking.Merit,Yes(Stage.Blocking.bFallback)));
                Panel.Add(FString::Printf(TEXT("预定显露 %s  %.2f 秒    两人已同框 %s    完成交接 %s"),
                    Yes(Stage.Blocking.bReveal),Stage.Blocking.RevealAt,Yes(Stage.Read.bShared),Yes(Stage.Read.bPassed)));
                if(Route.Staged())Panel.Add(FString::Printf(TEXT("机身 %.0f%%    视线 %.0f%%    相差 %+.2f 秒    弧 %.1f°"),
                    100.*Route.Fraction(Route.Elapsed),100.*Route.Gaze(Route.Elapsed),
                    Route.GazeStart-Route.BodyStart,FMath::RadiansToDegrees(Route.ArcRadians)));
            }
            Panel.Add(FString::Printf(TEXT("%s   %.2f / %.2f 秒    %s"),
                Limits[int32(Route.Motion)].Label,Route.Elapsed,Route.Duration,
                FCString::Strcmp(Stop,TEXT("committed"))==0?TEXT("沿已选轨迹运动"):Motivation(Stop)));
            Panel.Add(FString::Printf(TEXT("主轴 (%.2f,%.2f,%.2f)   行程 %.2f m   制动 %.2f m"),
                Route.Axis.X,Route.Axis.Y,Route.Axis.Z,Route.Distance,Route.Speed*Route.Brake*.5));
            Panel.Add(FString::Printf(TEXT("申请 %s"),*(Eye(Requested)*.01).ToCompactString()));
            Panel.Add(FString::Printf(TEXT("实机 %s"),*(Eye(Applied)*.01).ToCompactString()));
            Panel.Add(FString::Printf(TEXT("偏差 %.2f cm / %.2f°    偏出死区 %.2f 秒"),LastError,AngleError,Drift));
            if(bMeasured)Panel.Add(FString::Printf(TEXT("线速 %.2f m/s    角速 %.2f°/s   参照 %.3f 宽/秒"),LastSpeed,LastAngular,LastFlow));
            else Panel.Add(TEXT("首帧、切点或长帧：不跨帧求导"));
            if(LastJerk>=0.)Panel.Add(FString::Printf(TEXT("加速度 %.2f m/s²   加加速度 %.2f m/s³"),LastAcceleration,LastJerk));
            Panel.Add(FString::Printf(TEXT("路径峰值 %.3f 宽/秒   出现在 %.2f 秒"),Route.WorstFlow,Route.WorstAt));
            if(Route.RevealPeople)Panel.Add(FString::Printf(TEXT("展开目标 %s   已入画 %s"),
                *People(Route.RevealPeople),*People(Route.RevealPeople&Screen.People)));
            Panel.Lines.Append(Director.Diagnostics.Lens.Lines);
            break;
        case 5:
            if(Stage.Mode.bStories)Panel.Add(FString::Printf(TEXT("具名预留 %llu  →  %s    剩余 %.2f 秒"),
                Stage.Reservation.Id,*FDirector::SoldierName(Stage.Reservation.Receiver),
                FMath::Max(0.,Stage.Reservation.Until-Battle.Time)));
            Panel.Add(FString::Printf(TEXT("%s %.2f 秒   即时 %.3f   平滑 %.3f   预测 %.3f"),
                Tempo.Times().Name,Tempo.Age(),Tempo.Raw,Tempo.Heat,Tempo.Forecast));
            Panel.Add(FString::Printf(TEXT("预算 %.2f/6   预留 %.2f    五秒内切点 %d/2"),Edit.Credit,Edit.Reserve,Edit.Count(Now)));
            Panel.Add(FString::Printf(TEXT("有效读图 %.2f/%.2f 秒   复查 %.2f 秒   落稳 %.2f 秒"),
                Edit.Read,Tempo.Times().Read,Tempo.Times().Review,Tempo.Times().Settle));
            Panel.Add(FString::Printf(TEXT("保护还剩 %.2f 秒   普通切最早 %.2f 秒后"),
                FMath::Max(0.,FMath::Max(Edit.ProtectedUntil,HoldUntil)-Now),
                FMath::Max3(0.,Tempo.Times().Read-Edit.Read,FMath::Max(Edit.Recent.Num()>1?Edit.Recent.Last(1)+5.:0.,
                    FMath::Max(Edit.ProtectedUntil,HoldUntil))-Now)));
            Panel.Add(FString::Printf(TEXT("短组新增 %d/2    冷却 %.2f 秒"),Edit.BurstCuts,FMath::Max(0.,Edit.NextBurst-Now)));
            break;
        case 6:
            if(Chains.IsEmpty())Panel.Add(TEXT("当前没有已核实的投射或救援行动"));
            for(int32 Index=Chains.Num()-1;Index>=0;--Index)
            {
                const auto& Story=Chains[Index];
                const auto& Fact=Story.Fact;
                Panel.Heading(FString::Printf(TEXT("%s %llu  %s → %s  %s"),Story.bRescue?TEXT("救援"):
                    Story.bRocket?TEXT("RPG"):TEXT("破片雷"),Story.Id,*FDirector::SoldierName(Fact.Source),
                    *FDirector::SoldierName(Fact.Target),Story.Id==Topic.Id?TEXT("正在拍摄"):TEXT("战况记录")));
                if(Story.bRescue)
                {
                    if(Stage.Mode.bStories)Panel.Add(FString::Printf(TEXT("可读 %.2f 秒    动作 %.2f 秒    让出焦点 %s"),
                        Story.Together,Story.Helping,Yes(Story.Explained>=0.)));
                    Panel.Add(FString::Printf(TEXT("开始 %.2f  最新 %.2f   %s"),Story.Started,Fact.At,
                        Fact.Kind==EFact::Revive?TEXT("救起"):Fact.Kind==EFact::Abort?TEXT("中断"):Fact.Kind==EFact::Drop?TEXT("放下"):
                        Fact.Kind==EFact::Drag?TEXT("拖行"):Fact.Kind==EFact::Aid?TEXT("治疗"):TEXT("接近")));
                    continue;
                }
                if(Stage.Mode.bStories)Panel.Add(FString::Printf(TEXT("落区 %s   直达 %s    持续风险 %s   指定 %s"),
                    *People(Story.Possible),*People(Story.Exposed),*People(Story.Confirmed),Yes(Fact.bPlayerStrike)));
                Panel.Add(FString::Printf(TEXT("准备 %.2f 秒   出手可见 %s    取消 %s   漏证 %s"),
                    Story.ReadGesture,Yes(Story.bSawRelease),Yes(Fact.Kind==EFact::Cancel),Yes(Story.bTelemetryGap)));
                if(Story.bReleased)Panel.Add(FString::Printf(TEXT("可切 %.3f–%.3f   %s   飞行切 %s"),
                    Story.Window.Earliest,Story.Window.Latest,Story.Window.Latest<Story.Window.Earliest?TEXT("空窗"):TEXT("需验画面"),
                    Yes(Story.bFlightCut)));
                if(Story.Impact())Panel.Add(FString::Printf(TEXT("实际 %s   倒地 %s   已读 %s"),
                    *People(Fact.Affected),*People(Fact.Fallen),*People(Story.Observed)));
            }
            break;
    }
    return Panel;
}

void FStudio::RecordPlan(const FFrame& Frame,const FPlan& Plan)
{
    const auto& Topic=Plan.Question;
    const auto& Scorecard=Plan.Rank;
    if(Frame.Cine.bDebug)
    {
        if(Plan.Choice==EChoice::Hold)
            Comparison.Heading(FString::Printf(TEXT("%s → %s   %s   事件 %llu"),*FDirector::SoldierName(Topic.Primary),
                *FDirector::SoldierName(Topic.Secondary),Topic.Intent.bTableau?Changes[int32(Topic.Intent.Change)].Title:
                Events[int32(Topic.Event)].Label,Topic.Id));
        Comparison.Add(FString::Printf(TEXT("%s  %s·%d   %.1f 分   %s"),
            Plan.Choice==EChoice::Cut?TEXT("切"):Plan.Choice==EChoice::Move?TEXT("走"):TEXT("守"),
            CardId(Plan.Card),Plan.Variant,Scorecard.Value(),Motivation(Plan.Reject)));
        if(Plan.bValid)Comparison.Add(FString::Printf(TEXT("B%.0f C%.2f F%.2f U%.2f G%.2f L%.0f M%.0f R%.0f"),
            Scorecard.Base,Scorecard.Confidence,Scorecard.Fresh,Scorecard.Urgency,Scorecard.Gain,
            Scorecard.Link,Scorecard.Context,Scorecard.Repeat));
    }
    if(!Frame.bTrace)return;
    if(Stage.Mode.Enabled())StageOffer(Frame,Plan);
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector proposal t=%.4f shadow=%d decision_id=%d question_id=%llu proof_id=%llu event=%s primary=%d secondary=%d variant=%d card=%s choice=%s B=%.0f C=%.2f F=%.4f U=%.4f G=%.4f L=%.0f M=%.0f R=%.0f score=%.3f wanted=%u gain=%u shift=%.4f remaining=%.4f reject=%s"),
        Frame.Time,int32(Frame.bShadow),Decision,Topic.Id,Topic.ProofId,Topic.Name(),
        Topic.Primary,Topic.Secondary,Plan.Variant,CardId(Plan.Card),ChoiceName(Plan.Choice),Scorecard.Base,
        Scorecard.Confidence,Scorecard.Fresh,Scorecard.Urgency,Scorecard.Gain,Scorecard.Link,Scorecard.Context,
        Scorecard.Repeat,Scorecard.Value(),Topic.Wanted,Plan.Gain,Plan.Shift,Plan.Remaining,
        Plan.Reject?Plan.Reject:TEXT("none"));
}

void FStudio::RecordEntry(const FFrame& Frame,const FCandidate& Previous,bool bInitial,bool bContinued,int32 PreviousThread)
{
    const auto& Cine=Frame.Cine;
    const auto& Shot=Cine.Current;
    const auto& Topic=Live.Question;
    if(Frame.bTrace)
        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector plan t=%.4f shadow=%d decision_id=%d plan_id=%d edit_id=%d seq=%d question_id=%llu proof_id=%llu event=%s primary=%d secondary=%d card=%s variant=%d winner=%s action=%s reason=%s score=%.3f cost=%.2f credit=%.3f cut=%d opening=%d recovery=%d bridge=%d expected=%u margin=%.2f axis=(%.3f,%.3f,%.3f) distance_m=%.3f duration=%.3f brake_m=%.3f worst_flow=%.4f worst_at=%.3f safety_basis=%s lost_before=%.4f"),
            Frame.Time,int32(Frame.bShadow),Decision,PlanId,Edit.Number,Cine.TraceShotIndex,Topic.Id,Topic.ProofId,
            Topic.Name(),Shot.Primary,Shot.Secondary,CardId(Live.Card),Live.Variant,
            ChoiceName(Live.Choice),Limits[int32(Route.Motion)].Name,Gate,Live.Rank.Value(),Live.Request.Cost(),
            Edit.Credit,int32(bAppliedCut),int32(bInitial),int32(Live.bRecovery),int32(Live.bBridge),Live.Reading.Bits,
            Margin,Route.Axis.X,Route.Axis.Y,Route.Axis.Z,Route.Distance,Route.Duration,Route.Speed*Route.Brake*.5,
            Route.WorstFlow,Route.WorstAt,!Live.bRecovery?TEXT("none"):
                Live.bCollision?TEXT("collision"):TEXT("lost"),Live.LostBefore);
    if(Frame.bShadow || Topic.bRest || (Topic.bPayload && Previous.Kind==ESnowfordDirectorShot::Ordnance &&
        Previous.Key==Shot.Key && !bInitial))return;
    const FVector Origin=Eye(Frame.View),Target=Eye(Cine.TargetPose);
    float Before=0.f,After=0.f;
    const bool bAxis=!bInitial && !Topic.bContext &&
        FDirector::CrossesAxis(Frame.Battle.Units,Previous,Shot,Frame.View,&Before,&After);
    const auto* Move=bAppliedCut?TEXT("cut"):Route.Moving()?TEXT("truck"):TEXT("action-match");
    const double Distance=FVector::Dist(Origin,Target);
    const double Yaw=FDirector::AngleDistance(Frame.View.Look.Yaw,Cine.TargetPose.Look.Yaw);
    const double LensDelta=FMath::Abs(Frame.View.FOV-Cine.TargetPose.FOV);
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector shot=%d prev=%d score=%.1f prevscore=%.1f primary=%d secondary=%d transition=%s reason=%s holdmove=%s intent=%s beat=%s thread=%d thread_continue=%d visual_bridge=%d new_info=%d contacts=%d importance=%.2f confidence=%.2f distance=%.0f travel=%.0f yawdelta=%.1f heightdelta=%.0f seconds=%.2f from=(%.0f,%.0f,%.0f) goal=(%.0f,%.0f,%.0f) fromyaw=%.1f goalyaw=%.1f focus=(%.0f,%.0f) height=%.0f yaw=%.1f hold=%.2f t=%.2f stage=%d single=%d quick=%d reframe=%d axis_from=%.1f axis_to=%.1f axisflip=%d release_in=%.2f anchorhop=%.0f urgent=%d major=%d prevlost=%.2f prevkey=%llu key=%llu seq=%d hard_initial=%d hard_force=%d hard_action=%d hard_far=%d hard_stale=%d hard_result=%d hard_no_previous=%d hard_storey=0 hard_ordnance=%d hard_single_subject=0 subject_velocity_cut=0 path_rejected=0 planned=%.2f max_time=%.2f lens_delta=%.2f card=%s plan_id=%d"),
        int32(Shot.Kind),bInitial?-1:int32(Previous.Kind),Shot.Score,Previous.Score,Shot.Primary,Shot.Secondary,Move,
        Gate,Limits[int32(Route.Motion)].Name,FDirector::EditorialIntent(Shot),FDirector::EditorialBeat(Shot),Cine.EditorialThread,
        int32(bContinued && PreviousThread==Cine.EditorialThread),int32(Live.bBridge),int32(Live.Gain!=0),Cine.Contacts.Num(),
        Shot.Importance,Shot.Confidence,FVector::Dist(Shot.Focus,Previous.Focus),Distance,Yaw,FMath::Abs(Origin.Z-Target.Z),
        bAppliedCut?0.:Route.Duration,Origin.X,Origin.Y,Origin.Z,Target.X,Target.Y,Target.Z,Frame.View.Look.Yaw,
        Cine.TargetPose.Look.Yaw,Shot.Focus.X,Shot.Focus.Y,Cine.TargetPose.EyeHeight,Cine.TargetPose.Look.Yaw,
        Tempo.Times().Review,Frame.Time,int32(Shot.Stage),int32(Shot.bSingleSubject),Cine.QuickShotCount,int32(Live.bRecall),
        Before,After,int32(bAxis),Shot.Stage==1?Shot.PredictedSeconds:-1.f,FVector::Dist2D(Shot.Focus,Previous.Focus),
        int32(Shot.bUrgent),int32(Topic.Outcome()),Cine.LostCompositionSeconds,Previous.Key,Shot.Key,Cine.TraceShotIndex,
        int32(bInitial && bAppliedCut),int32(Live.bRecovery),int32(Shot.bUrgent && bAppliedCut),
        int32(bAppliedCut && Distance>280.),int32(Live.bRecovery),int32(Topic.Finishing() && bAppliedCut),
        int32(bInitial),int32(Topic.bPayload && bAppliedCut),Route.Duration,Limits[int32(Route.Motion)].Longest,
        LensDelta,CardId(Live.Card),PlanId);
}

void FStudio::RecordFrame(const FFrame& Frame) const
{
    const auto& Topic=Live.Question;
    const auto* Story=Chain(Topic.Id);
    const auto* Known=Memory(Topic.Id);
    const auto& ActorInfo=Tracks[Topic.Primary];
    const auto& Soldier=Frame.Battle.Units[Topic.Primary];
    const FVector Position=Eye(Applied),Goal=Eye(Requested);
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector evidence t=%.4f now=%.5f engineframe=%llu shadow=%d seq=%d thread=%d decision_id=%d plan_id=%d edit_id=%d question_id=%llu event_uid=%llu proof_id=%llu near=%d secondary=%d participant_mask=%u event=%s stage=%d card=%s motion=%s cut=%d valid=%d actor=%d actual_target=%d last_incoming_from=%d proof_time=%.4f aimed=%d affected=%u eligible_victims=%u observed_victims=%u victim_frame=%u wanted=%u learned=%u proof_mask=%u anchor_uv=(%.4f,%.4f) visible_height=%.4f min_margin=%.4f gesture_clear=%d lost=%.4f observed_sec=%.4f read=%.4f X=%.5f I=%.5f forecast=%.5f phase=%d phase_age=%.2f credit=%.4f reserve=%.2f actual_cuts_5s=%d gate=%s winner=%.2f margin=%.2f missed=%d debts=%d pose_requested=(%.2f,%.2f,%.2f) pose_applied=(%.2f,%.2f,%.2f) rig_error=%.3f angle_error=%.3f speed=%.5f turn=%.4f accel=%.4f jerk=%.4f static_ref_flow=%.5f stop=%s cut_earliest=%.4f cut_latest=%.4f release_seen=%d ball_read=%d"),
        Frame.Time,Frame.Now,static_cast<unsigned long long>(GFrameCounter),int32(Frame.bShadow),Frame.Cine.TraceShotIndex,
        Frame.Cine.EditorialThread,Decision,PlanId,Edit.Number,Topic.Id,Story?Story->Id:Topic.ProofId,Topic.ProofId,
        Topic.Near(),Topic.Secondary,Screen.People|(Screen.Near.bPresent?FCombatWitness::Bit(Topic.Near()):0u)|
            (Screen.Far.bPresent?FCombatWitness::Bit(Topic.bReceiver?Topic.Primary:Topic.Secondary):0u),Topic.Name(),
        int32(Topic.Stage),CardId(Live.Card),MovingNow()?Limits[int32(Route.Motion)].Name:TEXT("hold"),
        int32(bAppliedCut),int32(Screen.bValid),Topic.Primary,ActorInfo.Shot.Serial?ActorInfo.Shot.Target:-1,
        Soldier.LastIncomingFrom,ActorInfo.Shot.Serial?ActorInfo.Shot.At:-1.f,Topic.Aimed,Topic.Victims,
        CurrentVictims(Topic.ProofId,Topic.Victims),Story?Story->Observed:0u,Screen.Victims,Topic.Wanted,
        Known?Known->Learned:0u,Screen.Bits,
        Screen.Near.Centre.Horizontal,Screen.Near.Centre.Vertical,Screen.Near.Size,Screen.Margin,int32(Screen.Near.bHand),
        MainLost,ReadElapsed,Edit.Read,Tempo.Raw,Tempo.Heat,Tempo.Forecast,int32(Tempo.Phase),Tempo.Age(),
        Edit.Credit,Edit.Reserve,Edit.Count(Frame.Now),Gate,Challenger,Margin,Missed,Debts.Num(),
        Goal.X,Goal.Y,Goal.Z,Position.X,Position.Y,Position.Z,LastError,AngleError,LastSpeed,LastAngular,
        LastAcceleration,LastJerk,LastFlow,Stop,Story?Story->Window.Earliest:-1.,Story?Story->Window.Latest:-1.,
        int32(Story && Story->bSawRelease),int32(Story && Story->bBallReadable));
}

void FStudio::RecordOutcome(const FFrame& Frame,FChain& Story)
{
    if(Story.bReported || Story.Active())return;
    Story.bReported=true;
    if(!Frame.bTrace)return;
    const auto& Fact=Story.Fact;
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector predicted_vs_observed t=%.4f shadow=%d event_uid=%llu source=%d aimed=%d payload=%s ended=%.4f selected=%d release=%.4f visible=%d flight_cut=%d earliest=%.4f latest=%.4f result_cut=%d affected=%u fallen=%u observed_victims=%u cancel=%d gap=%d drift=%d gesture=%d airborne=%d result=%s"),
        Frame.Time,int32(Frame.bShadow),Story.Id,Fact.Source,Fact.Target,
        Story.bRescue?TEXT("rescue"):Story.bRocket?TEXT("rpg"):TEXT("frag"),Fact.At,int32(Story.bHadFocus),
        Story.bReleased?Fact.Release:-1.f,int32(Story.bSawRelease),int32(Story.bFlightCut),Story.Window.Earliest,
        Story.Window.Latest,int32(Story.bResultCut),Fact.Affected,Fact.Fallen,Story.Observed,int32(Fact.Kind==EFact::Cancel),
        int32(Story.bTelemetryGap),int32(Story.bDrifted),int32(Story.bReadLaunch),int32(Story.bBallReadable),
        Story.bTelemetryGap?TEXT("unknown"):
        Fact.Kind==EFact::Expired?TEXT("expired"):Fact.Kind==EFact::Cancel?TEXT("cancel"):
        Fact.Kind==EFact::Abort?TEXT("abort"):Fact.Kind==EFact::Revive?TEXT("revive"):!Fact.Affected?TEXT("no_damage"):
        Story.Observed==Fact.Affected?TEXT("read"):Story.Observed?TEXT("partial"):TEXT("unknown"));
}

void FStudio::ReportHits(const FFrame& Frame)
{
    for(const auto& Fact:Facts)
    {
        if(Fact.Kind!=EFact::Shot || !Fact.Affected || Fact.Serial<=ReportedHit)continue;
        if(Frame.Time-Fact.At<(Stage.Mode.bStories && Fact.Fallen?3.2:2.2))break;
        ReportedHit=Fact.Serial;
        const uint64 Id=Fact.Serial|(uint64(1)<<61);
        const auto* Evidence=Memory(Id);
        const uint32 SeenMask=Evidence?Evidence->Learned:0;
        const bool bReadResult=(SeenMask&uint32(SnowfordLens::Result))!=0;
        if(Frame.bTrace)
            UE_LOG(LogTemp,Display,TEXT("SnowfordDirector predicted_vs_observed t=%.4f shadow=%d event_uid=%llu source=%d aimed=%d payload=rifle ended=%.4f selected=%d release=%.4f visible=%d flight_cut=0 earliest=-1 latest=-1 result_cut=%d affected=%u fallen=%u observed_victims=%u cancel=0 gap=0 drift=0 result=%s"),
                Frame.Time,int32(Frame.bShadow),Fact.Serial,Fact.Source,Fact.Target,Fact.At,
                int32(Stage.Mode.bStories?Evidence && Evidence->bFocused:Evidence!=nullptr),Fact.At,int32(bReadResult),
                int32(Stage.Mode.bStories?Evidence && Evidence->bCutTo:bReadResult),
                Fact.Affected,Fact.Fallen,bReadResult?Fact.Affected:0u,
                bReadResult?TEXT("read"):TEXT("unknown"));
    }
}
}
