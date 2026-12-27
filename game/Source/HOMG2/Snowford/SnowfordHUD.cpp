#include "Snowford/SnowfordHUD.h"
#include "Snowford/SnowfordUIStyle.h"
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
const FLinearColor TeamDark[]={SnowfordUI::Ink(11,31,39,.88f),SnowfordUI::Ink(42,25,30,.88f)};
const FLinearColor TeamBright[]={SnowfordUI::Team(0),SnowfordUI::Team(1)};
const FLinearColor TagPaper=SnowfordUI::Paper(), Gold=SnowfordUI::Amber(), TagBed=SnowfordUI::Panel();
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
    if(!B||B->Units.Num()!=FCombatRoster::Total)return;
    if(B->IsDeploying())
    {
        LastShownSelection.Reset();
        DrawDeployment(*PC,*B);
        return;
    }
    const float Width=Canvas->SizeX, Height=Canvas->SizeY;
    const float S=SnowfordUI::Scale(Width,Height);
    const float CX=Width*.5f;
    if(S<=0 || Height<=0)return;
    const auto Text=[this,S,Width](const FString& Str,float X,float Y,float Size,FLinearColor C,
        bool Bold=false,bool Peripheral=false)
    {
        FCanvasTextItem T(FVector2D(FMath::RoundToInt(X),FMath::RoundToInt(Y)),FText::FromString(Str),
            SnowfordUI::Font(Size*S,Bold),C);
        T.bCentreX=T.bCentreY=true;
        if(Peripheral)T.Scale.X=1.f+.035f*SnowfordUI::Periphery(X,Width);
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
    if(!B->bFinished)DrawOrderLines(*PC,*B,Taken);
    const auto Reserve=[&](const SnowfordUI::Box& R)
    {
        Taken.Add(SnowfordUI::Bounds(R).ExpandBy(2.*S));
    };
    const bool Intro=!B->bFinished && B->Time<6 && PC->OrderState().Selected.IsEmpty() && !PC->OrderState().IsBox();
    if(B->bFinished)Reserve(SnowfordUI::ResultBox(Width,Height,S));
    else if(Intro && PC->bDrawStatus)Reserve(SnowfordUI::HintBox(Width,Height,S));
    if(PC->bDrawBattleStatus)
    {
        const auto Score=SnowfordUI::ScoreBox(Width,Height,S);
        const auto Phase=SnowfordUI::PhaseBox(Width,Height,S);
        const auto Readout=[&](const SnowfordUI::Box& R)
        {
            Reserve(R);
            Regions.Add({SnowfordUI::Bounds(R),{EDeploymentControl::Panel}});
            DrawCommandPanel(R.x,R.y,R.w,R.h,S);
        };
        if(Phase.x+Phase.w+SnowfordUI::Gap*S<Score.x)
        {
            Readout(Phase);
            Box(Phase.x+6*S,Phase.y+7*S,2*S,14*S,Gold);
            Text(TEXT("雪渡 · 歼灭战"),Phase.x+59*S,Phase.y+14*S,11,TagPaper,false,true);
        }
        Readout(Score);
        const float Top=Score.y;
        for(int Side=0;Side<2;++Side)
        {
            const int Sign=Side==0?-1:1;
            const float Center=CX+Sign*82*S;
            const int Ready=B->CountActive(Side);
            Text(Side?TEXT("红方"):TEXT("蓝方"),Center+Sign*19*S,Top+12*S,9.3f,TeamBright[Side],true);
            Text(FString::Printf(TEXT("%d/%d"),Ready,FCombatRoster::SquadSize),Center-Sign*15*S,Top+12*S,10.f,TagPaper,true);
            const float Start=Center-(FCombatRoster::SquadSize*5.f-2.f)*S*.5f;
            for(int I=0;I<FCombatRoster::SquadSize;++I)
                Box(Start+I*5*S,Top+23*S,3*S,2*S,I<Ready?TeamBright[Side]:SnowfordUI::Divider());
            Box(CX+Sign*40*S,Top+8*S,S,16*S,Gold.CopyWithNewOpacity(.68f));
        }
        const int Sec=FMath::FloorToInt(B->Time);
        Text(FString::Printf(TEXT("%02d:%02d"),Sec/60,Sec%60),CX,Top+15*S,9.f,TagPaper);
    }
    if(!PC->bDrawStatus && !B->bFinished)
    {
        DrawOrderControls(*PC,*B);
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
        const auto& Zone=B->Zones[I];
        if(I==0 && !B->IsInside(0,Zone.Center))continue;
        const FLinearColor Mark=TagPaper.CopyWithNewOpacity(.78f);
        FVector2D Pos;
        FVector Anchor=Zone.Center+FVector(0,0,I==0&&!B->HasIndoorPresence()&&PC->VisibleFloor()==0?1250:485);
        if(Projected(Anchor,Pos)&&InBounds(Pos,26*S)&&Pos.Y>88*S)
        {
            const float R=(Wide?12.f:16.f)*S;
            const float X=Pos.X,Y=Pos.Y;
            const FBox2D TagRect(Pos-FVector2D(R+2),Pos+FVector2D(R+2));
            if(Taken.ContainsByPredicate([&](const FBox2D& Other){return Other.Intersect(TagRect);}))continue;
            Box(X-R,Y-R,2*R,2*R,TagBed);
            Box(X-R,Y-R,R*2,S*2,Mark);
            Text(I==0?TEXT("楼"):TEXT("场"),X,Y,12,Mark,true);
            Taken.Add(TagRect);
            Regions.Add({Taken.Last(),{EDeploymentControl::Objective,I}});
        }
    }
    // Both rifle tracers and support projectiles are depth tested in the world.
    if(PC->GetEyeHeight()>3000.)for(const auto& P:B->Projectiles)
    {
        FVector2D XY;
        if(!Projected(P.DisplayPoint(B->ProjectileAlpha()),XY)||!InBounds(XY,10*S))continue;
        const bool Smoke=P.Kind==ECombatPayload::Smoke;
        const FLinearColor Tint=Smoke?SnowfordUI::Ink(188,231,238):SnowfordUI::Ink(255,189,90);
        Box(XY.X-18*S,XY.Y-25*S,36*S,16*S,TagBed);
        Text(Smoke?TEXT("烟雾"):P.IsRocket()?TEXT("RPG"):TEXT("手雷"),XY.X,XY.Y-17*S,10,Tint,true);
        Taken.Add(FBox2D(XY-FVector2D(18*S,25*S),XY+FVector2D(18*S,4*S)));
    }
    const bool Inspect=PC->IsInputKeyDown(EKeys::LeftAlt) && !PC->IsInputKeyDown(EKeys::RightMouseButton);
    for(const auto& U:B->Units)
    {
        if(U.bDead && B->Time-U.DownAt>3.5f)continue;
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
    UnitTags.StableSort([&](const FTag& A,const FTag& Z){
        const bool SelectedA=PC->OrderState().Selected.Contains(A.Unit->Id);
        const bool SelectedZ=PC->OrderState().Selected.Contains(Z.Unit->Id);
        return SelectedA!=SelectedZ?SelectedA:A.Head.Y<Z.Head.Y;
    });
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
        // Never paint a misleading, overlapping tag when every candidate was occupied.
        // Characters remain selectable through the controller's existing body picking.
        if(!Placed)continue;
        float X=Center.X-W*.5,Y=Center.Y-H*.5;
        const auto Team=F.Team;
        if(F.Active() && !B->bFinished)
        {
            Regions.Add({FBox2D(FVector2D(X,Y),FVector2D(X+W,Y+H)),{EDeploymentControl::Soldier,F.Id}});
            if(PC->OrderState().Selected.Contains(F.Id) || PC->InSelectionBox(F.Id))
            {
                // Open amber corner tabs, not another filled box: shape marks selection.
                Box(X-2*S,Y-2*S,9*S,2*S,Gold);
                Box(X-2*S,Y-2*S,2*S,8*S,Gold);
                Box(X+W-7*S,Y+H,9*S,2*S,Gold);
                Box(X+W,Y+H-6*S,2*S,8*S,Gold);
            }
        }
        if(FVector2D::Distance(P,Center)>H)
        {
            Hair(P,Center,SnowfordUI::Ink(14,20,26,.85f),2.4f*S);
            Hair(P,Center,TeamBright[Team],1.14f*S);
        }
        Box(P.X-2*S,P.Y-2*S,4*S,4*S,TeamBright[Team]);
        Box(X-1,Y-1,W+2,H+2,SnowfordUI::Ink(11,18,24,.20f));
        Box(X,Y,W,H,F.bDead?SnowfordUI::Ink(70,69,68):TeamDark[Team]);
        const float LabelY=Y+NameHeight*.5f-1;
        Box(X,Y,16*S,NameHeight,SnowfordUI::Ink(9,19,29,.48f));
        Text(FString::FromInt(F.Number+1),X+8*S,LabelY,10,TeamBright[Team],true);
        if(Heavy)
        {
            Box(X+16*S,Y,31*S,NameHeight,SnowfordUI::Ink(12,16,19,.46f));
            Text(TEXT("重装"),X+31.5*S,LabelY,10.2f,Gold,true);
        }
        Text(F.Label(),Center.X+(Heavy?23.5f:8.f)*S,LabelY,Wide?10.5f:11.4f,
            F.Action==ECombatAction::BlindFire?SnowfordUI::Ink(199,241,255):!F.Active()?SnowfordUI::Ink(255,227,156):TagPaper,true);
        if(Inventory)
        {
            Box(X,Y+NameHeight,W,18*S,TagBed);
            const float Cell=W/(Heavy?3.f:2.f);
            auto Stock=[&](int32 I,const TCHAR* Key,int32 Count)
            {
                Text(FString::Printf(TEXT("%s %d"),Key,Count),X+Cell*(I+.5f),Y+NameHeight+7.7f*S,9.7f,
                    Count>0?TagPaper:SnowfordUI::Ink(145,151,156));
            };
            Stock(0,TEXT("雷"),F.Kit.Frags);
            Stock(1,TEXT("烟"),F.Kit.Smokes);
            if(Heavy)Stock(2,TEXT("RPG"),F.Kit.Rounds);
        }
        Box(X,Y+H-2*S,W,2*S,SnowfordUI::Ink(26,30,35));
        if(F.Active())
            Box(X,Y+H-2*S,W*F.Health/100.f,2*S,F.Health<40?Gold:TeamBright[Team]);
    }
    if(B->bFinished)DrawResult(*B,S);
    else if(Intro)
    {
        const auto R=SnowfordUI::HintBox(Width,Height,S);
        DrawCommandPanel(R.x,R.y,R.w,R.h,S);
        Text(TEXT("左键框选蓝方    右键下令    按住右键转向    退格键重新部署"),
            CX,R.y+R.h*.5f,10.5f,TagPaper);
    }
    if(!B->bFinished)DrawOrderControls(*PC,*B);
}
