#include "Director/BattleDirector.h"

namespace
{
const TCHAR* ScaleName(BattleCinema::EScale Scale)
{
    using BattleCinema::EScale;
    switch(Scale)
    {
    case EScale::Overview:return TEXT("全局 · 阵线");
    case EScale::Front:return TEXT("局部 · 对峙");
    case EScale::Flank:return TEXT("局部 · 迎击");
    case EScale::Return:return TEXT("展开 · 两翼");
    case EScale::End:return TEXT("全局 · 终场");
    default:return TEXT("");
    }
}

const TCHAR* PhaseName(BattleCinema::EScale Scale)
{
    using BattleCinema::EScale;
    switch(Scale)
    {
    case EScale::Overview:return TEXT("overview");
    case EScale::Front:return TEXT("front");
    case EScale::Flank:return TEXT("flank");
    case EScale::Return:return TEXT("return");
    case EScale::End:return TEXT("end");
    default:return TEXT("idle");
    }
}
}

FBattleDirectorDebug FBattleDirector::DescribeShot() const
{
    FBattleDirectorDebug Out;
    if(!bActive)return Out;
    Out.Scene=Pass.bReverse?TEXT("局部 · 后方跟拍"):ScaleName(Pass.Scale);
    Out.Move=Rig.bBlocked?TEXT("抬升避让"):Rig.Lift>5.?TEXT("抬高视线"):
        Rig.Dolly>.08?TEXT("后撤展开"):Rig.Dolly<-.08?TEXT("沿战线推进"):
        FMath::Abs(Rig.Swing)>1.6?TEXT("沿侧面环绕"):Rig.Pan.Size()>50.?TEXT("横向跟移"):TEXT("观察阵地");
    Out.bTransitioning=FMath::Abs(Rig.Dolly)>.13;
    if(Pass.NearSide!=INDEX_NONE)
    {
        Out.Primary=Field.Front.Side[0].Core;
        Out.Secondary=Field.Front.Side[1].Core;
        Out.Story=FString::Printf(TEXT("相隔 %.0f 米   %s   画内蓝 %d · 红 %d"),Field.Front.Separation()*.01,
            Field.Front.Closing>.08?TEXT("靠近"):Field.Front.Closing<-.08?TEXT("拉开"):TEXT("相持"),
            OnScreen[0],OnScreen[1]);
    }
    else Out.Story=FString::Printf(TEXT("战线跨度 %.0f 米   画内蓝 %d · 红 %d"),
        Field.Formation.Spread*.01,OnScreen[0],OnScreen[1]);
    return Out;
}

FDirectorDebugPanel FBattleDirector::DescribePage(int32 Page) const
{
    FDirectorDebugPanel Panel;
    if(!bActive)return Panel;
    const auto& Army=Field.Formation;
    if(Page==0)
    {
        Panel.Heading(TEXT("两队位置 · 画框内人数含被建筑遮住的人物"));
        for(int32 Index=0;Index<2;++Index)
            Panel.Add(FString::Printf(TEXT("%s方   画内 %d / %d   中心   东 %.0f   南 %.0f 米"),
                Index?TEXT("红"):TEXT("蓝"),OnScreen[Index],Army.Count[Index],
                Army.Team[Index].X*.01,Army.Team[Index].Y*.01));
        Panel.Add(FString::Printf(TEXT("离开全景 %.1f 秒    按住空格持续俯瞰"),SinceWide));
    }
    else if(Page==1)
    {
        Panel.Heading(TEXT("阵地与附近支援"));
        if(Pass.NearSide==INDEX_NONE)Panel.Add(TEXT("观察两队全貌，尚未进入局部"));
        else
        {
            for(int32 Side=0;Side<2;++Side)
            {
                const auto& Bank=Field.Front.Side[Side];
                Panel.Add(FString::Printf(TEXT("%s线   %d 人   移速 %.1f 米/秒   %s"),
                    Side?TEXT("红"):TEXT("蓝"),int32(FMath::CountBits(Bank.Members)),Bank.Velocity.Size()*.01,
                    Bank.bStanding?TEXT("仍在接触"):TEXT("有人倒地")));
            }
            Panel.Add(FString::Printf(TEXT("视线 %.0f%%   持续遮挡 %.1f 秒"),Pass.Openness*100.,Pass.Hidden));
        }
    }
    else
    {
        Panel.Heading(TEXT("实机相机"));
        Panel.Add(FString::Printf(TEXT("高度 %.1f 米   距离 %.1f 米   水平视角 %.1f°"),
            Rig.Pose.EyeHeight*.01,Rig.Pose.Radius*.01,Rig.Pose.FOV));
        Panel.Add(FString::Printf(TEXT("朝向 %.1f°   俯角 %.1f°   环绕 %.1f°/秒"),
            Rig.Pose.Look.Yaw,-Rig.Pose.Look.Pitch,Rig.Swing));
        Panel.Add(FString::Printf(TEXT("视点平移 %.1f 米/秒    当前段 %.1f 秒"),Rig.Pan.Size()*.01,Pass.Age));
    }
    return Panel;
}

void FBattleDirector::Trace(IDirectorCameraHost& Host,const FCombatWorldState& World,float Dt) const
{
    const auto& Pose=Rig.Pose;
    const auto Eye=Pose.Eye();
    const auto& Front=Field.Front;
    const bool bLocal=Pass.NearSide!=INDEX_NONE;
    const auto* Person=bLocal?&Field.People[Front.Side[Pass.NearSide].Core]:nullptr;
    const double Rear=Person?(Person->Point-Eye).GetSafeNormal2D().Dot(Person->Forward):0.;
    uint64 Sample=0;
#if WITH_EDITOR
    Sample=Host.RequestCapture(GFrameCounter,World.Time,Pass.Sequence);
#endif
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector camera t=%.4f dt=%.6f seq=%d phase=%s cut=%d edit=%s rear=%.3f ")
        TEXT("actual=(%.2f,%.2f,%.2f) target=(%.2f,%.2f,%.2f) yaw=%.3f pitch=%.3f eye=%.1f radius=%.1f fov=%.2f ")
        TEXT("blue=%d red=%d wide=%d primary=%d secondary=%d near_side=%d light=%.3f blocked=%d finished=%d ")
        TEXT("sample=%llu engineframe=%llu"),
        World.Time,Dt,Pass.Sequence,Pass.bReverse?TEXT("rear"):PhaseName(Pass.Scale),int32(bCut),
        bCut?TEXT("reverse"):TEXT("none"),Rear,Eye.X,Eye.Y,Eye.Z,Pose.Pivot.X,Pose.Pivot.Y,Pose.Pivot.Z,
        Pose.Look.Yaw,Pose.Look.Pitch,Pose.EyeHeight,Pose.Radius,Pose.FOV,OnScreen[0],OnScreen[1],int32(bWide),
        bLocal?Front.Side[0].Core:INDEX_NONE,bLocal?Front.Side[1].Core:INDEX_NONE,Pass.NearSide,
        Pass.Openness,int32(Rig.bBlocked),int32(World.bFinished),
        static_cast<unsigned long long>(Sample),static_cast<unsigned long long>(GFrameCounter));
}
