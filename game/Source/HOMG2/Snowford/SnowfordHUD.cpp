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
    if(!B||B->Units.Num()!=14)return;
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

    if (PC->bDrawScore)
    {
        float D=FMath::Min(S,Width/536.f);
        const float Top=16.f*D;
        DrawCommandPanel(CX-251*D,Top,502*D,48*D,D);
        for(int Team=0;Team<2;++Team)
        {
            int Sign=Team==0?-1:1;
            float Edge=CX+Sign*245*D;
            Box(Edge-(Team?3:0)*D,Top+4*D,3*D,40*D,TeamBright[Team]);
            Text(FString::Printf(TEXT("%02d"),FMath::FloorToInt(B->Score[Team])),CX+Sign*215*D,Top+23*D,17,TeamBright[Team],true);
            const int Ready=B->CountActive(Team);
            for(int I=0;I<7;++I)
            {
                Box(CX+(Sign*164+I*5-16)*D,Top+30*D,3*D,7*D,I<Ready?TeamBright[Team]:Ink(74,79,83));
            }
            Text(FString::Printf(TEXT("%d / 7"),Ready),CX+Sign*164*D,Top+15*D,9.8f,Paper,true);
        }
        const int Sec=FMath::Max(0,FMath::CeilToInt(ACombatBattleSimulation::Duration-B->Time));
        Text(FString::Printf(TEXT("%02d:%02d"),Sec/60,Sec%60),CX,Top+23*D,14,Paper,true);
        for(int Zone=0;Zone<2;++Zone)
        {
            const auto& Z=B->Zones[Zone];
            float Center=CX+(Zone==0?-89:89)*D;
            bool Clash=Z.Count[0]&&Z.Count[1];
            FLinearColor Mark=Z.Owner<0?Gold:TeamBright[Z.Owner];
            Box(Center-41*D,Top+8*D,82*D,30*D,Ink(9,10,10,.68f));
            Text(Zone==0?TEXT("中央大楼"):TEXT("中心广场"),Center,Top+21*D,11,Clash?Paper:Mark,true);
            Box(Center-41*D,Top+36*D,82*D,2.4f*D,Ink(89,97,104));
            if(FMath::Abs(Z.Progress)>.001f)
                Box(Center+(Z.Progress>=0?-41:41-82*FMath::Abs(Z.Progress))*D,Top+36*D,
                    82*D*FMath::Abs(Z.Progress),2.4f*D,TeamBright[Z.Progress>0?0:1]);
            if(Clash)Text(TEXT("争夺中"),Center,Top+59*D,9,Ink(250,217,137),true);
        }
    }
    if(!PC->bDrawStatus)return;
    TArray<FTag> UnitTags;
    TArray<FBox2D> Taken;
    auto InBounds=[Width,Height](FVector2D A,float Pad)
    {
        return A.X>Pad&&A.Y>Pad&&A.X<Width-Pad&&A.Y<Height-Pad;
    };
    const bool Wide=PC->GetEyeHeight()>13000.;
    for(int I=0;I<2;++I)
    {
        const auto& Zone=B->Zones[I];
        const FLinearColor Mark=Zone.Owner<0?Gold:TeamBright[Zone.Owner];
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
        }
        if(!Wide && PC->GetEyeHeight()>1100.)
        {
            const auto Point=[&](int K)
            {
                if(I==0)
                {
                    const FVector2D Corners[]={{-1643,-644},{1643,-644},{1643,644},{-1643,644}};
                    auto P=FMath::Lerp(Corners[(K/16)%4],Corners[((K/16)+1)%4],(K%16)/16.);
                    return Zone.Center+FVector(P.X,P.Y,12);
                }
                return Zone.Center+FVector(1060*FMath::Cos(K*PI/32.),1060*FMath::Sin(K*PI/32.),12.);
            };
            for(int K=0;K<64;K+=2)
            {
                FVector2D P,Q;
                if(Projected(Point(K),P)&&Projected(Point(K+1),Q))
                    Hair(P,Q,Mark.CopyWithNewOpacity(.69f),1.7f*S);
            }
        }
    }
    for(const auto& Shot:B->Shots)
    {
        if(PC->GetEyeHeight()<1350.)break;
        FVector2D A,Z;
        if(!Projected(Shot.From,A)||!Projected(Shot.To,Z))continue;
        const float T=FMath::Clamp((B->Time-Shot.At)/.165f,0.f,1.f);
        const FVector2D L=FMath::Lerp(A,Z,FMath::Max(0.f,T-.135f));
        const FVector2D H=FMath::Lerp(A,Z,FMath::Min(1.f,T+.028f));
        Hair(L,H,Gold.CopyWithNewOpacity(.49f),3.3f*S);
        Hair(L,H,Ink(255,244,196),1.26f*S);
    }
    // Projectile tags and a short trail follow the actual parabolic path.
    for(const FCombatThrow& P:B->Projectiles)
    {
        const float T=FMath::Clamp((B->Time-P.Release)/P.Flight,0.f,1.f);
        const bool Smoke=P.Kind==ECombatPayload::Smoke;
        const FLinearColor Tint=Smoke?Ink(188,231,238):Ink(255,189,90);
        FVector2D XY;
        if(!Projected(P.VisualAt(T),XY)||!InBounds(XY,10*S))continue;
        for(int I=0;I<10;++I)
        {
            FVector2D A,Z;
            if(Projected(P.VisualAt(T-I*.022f),A) && Projected(P.VisualAt(T-(I+1)*.022f),Z))
                Hair(A,Z,Tint.CopyWithNewOpacity(.9f-I*.085f),1.8f*S);
        }
        const float R=4.f*S;
        Box(XY.X-R,XY.Y-R,R*2,R*2,Panel);
        Box(XY.X-R*.68,XY.Y-R*.68,R*1.36,R*1.36,Tint);
        Box(XY.X-18*S,XY.Y-26*S,36*S,18*S,Panel);
        Text(Smoke?TEXT("烟雾"):P.Kind==ECombatPayload::Frag?TEXT("手雷"):TEXT("榴弹"),
            XY.X,XY.Y-17*S,10,Tint,true);
        Taken.Add(FBox2D(XY-FVector2D(18*S,26*S),XY+FVector2D(18*S,4*S)));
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
    UnitTags.StableSort([](const FTag& A,const FTag& Z){return A.Head.Y<Z.Head.Y;});
    for(auto Tag:UnitTags)
    {
        const auto& F=*Tag.Unit;
        const auto P=Tag.Head;
        const bool Heavy=F.Kit.IsHeavy();
        const bool Inventory=F.Active() && (Inspect || PC->GetEyeHeight()<4200.);
        const float NameHeight=(Wide?20:23)*S;
        float W=(Wide?52:62)*S,H=NameHeight+(Inventory?18.f*S:0.f);
        if (FCString::Strlen(F.Label())==3)W+=10*S;
        if (FCString::Strlen(F.Label())==4)W+=17*S;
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
            if(Heavy)Stock(2,TEXT("榴"),F.Kit.Rounds);
        }
        Box(X,Y+H-2*S,W,2*S,Ink(26,30,35));
        if(F.Active())
            Box(X,Y+H-2*S,W*F.Health/100.f,2*S,F.Health<40?Gold:TeamBright[Team]);
    }
    if(B->bFinished)
    {
        DrawCommandPanel(CX-156*S,Height-92*S,312*S,65*S,S);
        Text(B->Winner<0?TEXT("平局"):B->Winner==0?TEXT("蓝队获胜"):TEXT("红队获胜"),CX,Height-71*S,16,
            B->Winner<0?Paper:TeamBright[B->Winner],true);
        Text(TEXT("按退格键返回部署"),CX,Height-43*S,10,Paper);
    }
    else if(B->Time<5)
    {
        DrawCommandPanel(CX-238*S,Height-50*S,476*S,34*S,S);
        Text(TEXT("滚轮升降     右键转向     数字键 1 前往村心     退格键重新部署"),CX,Height-33*S,10.5f,Paper);
    }
}
