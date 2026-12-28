#include "Snowford/SnowfordHUD.h"
#include "Combat/CombatBattle.h"
#include "Snowford/SnowfordMode.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "CanvasItem.h"
#include "Components/SkeletalMeshComponent.h"
#include "Styling/CoreStyle.h"
#include "InputCoreTypes.h"

namespace
{
FLinearColor Ink(int R,int G,int B,float A=1.f)
{
    FLinearColor C=FLinearColor::FromSRGBColor(FColor(R,G,B)); C.A=A;return C;
}
const FLinearColor TeamDark[]={Ink(20,55,84,.77f),Ink(101,38,35,.77f)};
const FLinearColor TeamBright[]={Ink(111,194,251),Ink(255,123,102)};
const FLinearColor Paper=Ink(248,246,234), Gold=Ink(239,201,132), Panel=Ink(15,18,21,.70f);
struct FDirectorText final : FCanvasTextItem
{
    using FCanvasTextItem::FCanvasTextItem;
    using FCanvasTextItem::GetTextSize;
};
struct FTag
{
    FVector2D Head;
    const FCombatFighter* Unit;
};
}

void ASnowfordHUD::DrawHUD()
{
    Super::DrawHUD();
    auto* PC=Cast<ASnowfordController>(PlayerOwner);
    if(!Canvas||!PC)return;
    ACombatBattleSimulation* B=PC->GetBattle();
    Regions.Reset();
    if(!B||B->View().Units.Num()!=FCombatRoster::Total)return;
    if(B->IsDeploying())
    {
        DrawDeployment(*PC,*B);
        return;
    }
    const float Width=Canvas->SizeX, Height=Canvas->SizeY;
    const float S=FMath::Clamp(FMath::Min(Width/1650.f,Height/910.f),.79f,1.78f);
    const float CX=Width*.5f;
    const auto Text=[this,S](FString Str,float X,float Y,float Size,FLinearColor C,bool Bold=false)
    {
        FSlateFontInfo Font(GEngine->GetLargeFont(),FMath::Max(9,FMath::RoundToInt(Size*S)),
            Bold?FName(TEXT("Bold")):FName(TEXT("Regular")));
        FCanvasTextItem T(FVector2D(0,0),FText::FromString(Str),Font,C);
        T.bCentreX=true;
        T.bCentreY=true;
        T.Position=FVector2D(FMath::RoundToInt(X),FMath::RoundToInt(Y));
        Canvas->DrawItem(T);
    };
    const auto Box=[this](float X,float Y,float W,float H,FLinearColor C)
    {
        DrawRect(C,FMath::RoundToInt(X),FMath::RoundToInt(Y),FMath::RoundToInt(W),FMath::RoundToInt(H));
    };
    auto Hair=[this](FVector2D A,FVector2D Z,FLinearColor C,float L=1.f)
    {
        DrawLine(A.X,A.Y,Z.X,Z.Y,C,L);
    };
    const auto Projected=[PC](FVector P,FVector2D& Screen)
    {
        return PC->ProjectWorldLocationToScreen(P,Screen,true);
    };

    TArray<FBox2D> Taken;
    if(!B->View().bFinished)DrawOrderLines(*PC,*B,Taken);
    FBattleDirectorDebug Debug;
    const bool bDebug=PC->GetDirectorDebug(Debug);
    const float DebugScale=FMath::Min(S,Width/554.f);
    const float DebugWidth=514.f*DebugScale;
    const float Margin=14.f*DebugScale;
    const float DebugX=Debug.bRight?Width-DebugWidth-Margin:Margin;
    const float DebugY=PC->bDrawBattleStatus && Margin+DebugWidth>CX-188.f*S?76.f*S:Margin;
    const bool bHasSubject=!Debug.PrimaryLabel.IsEmpty() || !Debug.SecondaryLabel.IsEmpty();
    const float Header=(!Debug.Story.IsEmpty()?98.f:69.f)+(bHasSubject?25.f:0.f);
    const auto& Lines=Debug.Details.Lines;
    const int32 Capacity=FMath::Clamp(FMath::FloorToInt(((Height-DebugY-108.f*S)/
        FMath::Max(.01f,DebugScale)-Header-74.f)/24.f),0,21);
    const bool bExpanded=!Debug.bCompact && Capacity>0 && !Lines.IsEmpty();
    const int32 Rows=bExpanded?FMath::Min(Capacity,Lines.Num()):0;
    const int32 First=FMath::Clamp(Debug.Scroll,0,Lines.Num()-Rows);
    const float DebugHeight=(Header+(bExpanded?74.f+24.f*Rows:0.f))*DebugScale;
    if(bDebug)
    {
        PC->SetDirectorScrollRange(FMath::Max(0,Lines.Num()-Capacity));
        Taken.Add(FBox2D(FVector2D(DebugX,DebugY),FVector2D(DebugX+DebugWidth,DebugY+DebugHeight)));
    }
    const auto DrawDirectorDebug=[&]()
    {
        if(!bDebug)return;
        const float Scale=DebugScale;
        const FLinearColor Dim=Ink(174,195,209),Accent=Debug.bFrozen?Ink(255,161,92):Gold;
        const auto Line=[&](const FString& Str,float Left,float Top,float Span,float Size,FLinearColor Color,bool Bold=false)
        {
            if(Str.IsEmpty())return;
            const FSlateFontInfo Font(GEngine->GetLargeFont(),FMath::Max(8,FMath::RoundToInt(Size*Scale)),
                Bold?FName(TEXT("Bold")):FName(TEXT("Regular")));
            FDirectorText Item(FVector2D(FMath::RoundToInt(DebugX+Left*Scale),FMath::RoundToInt(DebugY+Top*Scale)),
                FText::FromString(Str),Font,Color);
            Item.bCentreY=true;
            const float Fit=FMath::Min(1.f,Span*Scale/FMath::Max(1.f,float(Item.GetTextSize(1.f).X)));
            Item.Scale=FVector2D(Fit,Fit);
            Canvas->DrawItem(Item);
        };
        Box(DebugX,DebugY,DebugWidth,DebugHeight,Ink(10,18,25,.92f));
        Box(DebugX,DebugY,3*Scale,DebugHeight,Accent);
        Line(Debug.bFrozen?TEXT("读数已冻结"):TEXT("导演调试"),16,19,90,12,Accent,true);
        Line(Debug.Scene,112,19,120,14,Paper,true);
        const float Cap=GEngine->GetMaxFPS();
        Line(FString::Printf(TEXT("实时 %.0f FPS   上限 %s"),Debug.CurrentFPS,
            Cap>0.f?*FString::Printf(TEXT("%g"),Cap):TEXT("无")),252,19,237,11.5f,Dim);
        Line(Debug.Move,16,49,285,12,Paper);
        const FString State=Debug.QuickIndex?FString::Printf(TEXT("快切 %d"),Debug.QuickIndex):
            Debug.bTransitioning?TEXT("转场中"):Debug.bCompact?TEXT("End 展开"):TEXT("");
        Line(FString::Printf(TEXT("%s    %.2f 秒"),*State,Debug.BattleTime),327,49,174,11.5f,Dim);
        if(!Debug.Story.IsEmpty())Line(Debug.Story,16,78,478,12,Accent,true);
        const auto Person=[&](int32 Id,const FString& Caption,float Left)
        {
            if(B->View().Units.IsValidIndex(Id))Line(Caption,Left,Header-17,231,11.5f,TeamBright[B->View().Units[Id].Team],true);
        };
        Person(Debug.Primary,Debug.PrimaryLabel,16);
        Person(Debug.Secondary,Debug.SecondaryLabel,262);
        if(!bExpanded)return;
        static const TCHAR* Tabs[]={TEXT("故事线"),TEXT("交火"),TEXT("选镜"),TEXT("可读性"),TEXT("运镜"),TEXT("节奏"),TEXT("投射")};
        static_assert(UE_ARRAY_COUNT(Tabs)==FBattleDirectorDebug::PageCount);
        Box(DebugX+3*Scale,DebugY+Header*Scale,511*Scale,31*Scale,Ink(35,49,61,.88f));
        for(int32 Index=0;Index<UE_ARRAY_COUNT(Tabs);++Index)
        {
            const float Left=16.f+Index*71.f;
            const bool Selected=Debug.Page==Index;
            Line(Tabs[Index],Left,Header+15,64,11.5f,Selected?Accent:Dim,Selected);
            if(Selected)Box(DebugX+Left*Scale,DebugY+(Header+29)*Scale,49*Scale,2*Scale,Accent);
        }
        for(int32 Row=0;Row<Rows;++Row)
        {
            const auto& Info=Lines[First+Row];
            Line(Info.Text,16,Header+49+Row*24,480,11.5f,Info.bHeading?Accent:Paper,Info.bHeading);
        }
        const float Footer=Header+24*Rows+55.f;
        Box(DebugX+14*Scale,DebugY+(Footer-17)*Scale,486*Scale,Scale,Ink(164,188,206,.35f));
        Line(TEXT("PgUp/Dn 翻页   ↑↓ 滚动   ←→ 换边   Ins 冻结   End 收起"),16,Footer,377,10.5f,Dim);
        Line(FString::Printf(TEXT("%d–%d / %d"),First+1,First+Rows,Lines.Num()),399,Footer,103,10.5f,Accent);
    };
    if (PC->bDrawBattleStatus)
    {
        const float D=FMath::Min(S,Width/390.f);
        const float Top=16.f*D;
        Regions.Add({FBox2D(FVector2D(CX-178*D,Top),FVector2D(CX+178*D,Top+46*D)),
            {EDeploymentControl::Panel}});
        DrawCommandPanel(CX-178*D,Top,356*D,46*D,D);
        for(int Team=0;Team<2;++Team)
        {
            const int Sign=Team==0?-1:1;
            const float Center=CX+Sign*112*D;
            const int Ready=B->CountActive(Team);
            Box(CX+Sign*172*D-D,Top+5*D,2*D,36*D,TeamBright[Team]);
            Text(Team?TEXT("红方"):TEXT("蓝方"),Center+Sign*24*D,Top+21*D,11,TeamBright[Team],true);
            Text(FString::Printf(TEXT("%d / %d"),Ready,FCombatRoster::SquadSize),Center-Sign*20*D,Top+16*D,12,Paper,true);
            for(int I=0;I<FCombatRoster::SquadSize;++I)
                Box(Center-Sign*20*D+(I*5-(FCombatRoster::SquadSize*5-4)*.5f)*D,Top+30*D,4*D,3*D,I<Ready?TeamBright[Team]:Ink(74,79,83));
            Box(CX+Sign*55*D,Top+9*D,D,28*D,Ink(223,232,241,.23f));
        }
        const int Sec=FMath::FloorToInt(B->View().Time);
        Text(TEXT("歼灭战"),CX,Top+13*D,11.5f,Paper,true);
        Text(FString::Printf(TEXT("%02d:%02d"),Sec/60,Sec%60),CX,Top+31*D,10.5f,Ink(206,217,225));
    }
    if(!PC->bDrawStatus && !B->View().bFinished)
    {
        DrawOrderControls(*PC,*B);
        DrawDirectorDebug();
        return;
    }
    TArray<FTag> UnitTags;
    auto InBounds=[Width,Height](FVector2D A,float Pad)
    {
        return A.X>Pad&&A.Y>Pad&&A.X<Width-Pad&&A.Y<Height-Pad;
    };
    const bool Wide=PC->GetEyeHeight()>13000.;
    for(int I=0;I<2;++I)
    {
        const auto& Zone=B->View().Zones[I];
        if(I==0 && !B->IsInside(0,Zone.Center))continue;
        const FLinearColor Mark=Paper.CopyWithNewOpacity(.78f);
        FVector2D Pos;
        FVector Anchor=Zone.Center+FVector(0,0,I==0&&!B->HasIndoorPresence()&&PC->VisibleFloor()==0?1250:485);
        if(Projected(Anchor,Pos)&&InBounds(Pos,26*S)&&Pos.Y>88*S)
        {
            const float R=(Wide?12.f:16.f)*S;
            const float X=Pos.X,Y=Pos.Y;
            Box(X-R,Y-R,2*R,2*R,Panel);
            Box(X-R,Y-R,R*2,S*2,Mark);
            Text(I==0?TEXT("楼"):TEXT("场"),X,Y,12,Mark,true);
            Taken.Add(FBox2D(Pos-FVector2D(R+2),Pos+FVector2D(R+2)));
            Regions.Add({Taken.Last(),{EDeploymentControl::Objective,I}});
        }
    }
    // Both rifle tracers and support projectiles are depth tested in the world.
    if(PC->GetEyeHeight()>3000.)for(const auto& P:B->View().Projectiles)
    {
        FVector2D XY;
        if(!Projected(P.DisplayPoint(B->ProjectileAlpha()),XY)||!InBounds(XY,10*S))continue;
        const bool Smoke=P.Kind==ECombatPayload::Smoke;
        const FLinearColor Tint=Smoke?Ink(188,231,238):Ink(255,189,90);
        Box(XY.X-18*S,XY.Y-25*S,36*S,16*S,Panel);
        Text(Smoke?TEXT("烟雾"):P.IsRocket()?TEXT("RPG"):TEXT("手雷"),XY.X,XY.Y-17*S,10,Tint,true);
        Taken.Add(FBox2D(XY-FVector2D(18*S,25*S),XY+FVector2D(18*S,4*S)));
    }
    const bool Inspect=PC->IsInputKeyDown(EKeys::LeftAlt) && !PC->IsInputKeyDown(EKeys::RightMouseButton);
    for(const auto& U:B->View().Units)
    {
        if(U.bDead && B->View().Time-U.DownAt>3.5f)continue;
        FVector2D XY;
        const auto* Body=B->Figures[U.Id]->Body.Get();
        FVector Head=U.Active()?U.Foot+FVector(0,0,193.-U.Crouch*55.):U.Foot+FVector(0,0,55);
        if(Body && U.Active())Head.Z=FMath::Max(Head.Z,Body->GetSocketLocation(TEXT("head")).Z+23.);
        if(!U.Active() && B->Figures[U.Id]->IsRagdoll())
            Head=B->Figures[U.Id]->DragAnchor()+FVector(0,0,40.);
        if(!Projected(Head,XY)||!InBounds(XY,1))continue;
        UnitTags.Add({XY,&U});
    }
    // Start at the top of the screen. Prefer small vertical shifts, then a leader to the side.
    UnitTags.StableSort([](const FTag& A,const FTag& Z){return A.Head.Y<Z.Head.Y;});
    for(auto Tag:UnitTags)
    {
        const auto& F=*Tag.Unit;
        const auto P=Tag.Head;
        const bool Heavy=F.Kit.IsHeavy();
        const bool Inventory=F.Active() && (Inspect || PC->GetEyeHeight()<4200.);
        const float NameHeight=(Wide?20:23)*S;
        float W=(Wide?52:62)*S,H=NameHeight+(Inventory?18.f*S:0.f);
        const int32 LabelLength=FCString::Strlen(F.Label());
        if(LabelLength==3)W+=10*S;
        else if(LabelLength>=4)W+=(F.Action==ECombatAction::Launch?34.f:17.f)*S;
        if(Heavy)W+=32*S;
        if(Inventory)W=FMath::Max(W,(Heavy?126.f:83.f)*S);
        if(Width<W || Height<H+92)continue;
        FVector2D Center(P.X,P.Y-H*.5-7*S);
        bool Placed=false;
        for(int Row=0;Row<10&&!Placed;++Row)
            for (int Col : {0,-1,1,-2,2})
            {
                if(Row==0&&FMath::Abs(Col)>1)continue;
                FVector2D Q(P.X+Col*(W+6*S),P.Y-7*S-H*.5-Row*(H+4*S));
                Q.X=FMath::Clamp(Q.X,double(W*.5+2),double(Width-W*.5-2));
                if(Q.Y<82*S)Q.Y=P.Y+H*.7+Row*(H+4*S);
                if(Q.Y>Height-H*.52)continue;
                FBox2D Rect(Q-FVector2D(W*.5+1,H*.5+1),Q+FVector2D(W*.5+1,H*.5+1));
                if(Taken.ContainsByPredicate([&](const FBox2D& R){return R.Intersect(Rect);}))continue;
                Center=Q; Taken.Add(Rect); Placed=true;break;
            }
        float X=Center.X-W*.5,Y=Center.Y-H*.5;
        const auto Team=F.Team;
        if(F.Active() && !B->View().bFinished)
        {
            Regions.Add({FBox2D(FVector2D(X,Y),FVector2D(X+W,Y+H)),{EDeploymentControl::Soldier,F.Id}});
            if(PC->OrderState().Selected.Contains(F.Id) || PC->InSelectionBox(F.Id))
            {
                Box(X-2*S,Y-2*S,W+4*S,H+4*S,Ink(163,228,255,.98f));
            }
        }
        if(FVector2D::Distance(P,Center)>H)
        {
            Hair(P,Center,Ink(14,20,26,.85f),2.4f*S);
            Hair(P,Center,TeamBright[Team],1.14f*S);
        }
        Box(P.X-2*S,P.Y-2*S,4*S,4*S,TeamBright[Team]);
        Box(X-1,Y-1,W+2,H+2,Ink(11,18,24,.20f));
        Box(X,Y,W,H,F.bDead?Ink(70,69,68):TeamDark[Team]);
        const float LabelY=Y+NameHeight*.5f-1;
        Box(X,Y,16*S,NameHeight,Ink(9,19,29,.48f));
        Text(FString::FromInt(F.Number+1),X+8*S,LabelY,10,TeamBright[Team],true);
        if(Heavy)
        {
            Box(X+16*S,Y,31*S,NameHeight,Ink(12,16,19,.46f));
            Text(TEXT("重装"),X+31.5*S,LabelY,10.2f,Gold,true);
        }
        Text(F.Label(),Center.X+(Heavy?23.5f:8.f)*S,LabelY,Wide?10.5f:11.4f,
            F.Action==ECombatAction::BlindFire?Ink(199,241,255):!F.Active()?Ink(255,227,156):Paper,true);
        if(Inventory)
        {
            Box(X,Y+NameHeight,W,18*S,Panel);
            const float Cell=W/(Heavy?3.f:2.f);
            auto Stock=[&](int32 I,const TCHAR* Key,int32 Count)
            {
                Text(FString::Printf(TEXT("%s %d"),Key,Count),X+Cell*(I+.5f),Y+NameHeight+7.7f*S,9.7f,
                    Count>0?Paper:Ink(145,151,156));
            };
            Stock(0,TEXT("雷"),F.Kit.Frags);
            Stock(1,TEXT("烟"),F.Kit.Smokes);
            if(Heavy)Stock(2,TEXT("RPG"),F.Kit.Rounds);
        }
        Box(X,Y+H-2*S,W,2*S,Ink(26,30,35));
        if(F.Active())
            Box(X,Y+H-2*S,W*F.Health/100.f,2*S,F.Health<40?Gold:TeamBright[Team]);
    }
    if(B->View().bFinished)
    {
        DrawCommandPanel(CX-156*S,Height-92*S,312*S,65*S,S);
        Text(B->View().Winner<0?TEXT("双方全灭 · 平局"):B->View().Winner==0?TEXT("蓝方获胜 · 红方全灭"):TEXT("红方获胜 · 蓝方全灭"),CX,Height-71*S,16,
            B->View().Winner<0?Paper:TeamBright[B->View().Winner],true);
        Text(TEXT("按退格键返回部署"),CX,Height-43*S,10,Paper);
    }
    else if(B->View().Time<6 && PC->OrderState().Selected.IsEmpty() && !PC->OrderState().IsBox())
    {
        DrawCommandPanel(CX-238*S,Height-50*S,476*S,34*S,S);
        Text(TEXT("左键框选蓝方     右键下令     按住右键转向     退格键重新部署"),CX,Height-33*S,10.5f,Paper);
    }
    if(!B->View().bFinished)DrawOrderControls(*PC,*B);
    DrawDirectorDebug();
}
