#include "Snowford/SnowfordHUD.h"
#include "Snowford/SnowfordMode.h"
#include "Snowford/SnowfordUIStyle.h"
#include "Combat/CombatBattle.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "CanvasItem.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
using ECtl=EDeploymentControl;
const FLinearColor Ivory=SnowfordUI::Amber(),Parchment=SnowfordUI::Paper(),Dim=SnowfordUI::Muted();
const FLinearColor BlackWash=SnowfordUI::Ink(5,10,16,.80f),DeploymentDivider=SnowfordUI::Divider();
const FLinearColor Signal[]={SnowfordUI::Team(0),SnowfordUI::Team(1)};
const FLinearColor Denied=SnowfordUI::Warning();
const TCHAR* SideName(int Team){return Team?TEXT("红方"):TEXT("蓝方");}

// Indices into the two glyph strips in T_Deployment.
enum class EMark
{
    Shield=0, Locate=1, Flag=5, Frag=8, Smoke=9, Round=10, Hall=11, Square=12,
    Warning=15, Health=16, Cohesion, Stamina, Suppression, Play, Help, Pause, Pin, Reset, Undo, Check
};

// Draw and hit-test from the same logical rectangles, including the viewport's actual scale.
struct FFieldPanel
{
    ASnowfordHUD& HUD;
    UCanvas& Screen;
    UTexture2D* Art;
    TArray<FDeploymentRegion>& Hits;
    const FSnowfordDeployment& Input;
    float S;
    FBox2D Rect(float X,float Y,float W,float H) const
    {
        return FBox2D(FVector2D(X,Y)*S,FVector2D(X+W,Y+H)*S);
    }

    void Area(float X,float Y,float W,float H,ECtl Kind=ECtl::Panel,int32 Id=INDEX_NONE)
    {
        Hits.Add({Rect(X,Y,W,H),{Kind,Id}});
    }
    void Fill(float X,float Y,float W,float H,FLinearColor Color) const
    {
        if(W<=0 || H<=0)return;
        const int32 L=FMath::RoundToInt(X*S),T=FMath::RoundToInt(Y*S);
        HUD.DrawRect(Color,L,T,FMath::Max(1,FMath::RoundToInt((X+W)*S)-L),FMath::Max(1,FMath::RoundToInt((Y+H)*S)-T));
    }
    void Stroke(FVector2D A,FVector2D B,FLinearColor Color,float Weight=1.f) const
    {
        const FVector2D Delta=(B-A)*S;
        if(!Art || Delta.SizeSquared()<.1)return;
        const float Thickness=FMath::Max(1.4f,Weight*S);
        HUD.DrawTexture(Art,A.X*S,A.Y*S-Thickness*.5f,Delta.Size(),Thickness,
            .765625f,.25f,.0625f,.0625f,Color,BLEND_Translucent,1.f,false,
            FMath::RadiansToDegrees(FMath::Atan2(Delta.Y,Delta.X)),FVector2D(0,.5));
    }
    void Label(const FString& Text,float X,float Y,float Size,FLinearColor Color,bool Bold=false) const
    {
        const float Pt=FMath::Max(6.f,Size*S);
        FCanvasTextItem T(FVector2D(FMath::RoundToInt(X*S),FMath::RoundToInt(Y*S)),
            FText::FromString(Text),SnowfordUI::Font(Pt,Bold),Color);
        T.bCentreX=T.bCentreY=true;
        Screen.DrawItem(T);
    }
    void Stamp(float X,float Y,float W,float H,float U,float V,float UW,float VH,FLinearColor C=FLinearColor::White) const
    {
        if(!Art)return;
        const int32 L=FMath::RoundToInt(X*S),T=FMath::RoundToInt(Y*S);
        HUD.DrawTexture(Art,L,T,FMath::RoundToInt((X+W)*S)-L,FMath::RoundToInt((Y+H)*S)-T,
            U/1024.f,V/512.f,UW/1024.f,VH/512.f,C);
    }
    void Mark(EMark Icon,float X,float Y,float Size,FLinearColor C) const
    {
        const int32 I=int32(Icon);
        Stamp(X-Size*.5,Y-Size*.5,Size,Size,(I<16?I:I-12)*64,I<16?256:448,64,64,C);
    }
    void Weapon(bool Heavy,float X,float Y,float W,FLinearColor C) const
    {
        Stamp(X-W*.5,Y-W*.1875,W,W*.375,Heavy?768:512,0,256,96,C);
    }
    // A compact graphite backing and crisp bracketed edges. The active state
    // has a physically longer accent, not merely a different tint.
    void Panel(float X,float Y,float W,float H,int Style=0,float Alpha=1.f) const
    {
        if(W<=0 || H<=0)return;
        const float Line=1.f/S;
        const auto C=Style==2?SnowfordUI::Ink(29,45,53,.94f):Style==1?SnowfordUI::Ink(10,20,26,.92f):SnowfordUI::Panel();
        Fill(X,Y,W,H,C.CopyWithNewOpacity(C.A*Alpha));
        const auto Edge=DeploymentDivider.CopyWithNewOpacity(Alpha*(Style==3?.75f:Style==2?.65f:.38f));
        Fill(X,Y,W,Line,Edge);
        Fill(X,Y+H-Line,W,Line,Edge);
        const float Bracket=FMath::Min(6.f,H*.20f);
        Fill(X,Y,Line,Bracket,Edge);
        Fill(X+W-Line,Y,Line,Bracket,Edge);
        Fill(X,Y+H-Bracket,Line,Bracket,Edge);
        Fill(X+W-Line,Y+H-Bracket,Line,Bracket,Edge);
        if(Style==3)
        {
            Fill(X,Y,W,2*Line,Ivory.CopyWithNewOpacity(Alpha));
            Fill(X,Y,2*Line,Bracket*1.6f,Ivory.CopyWithNewOpacity(Alpha));
            Fill(X+W-2*Line,Y,2*Line,Bracket*1.6f,Ivory.CopyWithNewOpacity(Alpha));
        }
        else if(Style==2)
            Fill(X,Y,W*.40f,2*Line,Parchment.CopyWithNewOpacity(Alpha));
    }

    // The peripheral helmet rim is only a few pixels at either end. Rectangles
    // containing data and hit targets remain flat, upright and readable.
    void VisorEdge(float W,float H) const
    {
        const float Gutter=6.f;
        for(float Side:{-1.f,1.f})
        {
            const float X=Side<0?Gutter:W-Gutter;
            Stroke(FVector2D(X,H*.19f),FVector2D(X+Side*4.f,H*.11f),BlackWash,2.f);
            Stroke(FVector2D(X,H*.19f),FVector2D(X+Side*4.f,H*.11f),Ivory.CopyWithNewOpacity(.30f),.9f);
            Stroke(FVector2D(X,H*.81f),FVector2D(X+Side*4.f,H*.89f),BlackWash,2.f);
            Stroke(FVector2D(X,H*.81f),FVector2D(X+Side*4.f,H*.89f),Ivory.CopyWithNewOpacity(.30f),.9f);
        }
        Fill(18,H-8,W-36,1.f/S,Ivory.CopyWithNewOpacity(.46f));
    }
    bool Over(float X,float Y,float W,float H) const
    {
        return !Input.bDragging && Rect(X,Y,W,H).IsInsideOrOn(Input.Pointer);
    }
    // A single miniature weapon marker is used on both the map and the roster.
    void Badge(const FCombatFighter& F,float X,float Y,float W,float H,ECtl Kind)
    {
        const bool Picked=Input.Selected==F.Id;
        const bool Hot=Input.Hover.IsUnit() && Input.Hover.Id==F.Id && !Input.bDragging;
        const bool Heavy=F.Kit.IsHeavy();
        const auto Team=Signal[F.Team];
        Panel(X,Y,W,H,Picked?3:Hot?2:1,Picked || Hot?1.f:.93f);
        if(Picked)
        {
            Fill(X+2,Y+4,2,H-8,Ivory);
            Fill(X+W-4,Y+4,2,H-8,Ivory);
        }
        Label(FString::FromInt(F.Number+1),X+8,Y+H*.376f,8.8f,Picked?Team:Parchment,true);
        Weapon(Heavy,X+W*.5f+5.f,Y+H*.48f,W-17,Picked?Ivory:Parchment);
        Fill(X+14,Y+H-5,W-19,2,Team);
        Area(X-1.5f,Y-1.5f,W+3,H+3,Kind,F.Id);
    }
    void Tip(const FString& Text,float X,float Y,float W)
    {
        Panel(X-W*.5f,Y-14,W,28,1);
        Area(X-W*.5f,Y-14,W,28);
        Label(Text,X,Y-.8f,10.5f,Parchment);
    }
    void Button(ECtl Control,EMark Icon,float X,float Y,float W,float H,bool Enabled=true)
    {
        const bool Hot=Enabled && Over(X,Y,W,H);
        const bool Down=Hot && Input.Pressed.Control==Control;
        const bool Start=Control==ECtl::Start;
        const float Mid=Y+H*.5f+(Down?1.f:0.f);
        const auto Color=Enabled?Parchment:Dim.CopyWithNewOpacity(.68f);
        Panel(X,Y,W,H,Start?3:Hot?2:0,Down?.86f:Enabled?1.f:.8f);
        if(Start)
        {
            if(Hot)Fill(X+5,Y+H-3,W-10,2.f/S,Parchment);
            Mark(Icon,X+27,Mid,15,Color);
            Label(TEXT("开始游戏"),X+W*.5f+12,Mid-1,13.5f,Color);
        }
        else
        {
            Mark(Icon,X+W*.5f,Mid-1.f,19,Color);
            if(!Enabled)
                Fill(X+W*.42f,Y+H-7.f,W*.16f,2.f/S,Dim.CopyWithNewOpacity(.72f));
            else if(Hot)
                Fill(X+6,Y+H-3.f,W-12,2.f/S,Parchment);
        }
        Area(X,Y,W,H,Enabled?Control:ECtl::Panel);
    }
};
}

ASnowfordHUD::ASnowfordHUD()
{
    static ConstructorHelpers::FObjectFinder<UTexture2D> Atlas(TEXT("/Game/Combat/UI/T_Deployment.T_Deployment"));
    DeploymentArt=Atlas.Object;
}

void ASnowfordHUD::DrawCommandPanel(float X,float Y,float Width,float Height,float Scale)
{
    const auto* PC=Cast<ASnowfordController>(PlayerOwner);
    if(!PC || !Canvas || Scale<=0)return;
    FFieldPanel P{*this,*Canvas,DeploymentArt.Get(),Regions,PC->DeploymentState(),Scale};
    P.Panel(X/Scale,Y/Scale,Width/Scale,Height/Scale);
}

void ASnowfordHUD::DrawDeployment(ASnowfordController& PC,ACombatBattleSimulation& B)
{
    const auto& D=PC.DeploymentState();
    if(!B.Units.IsValidIndex(D.Selected))return;
    const auto& Unit=B.Units[D.Selected];
    const float SX=Canvas->SizeX,SY=Canvas->SizeY;
    const float S=FMath::Min3(SX/1160.f,SY/620.f,FMath::Clamp(FMath::Min(SX/1536.f,SY/864.f),.86f,2.5f));
    if(S<=0.f)return;
    const float W=SX/S,H=SY/S,CX=W*.5f,Margin=18.f;
    FFieldPanel P{*this,*Canvas,DeploymentArt.Get(),Regions,D,S};
    const auto World=[&PC,S](FVector Where,FVector2D& Pixel)
    {
        if(!PC.ProjectWorldLocationToScreen(Where,Pixel,true))return false;
        Pixel/=S;
        return true;
    };
    const bool IsHeavy=Unit.Kit.IsHeavy();
    const float CardY=H-Margin-111,MenuX=W-Margin-282;
    const float Base=H-Margin-42;
    constexpr float RosterSpan=FCombatRoster::SquadSize*47-3;
    const bool HelpHot=P.Over(MenuX,Base,42,42);
    const bool UndoHot=P.Over(MenuX+45,Base,42,42);
    const bool ResetHot=P.Over(MenuX+90,Base,42,42);
    P.VisorEdge(W,H);
    TArray<FBox2D> Used;
    Used.Add(P.Rect(Margin-3,Margin-3,RosterSpan+6,62));
    Used.Add(P.Rect(W-Margin-RosterSpan-3,Margin-3,RosterSpan+6,62));
    Used.Add(P.Rect(CX-128,Margin-3,256,37));
    Used.Add(P.Rect(0,CardY-5,315,136));
    Used.Add(P.Rect(MenuX-5,H-68,304,68));
    if(HelpHot)Used.Add(P.Rect(MenuX-2,Base-93,286,91));
    else if(UndoHot || ResetHot)Used.Add(P.Rect(MenuX,Base-36,194,32));
    if(D.NoticeLeft>0 || D.bDragging)Used.Add(P.Rect(CX-124,Base,248,42));
    // The card tooltip is painted above the card; reserve it only while hovered.
    if(P.Over(Margin,CardY,290,111))Used.Add(P.Rect(Margin-2,CardY-34,294,30));
    const auto Ring=[&](FVector2D Center,float Radius,FLinearColor C)
    {
        const float X=Center.X-Radius,Y=Center.Y-Radius*.68f;
        P.Stamp(X,Y,Radius*2,Radius*1.36f,512,112,128,128,BlackWash);
        P.Stamp(X,Y,Radius*2,Radius*1.36f,640,112,128,128,C);
    };
    for(int32 I=0;I<2;++I)
    {
        FVector2D A;
        const int Z=I?195:PC.VisibleFloor()==0 && !B.HasIndoorPresence()?1140:205;
        if(!World(B.Zones[I].Center+FVector(0,0,Z),A) || A.X<50 || A.X>W-50 || A.Y<152 || A.Y>H-70)continue;
        // In a close view the rooms and the square are identifiable without a pin.
        if(PC.GetEyeHeight()<4550.)continue;
        const float X=A.X-33,Y=A.Y-30;
        P.Panel(X,Y,66,24,0);
        P.Mark(I?EMark::Square:EMark::Hall,X+15,Y+12,14,Ivory);
        P.Label(I?TEXT("广场"):TEXT("大楼"),X+43,Y+11,10,Parchment);
        P.Fill(A.X-1,A.Y-6,2,5,Ivory);
        Used.Add(P.Rect(X-1,Y-2,68,32));
    }

    // Draw the projected feet first, keep tags away from bodies and each other.
    struct FMarker { FVector2D Head,Foot; int32 Id; };
    TArray<FMarker,TInlineAllocator<FCombatRoster::Total>> Markers;
    for(const auto& F:B.Units)
    {
        if(D.bDragging && F.Id==D.Selected)continue;
        FVector2D Head,Foot;
        if(!World(F.Foot,Foot) || !World(F.Foot+FVector(0,0,185),Head)
            || Foot.X<0 || Foot.X>W || Head.Y>H || Foot.Y<0)continue;
        Markers.Add({Head,Foot,F.Id});
        Used.Add(P.Rect(Foot.X-7,Head.Y-1,14,FMath::Max(9.,Foot.Y-Head.Y+8)));
        if(F.Id==D.Selected || (D.Hover.IsUnit() && D.Hover.Id==F.Id))
        {
            const float R=FMath::Clamp(82000./PC.GetEyeHeight(),16.,72.);
            Ring(Foot,R,F.Id==D.Selected?Ivory:Signal[F.Team]);
        }
        else if(PC.GetEyeHeight()>5500.f)
        {
            P.Fill(Foot.X-2.5f,Foot.Y-2.5f,5,5,BlackWash);
            P.Fill(Foot.X-1.5f,Foot.Y-1.5f,3,3,Signal[F.Team]);
        }
    }
    Markers.StableSort([](const FMarker& A,const FMarker& Z){return A.Head.Y<Z.Head.Y;});
    for(const auto& Tag:Markers)
    {
        const auto& F=B.Units[Tag.Id];
        const bool Picked=D.Selected==F.Id;
        const auto Color=Signal[F.Team];
        const bool Heavy=F.Kit.IsHeavy();
        const float TW=Heavy?54.f:46.f,TH=23.f;
        bool Found=false;
        FVector2D Center=FVector2D::ZeroVector;
        for(int32 Row=0;Row<9 && !Found;++Row)
        {
            for(int32 Col:{0,-1,1,-2,2})
            {
                if(Row==0 && FMath::Abs(Col)>1)continue;
                const float X=FMath::Clamp(float(Tag.Head.X)+Col*(TW+5),TW*.5f+4,W-TW*.5f-4);
                const float Y=Tag.Head.Y-TH*.5f-10-Row*(TH+5);
                if(Y<55 || Y>H-19)continue;
                const auto Rect=P.Rect(X-TW*.5-2,Y-TH*.5-2,TW+4,TH+4);
                if(Used.ContainsByPredicate([&](const FBox2D& Taken){return Rect.Intersect(Taken);}))continue;
                Used.Add(Rect);
                Center=FVector2D(X,Y);
                Found=true;
                break;
            }
        }
        if(!Found)continue;
        const float X=Center.X-TW*.5f,Y=Center.Y-TH*.5f;
        const FVector2D Stem(Center.X,Y+TH);
        P.Stroke(Stem,Tag.Head,BlackWash,2.4f);
        P.Stroke(Stem,Tag.Head,Picked?Ivory:Color,1.1f);
        P.Badge(F,X,Y,TW,TH,ECtl::Soldier);
    }

    // Independent card silhouettes leave a clear strip of landscape between troops.
    for(int32 Team=0;Team<2;++Team)
    {
        const float X=Team?W-Margin-RosterSpan:Margin;
        const float TabX=Team?X+RosterSpan-87:X;
        P.Panel(TabX,Margin,87,23);
        P.Area(TabX,Margin,87,23);
        P.Fill(TabX+1,Margin+21,85,1.f/S,Signal[Team]);
        P.Mark(EMark::Flag,TabX+12,Margin+11,13,Signal[Team]);
        P.Label(SideName(Team),TabX+36,Margin+10.8f,10,Parchment);
        P.Fill(TabX+54,Margin+6,1,11,DeploymentDivider);
        P.Label(FString::Printf(TEXT("%d 人"),B.CountActive(Team)),TabX+70,Margin+11,9.2f,Dim);
        for(int32 I=0;I<FCombatRoster::SquadSize;++I)
            P.Badge(B.Units[FCombatRoster::SoldierId(Team,I)],X+I*47,Margin+26,44,29,ECtl::Roster);
    }

    // The top strip is informational. Camera shortcuts stay on the keyboard.
    P.Panel(CX-125,Margin,250,31,0);
    P.Fill(CX-125,Margin+30,250,1.f/S,Ivory.CopyWithNewOpacity(.65f));
    P.Area(CX-125,Margin,250,31);
    P.Mark(EMark::Pause,CX-110,Margin+15.5,13,Dim);
    P.Label(TEXT("歼灭战"),CX-78,Margin+15,11.5f,Parchment,true);
    P.Fill(CX-47,Margin+9,1,13,DeploymentDivider);
    P.Label(TEXT("战前部署"),CX-1,Margin+14.5,12.5f,Ivory);
    P.Fill(CX+45,Margin+9,1,13,DeploymentDivider);
    P.Mark(EMark::Pin,CX+60,Margin+15,12,Dim);
    P.Label(TEXT("雪渡镇"),CX+93,Margin+14.5,10.2f,Dim);

    // Short icon strip. The exact labels and squad assignment appear on hover.
    const float L=Margin,T=CardY;
    P.Panel(L,T,290,111,0);
    P.Fill(L+1,T+1,2.f/S,34,Ivory);
    P.Area(L,T,290,111);
    P.Stamp(L+7,T+6,68,68,IsHeavy?256:0,0,256,256);
    const auto TeamColor=Signal[Unit.Team];
    P.Mark(EMark::Shield,L+87,T+20,18,TeamColor);
    P.Label(FString::Printf(TEXT("%02d"),Unit.Number+1),L+108,T+19,12,TeamColor,true);
    P.Fill(L+128,T+12,1,16,DeploymentDivider);
    P.Label(IsHeavy?TEXT("重装兵"):TEXT("步兵"),L+167,T+19,12.2f,Parchment);
    const bool Locating=P.Over(L+250,T+4,34,31);
    if(Locating)P.Panel(L+250,T+4,34,31,2);
    P.Mark(EMark::Locate,L+267,T+20,19,Locating?Parchment:Dim);
    P.Area(L+250,T+4,34,31,ECtl::Locate);
    FString Tip;
    if(Locating)Tip=TEXT("定位士兵");
    else if(P.Over(L+5,T+3,242,34) || P.Over(L+3,T+4,70,65))
        Tip=FString::Printf(TEXT("%s %02d    %s    %s"),SideName(Unit.Team),Unit.Number+1,
            IsHeavy?TEXT("重装兵"):TEXT("步兵"),Unit.Group?TEXT("乙组"):TEXT("甲组"));
    const auto Stat=[&](int32 I,EMark Mark,const TCHAR* Name,float Value)
    {
        const float X=L+77+52*I;
        const int32 N=FMath::RoundToInt(Value);
        const bool Hot=P.Over(X-3,T+37,52,35);
        if(Hot)Tip=FString::Printf(TEXT("%s    %d / 100"),Name,N);
        P.Mark(Mark,X+8,T+50,15,Hot?TeamColor:Parchment);
        P.Label(FString::FromInt(N),X+31,T+49,10.5f,Parchment,true);
        P.Fill(X+1,T+63,43,2,DeploymentDivider);
        P.Fill(X+1,T+63,43*FMath::Clamp(Value*.01f,0.f,1.f),2,
            I==3?Denied:Hot?TeamColor:Parchment.CopyWithNewOpacity(.88f));
    };
    Stat(0,EMark::Health,TEXT("生命值"),Unit.Health);
    Stat(1,EMark::Cohesion,TEXT("组织度"),Unit.Organisation);
    Stat(2,EMark::Stamina,TEXT("体力"),Unit.Stamina);
    Stat(3,EMark::Suppression,TEXT("压制"),Unit.Suppression);
    P.Fill(L+12,T+75,266,1,DeploymentDivider);
    const bool GunHot=P.Over(L+5,T+76,116,34);
    P.Weapon(IsHeavy,L+36,T+92,46,GunHot?TeamColor:Parchment);
    P.Label(FString::Printf(TEXT("%d / %d"),Unit.Ammo,Unit.Kit.Capacity()),L+91,T+91,10.5f,Parchment,true);
    if(GunHot)Tip=FString::Printf(TEXT("%s    每分钟 %d 发    点射 %d 至 %d 发"),
        IsHeavy?TEXT("轻机枪"):TEXT("突击步枪"),B.RifleRPM,Unit.Kit.MinBurst(),Unit.Kit.MaxBurst());
    P.Fill(L+124,T+84,1,16,DeploymentDivider);
    const auto Kit=[&](float Left,EMark Icon,int32 Count,const TCHAR* Item)
    {
        const bool Hot=P.Over(L+Left-14,T+76,50,34);
        const auto Color=Count?Parchment:Dim.CopyWithNewOpacity(.54f);
        P.Mark(Icon,L+Left,T+92,18,Hot?TeamColor:Color);
        P.Label(FString::FromInt(Count),L+Left+21,T+91,10.5f,Color,true);
        if(Hot)Tip=FString::Printf(TEXT("%s    %d %s"),Item,Count,Icon==EMark::Round?TEXT("发"):TEXT("枚"));
    };
    Kit(146,EMark::Frag,Unit.Kit.Frags,TEXT("手雷"));
    Kit(196,EMark::Smoke,Unit.Kit.Smokes,TEXT("烟雾弹"));
    Kit(246,EMark::Round,Unit.Kit.Rounds,TEXT("RPG 火箭弹"));
    if(!Tip.IsEmpty())P.Tip(Tip,L+145,T-17,GunHot?290:199);

    // Only the start action needs a permanent caption. Unavailable tools keep
    // their hit area to prevent a click reaching a soldier behind the panel.
    P.Button(ECtl::Panel,EMark::Help,MenuX,Base,42,42);
    P.Button(ECtl::Undo,EMark::Undo,MenuX+45,Base,42,42,B.CanUndoDeployment());
    P.Button(ECtl::Restore,EMark::Reset,MenuX+90,Base,42,42,B.HasCustomDeployment());
    P.Button(ECtl::Start,EMark::Play,MenuX+140,Base,142,42);
    if(HelpHot)
    {
        P.Panel(MenuX,Base-91,282,87,1);
        P.Area(MenuX,Base-91,282,87);
        P.Label(TEXT("0 全景    1 村心    3 广场    4 大楼一层"),MenuX+141,Base-73,10.3f,Parchment);
        P.Label(TEXT("左键点选或拖动士兵    右键取消拖动"),MenuX+141,Base-48,10.6f,Parchment);
        P.Label(TEXT("按住右键转向    滚轮缩放    退格键重开"),MenuX+141,Base-24,10,Dim);
    }
    else if(UndoHot)
        P.Tip(B.CanUndoDeployment()?TEXT("撤销上一步"):TEXT("暂无可撤销的操作"),MenuX+75,Base-18,144);
    else if(ResetHot)
        P.Tip(B.HasCustomDeployment()?TEXT("恢复默认阵型"):TEXT("已是默认阵型"),MenuX+111,Base-18,130);
    if(!D.bDragging && D.NoticeLeft>0)
    {
        const float Fade=FMath::Clamp(D.NoticeLeft*4.f,0.f,1.f);
        P.Panel(CX-116,Base+6,232,30,0,Fade);
        P.Mark(D.bRejected?EMark::Warning:EMark::Check,CX-97,Base+21,14,
            (D.bRejected?Denied:Parchment).CopyWithNewOpacity(Fade));
        P.Label(D.Notice,CX+7,Base+20,11,(D.bRejected?Denied:Parchment).CopyWithNewOpacity(Fade));
    }
    if(D.bDragging)
    {
        const bool Allowed=D.Placement==ECombatPlacement::Clear;
        const auto Tint=Allowed?Ivory:Denied;
        const FVector2D Cursor=D.Pointer/S;
        FVector2D From;
        if(World(D.Origin,From) && From.X>0 && From.X<W && From.Y>0 && From.Y<H)
        {
            const float Len=FVector2D::Distance(From,Cursor);
            if(Len>1)
            {
                const auto Along=(Cursor-From)/Len;
                for(float I=10;I<Len-20;I+=15)
                {
                    P.Stroke(From+Along*I,From+Along*(I+8),BlackWash,4);
                    P.Stroke(From+Along*I,From+Along*(I+8),Tint,2);
                }
                Ring(From,9,Signal[Unit.Team]);
            }
        }
        Ring(Cursor,17,Tint);
        // Keep drag status in the free footer bay, away from roster and controls.
        const float TX=CX,TY=Base+21.f;
        P.Panel(TX-124,TY-17,248,34,1);
        P.Fill(TX-124,TY+16,248,1.f/S,Tint);
        P.Mark(Allowed?EMark::Check:EMark::Warning,TX-109,TY,15,Tint);
        if(Allowed)
        {
            P.Label(FString::Printf(TEXT("%.1f 米    松开部署"),FVector::Dist2D(Unit.Foot,D.Origin)*.01),
                TX+7,TY-1,11.6f,Tint);
        }
        else
        {
            P.Label(FSnowfordDeployment::Reason(D.Placement),TX+6,TY-1,11.5f,Tint);
        }
    }
#if !UE_BUILD_SHIPPING
    if(PC.HasTestPointer() && D.Pointer.X>0)
        P.Stamp(D.Pointer.X/S-2,D.Pointer.Y/S-2,27,27,192,448,64,64);
#endif
}
