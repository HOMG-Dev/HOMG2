#include "Snowford/SnowfordDirector.h"
#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"

namespace
{
const TCHAR* DebugFlag(bool bSet)
{
    return bSet?TEXT("是"):TEXT("否");
}

FString TimeSince(double Time,double Stamp)
{
    return Stamp<0.?FString(TEXT("无")):FString::Printf(TEXT("%.2f 秒前"),FMath::Max(0.,Time-Stamp));
}
}

FString FSnowfordDirector::SoldierName(int32 Id)
{
    if(Id<0 || Id>=FCombatRoster::Total)return TEXT("—");
    return FString::Printf(TEXT("%s%d"),FCombatRoster::TeamFor(Id)?TEXT("红"):TEXT("蓝"),FCombatRoster::NumberFor(Id)+1);
}

const TCHAR* FSnowfordDirector::IntentName(EIntent Intent)
{
    switch(Intent)
    {
        case EIntent::Establish:return TEXT("交代局势");
        case EIntent::Explain:return TEXT("交代关系");
        case EIntent::Scale:return TEXT("展示纵深");
        case EIntent::Act:return TEXT("跟随行动");
        case EIntent::React:return TEXT("观察反应");
        case EIntent::Anticipate:return TEXT("预判出手");
        case EIntent::Follow:return TEXT("跟随投射");
        case EIntent::Impact:return TEXT("交代后果");
        case EIntent::Rescue:return TEXT("关注救援");
        case EIntent::Resolve:return TEXT("展示战果");
    }
    return TEXT("—");
}

const TCHAR* FSnowfordDirector::LiveBeat() const
{
    if(Current.Stage==1 && bSawRelease)return Current.bSmokeWait?TEXT("等待穿烟"):TEXT("出手收尾");
    if(Current.Stage==3 && !Current.bImpactSubject)return TEXT("爆点");
    return EditorialBeat(Current,true);
}

void FSnowfordDirector::RecordDebugBeat(float Time)
{
    const bool bNewShot=Diagnostics.LastSequence!=TraceShotIndex;
    const bool bNewPair=Viewer.bReadPair && (bNewShot || !Diagnostics.bPair);
    const bool bNewOutcome=Viewer.bReadOutcome && (bNewShot || !Diagnostics.bOutcome);
    const FString Beat=LiveBeat();
    if(!bNewShot && (Beat!=Diagnostics.LastBeat || bCameraTraceCut))
    {
        Diagnostics.Decision=FString::Printf(TEXT("%s · %s"),bCameraTraceCut?TEXT("行动内切镜"):TEXT("原镜跟进"),*Beat);
        Diagnostics.DecisionTime=Time;
    }
    if(bNewShot || Beat!=Diagnostics.LastBeat || bCameraTraceCut || bNewPair || bNewOutcome)
    {
        const FString Thread=Current.Kind==ESnowfordDirectorShot::Establishing ||
            Current.Kind==ESnowfordDirectorShot::Result?TEXT("全局"):FString::Printf(TEXT("线%d"),EditorialThread);
        const TCHAR* Action=bNewOutcome?TEXT("结果可读"):bNewPair?TEXT("关系可读"):*Beat;
        const FString People=Current.Primary<0?FString():SoldierName(Current.Primary)+
            (Current.Secondary<0?FString():TEXT(" / ")+SoldierName(Current.Secondary));
        Diagnostics.Timeline.Insert(FString::Printf(TEXT("%6.2f   %s  #%d    %s%s    %s"),
            Time,*Thread,TraceShotIndex,bCameraTraceCut?TEXT("切 · "):TEXT(""),Action,*People),0);
        if(Diagnostics.Timeline.Num()>40)Diagnostics.Timeline.Pop(EAllowShrinking::No);
        Diagnostics.LastBeat=Beat;
        Diagnostics.LastSequence=TraceShotIndex;
    }
    Diagnostics.bPair=Viewer.bReadPair;
    Diagnostics.bOutcome=Viewer.bReadOutcome;
}

void FSnowfordDirector::RecordPayload(const ACombatBattleSimulation& Battle)
{
    auto& Payload=Diagnostics.Payload;
    if(Payload.Lines.IsEmpty())
    {
        Payload.Heading(FString::Printf(TEXT("%.2f 秒  ·  #%d   %s  %s    目标 %s"),
            Battle.Time,TraceShotIndex,*SoldierName(Current.Primary),Current.bRocket?TEXT("RPG"):TEXT("手雷"),
            Current.Stage==3?TEXT("未跟拍准备"):*SoldierName(Current.Secondary)));
        Payload.Add(FString::Printf(TEXT("行动键 %llu    同区来袭 %s    连发 %s"),
            Current.Key,DebugFlag(Current.bIncoming),DebugFlag(Current.bSalvo)));
        if(Current.Stage==1)Payload.Add(FString::Printf(TEXT("预计 %.2f 秒后出手    原机位准备 %s"),
            Current.PredictedSeconds,DebugFlag(Current.bOnSubject)));
    }
    if(Current.Stage!=3)return;
    const auto* Blast=Battle.Blasts.FindByPredicate([this](const auto& Item)
    {
        return OrdnanceKey(Item.Owner,Item.Kind,Item.StoryStamp)==Current.Key;
    });
    if(!Blast)return;
    Payload.Add(FString::Printf(TEXT("%.2f 秒  爆点 (%.1f, %.1f, %.1f) m"),
        Blast->Born,Blast->Origin.X*.01,Blast->Origin.Y*.01,Blast->Origin.Z*.01));
    FString Names;
    for(int32 Id:Blast->Affected)Names+=TEXT("  ")+SoldierName(Id);
    Payload.Add(FString::Printf(TEXT("实际受击 %d 人%s"),Blast->Affected.Num(),*Names));
}

void FSnowfordDirector::RecordChoices(const TArray<FCandidate>& Candidates,const TArray<FRank>& Ranks,float Time)
{
    Diagnostics.DecisionTime=Time;
    auto& Panel=Diagnostics.Choices;
    Panel.Lines.Reset();
    TArray<int32> Order;
    int32 Valid=0;
    bool bQuick=false;
    for(int32 Index=0;Index<Ranks.Num();++Index)
    {
        Order.Add(Index);
        Valid+=int32(!Ranks[Index].Rejection);
        bQuick|=Ranks[Index].Quick.IsSet();
    }
    const auto Value=[&](int32 Index)
    {
        const auto& Rank=Ranks[Index];
        return bQuick?Rank.Quick.Get(-FLT_MAX):Rank.Score.Get(-FLT_MAX);
    };
    Order.StableSort([&](int32 Left,int32 Right){return Value(Left)>Value(Right);});
    Panel.Heading(FString::Printf(TEXT("%.2f 秒  ·  #%d 后的%s评选   初筛 %d / %d"),
        Time,TraceShotIndex,bQuick?TEXT("快切"):TEXT("常规"),Valid,Order.Num()));
    Panel.Add(TEXT("按得分排序，最高分不等于必切。分项为增减值。"));
    for(int32 Index:Order)
    {
        const auto& Shot=Candidates[Index];
        const auto& Rank=Ranks[Index];
        const FString Result=Rank.Rejection?FString(Rank.Rejection):
            Value(Index)==-FLT_MAX?FString(TEXT("未入快切")):FString::Printf(TEXT("%.1f 分"),Value(Index));
        Panel.Heading(FString::Printf(TEXT("%s  /  %s    %s · %s    %s"),*SoldierName(Shot.Primary),
            *SoldierName(Shot.Secondary),IntentName(Shot.Intent),EditorialBeat(Shot,true),*Result));
        Panel.Add(FString::Printf(TEXT("基分 %.1f    热度 %.2f    置信 %.2f    紧急 %s"),
            Shot.Score,Shot.Importance,Shot.Confidence,DebugFlag(Shot.bUrgent)));
        Panel.Add(FString::Printf(TEXT("预判同框 %s    衔接 %s    反打 %s    新信息 %s"),
            DebugFlag(Shot.bShowsPair),DebugFlag(Shot.bVisualBridge),DebugFlag(Shot.bReply),DebugFlag(Shot.bNewInformation)));
        if(Rank.Score.IsSet())Panel.Add(FString::Printf(TEXT("节奏 %+.1f   叙事 %+.1f   空间等 %+.1f   重复 -%.1f"),
            Rank.Pace,Rank.Story,Rank.Space,Rank.Repeat));
        if(Rank.Quick.IsSet())Panel.Add(FString::Printf(TEXT("快切调整 %+.1f"),Rank.Quick.GetValue()-Shot.Score));
    }
}

FSnowfordDebugPanel FSnowfordDirector::DescribePage(int32 Page,double Now,const ACombatBattleSimulation& Battle) const
{
    using EKind=ESnowfordDirectorShot;
    FSnowfordDebugPanel Panel;
    if(!bActive || !bHasShot)
    {
        Panel.Add(FString::Printf(TEXT("等待空闲    距接管至少 %.1f 秒"),FMath::Max(0.,3.-(Now-LastPlayerActivity))));
        return Panel;
    }
    if(Studio && !Studio->IsShadow())return Studio->Page(*this,Page,Now,Battle);
    const float Time=Battle.Time;
    const auto Remaining=[Now](double End){return FMath::Max(0.,End-Now);};
    const auto Append=[&](const FSnowfordDebugPanel& Other){Panel.Lines.Append(Other.Lines);};
    const bool bWide=Current.Kind==EKind::Establishing;
    const bool bPayload=Current.Kind==EKind::Ordnance;
    const auto Decision=[&]()
    {
        Panel.Heading(FString::Printf(TEXT("最近决策  ·  %.2f 秒"),Diagnostics.DecisionTime));
        Panel.Add(Diagnostics.Decision);
    };
    const auto LaneDetails=[&](const FContact& Lane)
    {
        Panel.Heading(FString::Printf(TEXT("%s → %s   热度 %.2f    趋势 %+.2f/s    置信 %.2f"),
            *SoldierName(Lane.Source),*SoldierName(Lane.Target),Lane.Heat,Lane.Trend,Lane.Confidence));
        Panel.Add(FString::Printf(TEXT("证据 %s    接近 %+.2f m/s    互射 %s"),
            *TimeSince(Time,Lane.LastEvidence),Lane.Closing*.01,DebugFlag(Lane.bCounterfire)));
        Panel.Add(FString::Printf(TEXT("近期瞄准 %s    对其开火 %s    对方记录来袭 %s"),
            DebugFlag(Lane.bAimed),DebugFlag(Lane.bFired),DebugFlag(Lane.bIncoming)));
        Panel.Add(FString::Printf(TEXT("目标受压 %s    有人撤退 %s    伤亡 %s"),
            DebugFlag(Lane.bPinned),DebugFlag(Lane.bWithdrawal),DebugFlag(Lane.bCasualty)));
        Panel.Add(FString::Printf(TEXT("关系 %s    行动 %s    后果 %s"),*TimeSince(Time,Lane.LastRead),
            *TimeSince(Time,Lane.LastAction),*TimeSince(Time,Lane.LastOutcome)));
    };
    switch(Page)
    {
        case 0:
        {
            Panel.Heading(Diagnostics.Link);
            if(EditorialThread>0)
            {
                Panel.Add(FString::Printf(TEXT("线内人物 %s / %s    续接窗口剩 %.1f 秒"),
                    *SoldierName(EditorialThreadPrimary),*SoldierName(EditorialThreadSecondary),Remaining(EditorialThreadLast+16.)));
                Panel.Add(FString::Printf(TEXT("行动键 %llu"),EditorialAction));
            }
            Panel.Add(FString::Printf(TEXT("入镜：%s    已拍 %.2f 秒"),*Diagnostics.Reason,Now-Diagnostics.EntryAt));
            Panel.Add(FString::Printf(TEXT("预判：衔接 %s    反打 %s    新信息 %s    同框 %s"),
                DebugFlag(Current.bVisualBridge),DebugFlag(Current.bReply),DebugFlag(Current.bNewInformation),DebugFlag(Current.bShowsPair)));
            if(bWide)Panel.Add(FString::Printf(TEXT("双方同屏 %.2f 秒    上次交代局势 %s"),Viewer.Pair,*TimeSince(Time,Viewer.LastContext)));
            else Panel.Add(FString::Printf(TEXT("本镜已读：交火关系 %s    结果 %s    当前交火 %d 条"),
                DebugFlag(Viewer.bReadPair),DebugFlag(Viewer.bReadOutcome),Contacts.Num()));
            Decision();
            if(const auto* Lane=FindContact(Current.Primary,Current.Secondary))LaneDetails(*Lane);
            Panel.Heading(TEXT("故事时间线  ·  战斗秒 / 线 / 镜头 / 节点 / 人物"));
            for(const FString& Event:Diagnostics.Timeline)Panel.Add(Event);
            break;
        }
        case 1:
        {
            Panel.Heading(FString::Printf(TEXT("交火记录 %d 条    方向按最近瞄准、开火或来袭"),Contacts.Num()));
            Panel.Add(TEXT("正值为靠近，负值为远离。末行为上次已读时间。"));
            const auto* Selected=FindContact(Current.Primary,Current.Secondary);
            if(Selected)LaneDetails(*Selected);
            else Panel.Add(TEXT("本镜无对应交火记录。"));
            for(const auto& Lane:Contacts)if(&Lane!=Selected)LaneDetails(Lane);
            break;
        }
        case 2:
        {
            Decision();
            Panel.Add(FString::Printf(TEXT("入镜 %.1f 分    紧急 %s    重大打断 %s    新动作 %s"),
                Current.Score,DebugFlag(Current.bUrgent),DebugFlag(IsMajorInterrupt(Current)),DebugFlag(Current.bFreshAction)));
            Panel.Add(FString::Printf(TEXT("入镜热度 %.2f    置信 %.2f    当前键 %llu"),
                Current.Importance,Current.Confidence,Current.Key));
            if(Diagnostics.Choices.Lines.IsEmpty())Panel.Add(TEXT("尚无常规候选轮次。"));
            else Append(Diagnostics.Choices);
            break;
        }
        case 3:
        {
            Append(Diagnostics.Frame);
            Panel.Add(TEXT("坐标原点在画面中心，向右、向上为正，边缘为 ±1。"));
            Panel.Heading(TEXT("持续可读  ·  估计值，不代表观众实际注意力"));
            if(bWide)Panel.Add(FString::Printf(TEXT("全景双方同屏 %.2f / 0.50 秒"),Viewer.Pair));
            else
            {
                Panel.Add(FString::Printf(TEXT("主拍 %.2f 秒    关联 %.2f 秒    确认阈值 0.20 秒"),Viewer.Primary,Viewer.Secondary));
                Panel.Add(FString::Printf(TEXT("当前可读人物 %s / %s"),*SoldierName(Viewer.VisibleA),*SoldierName(Viewer.VisibleB)));
                Panel.Add(FString::Printf(TEXT("交火关系 %.2f 秒    本镜曾读到 %s"),Viewer.Pair,DebugFlag(Viewer.bReadPair)));
                Panel.Add(FString::Printf(TEXT("后果 %.2f 秒    本镜曾读到 %s    反应中断 %.2f 秒"),
                    Viewer.Outcome,DebugFlag(Viewer.bReadOutcome),Viewer.ReactionGap));
                if(Current.bImpactSubject)Panel.Add(TEXT("有受击者：只看见爆点不算已读。"));
            }
            Panel.Add(FString::Printf(TEXT("上次交代局势 %s"),*TimeSince(Time,Viewer.LastContext)));
            Panel.Add(TEXT("投影与视线按本帧估算；持续计时另查人物和间距。"));
            break;
        }
        case 4:
        {
            Append(Diagnostics.Lens);
            Panel.Add(FString::Printf(TEXT("跟跑 %s    预摇 %+.1f°    迎面俯仰 %+.1f°"),
                DebugFlag(Current.bTrackRunner),Current.RunnerPan,Current.ApproachTilt));
            Panel.Add(FString::Printf(TEXT("火线滑动 %+.2f m    主体速度 %.2f m/s    楼层 %d"),
                Current.ContactTravel*.01,SubjectVelocity.Size()*.01,Current.Storey));
            Append(Diagnostics.Entry);
            break;
        }
        case 5:
        {
            Panel.Heading(TEXT("战场节奏  ·  使用相机时钟"));
            Panel.Add(FString::Printf(TEXT("强度 %.2f    趋势 %+.2f/s    预算 %.2f / 12"),RhythmIntensity,RhythmTrend,RhythmBudget));
            Panel.Add(FString::Printf(TEXT("本镜成本 %.2f    静息 %.2f 秒    局部章节 %.2f 秒"),
                Current.bReframe?0.f:ShotCost(Current)*(bQuickShot?.55f:1.f),PassiveSeconds,bHasLocalAnchor?Now-LocalStarted:0.));
            Panel.Add(FString::Printf(TEXT("当前阶段 %.2f 秒    规划 %.2f 秒    转场剩 %.2f 秒"),
                FMath::Max(0.,Now-ShotStarted),ShotMotionDuration,bTransitioning?FMath::Max(0.f,TransitionDuration-TransitionElapsed):0.f));
            Panel.Add(FString::Printf(TEXT("常规持镜参考 %.2f 至 %.2f 秒    构图失效 %.2f 秒"),
                ShotMinimumHold(Current.Kind,RhythmIntensity),ShotMaximumHold(Current.Kind,RhythmIntensity),LostCompositionSeconds));
            Panel.Heading(TEXT("切换保护与快切"));
            Panel.Add(FString::Printf(TEXT("最近直切 %s    前次 %s"),*TimeSince(Now,LastCut),*TimeSince(Now,PreviousCut)));
            Panel.Add(FString::Printf(TEXT("读图保护 %s    中景锁 %.2f 秒    反应锁 %.2f 秒"),
                DebugFlag(NeedsReadingTime(Now)),Current.Kind==EKind::Tactical?Remaining(TacticalLockUntil):0.,Remaining(Current.ReactionUntil)));
            Panel.Add(FString::Printf(TEXT("快切第 %d 镜    %s %s    冷却剩 %.2f 秒"),QuickShotCount,
                bQuickShot?TEXT("可续"):TEXT("可开"),DebugFlag(bQuickShot?CanContinueQuickSequence(Now):CanBeginQuickSequence(Now)),
                Remaining(NextQuickSequence)));
            Panel.Add(FString::Printf(TEXT("距全景计时 %s    局部 %s    越肩 %s"),*TimeSince(Now,LastMacro),*TimeSince(Now,LastDetail),*TimeSince(Now,LastShoulder)));
            Panel.Add(FString::Printf(TEXT("倒地 %s    留镜剩 %.2f 秒    换构图 %s"),
                *SoldierName(Current.FallenId),Remaining(Current.FallUntil),*TimeSince(Now,LastReframe)));
            Decision();
            break;
        }
        case 6:
        {
            Panel.Heading(bPayload?TEXT("当前投射链"):TEXT("当前未跟拍投射"));
            if(bPayload)
            {
                Panel.Add(FString::Printf(TEXT("阶段 %d  ·  %s    捕捉到出手事件 %s"),int32(Current.Stage),LiveBeat(),DebugFlag(bSawRelease)));
                Panel.Add(FString::Printf(TEXT("落区机位 %s    等待穿烟 %s    等待接近 %s"),
                    DebugFlag(Current.bPassView),DebugFlag(Current.Stage==1 && Current.bSmokeWait),
                    DebugFlag(Current.Stage==2 && Current.bAwaitingApproach)));
                if(Current.bRocket && Current.Stage==2)
                {
                    Panel.Add(FString::Printf(TEXT("火箭 %.1f%%    跟移 %.1f%%    入镜 %.1f%%"),
                        RocketTrackProgress*100.f,RocketDollyProgress*100.f,RocketTrackStartProgress*100.f));
                    Panel.Add(FString::Printf(TEXT("入镜可见落点 %s    退回备用机位 %s    偏移 %.2f m"),
                        DebugFlag(bRocketLandingVisibleAtEntry),DebugFlag(bRocketTrackFallback),RocketTrackOffset.Size()*.01));
                }
                if(Current.Stage==3)Panel.Add(FString::Printf(TEXT("结果目标 %s    已读 %s    失去反应 %.2f 秒"),
                    Current.bImpactSubject?*SoldierName(Current.Secondary):TEXT("爆点"),DebugFlag(Viewer.bReadOutcome),Viewer.ReactionGap));
            }
            Panel.Add(FString::Printf(TEXT("上次准备 %s    上次出手 %s"),*TimeSince(Now,LastPreparation),*TimeSince(Now,LastRelease)));
            Panel.Heading(TEXT("救援与倒地"));
            Panel.Add(FString::Printf(TEXT("续拍 %s    重找机位 %s    治疗 %s    救援结束 %.2f 秒"),
                DebugFlag(Current.bReturn),DebugFlag(Current.bRecovery),DebugFlag(Current.bTreating),RescueEndAge));
            Panel.Add(FString::Printf(TEXT("中断救援键 %llu    倒地人物 %s"),InterruptedRescue,*SoldierName(Current.FallenId)));
            Panel.Heading(TEXT("最近跟拍记录  ·  战斗时钟"));
            if(Diagnostics.Payload.Lines.IsEmpty())Panel.Add(TEXT("本次接管尚未跟拍投射。"));
            else Append(Diagnostics.Payload);
            break;
        }
    }
    return Panel;
}
