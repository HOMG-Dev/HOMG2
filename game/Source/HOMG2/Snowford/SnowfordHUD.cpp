#include "Snowford/SnowfordHUD.h"
#include "Combat/CombatBattle.h"
#include "Snowford/SnowfordMode.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "CanvasItem.h"
#include "Components/SkeletalMeshComponent.h"
#include "Styling/CoreStyle.h"

namespace
{
FLinearColor Ink(int R,int G,int B,float A=1.f)
{
    FLinearColor C=FLinearColor::FromSRGBColor(FColor(R,G,B)); C.A=A;return C;
}
const FLinearColor TeamDark[]={Ink(16,85,157,.96f),Ink(163,48,40,.96f)};
const FLinearColor TeamBright[]={Ink(103,205,255),Ink(255,126,99)};
const FLinearColor Paper=Ink(249,250,247), Gold=Ink(231,192,111), Panel=Ink(16,23,30,.92f);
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
    if(!B||B->Units.Num()!=14)return;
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
        Box(CX-247*D,Top,494*D,48*D,Panel);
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
            Box(Center-41*D,Top+8*D,82*D,30*D,Ink(40,47,53));
            Text(Zone==0?TEXT("A  大楼"):TEXT("B  广场"),Center,Top+21*D,11,Clash?Paper:Mark,true);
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
            Text(I==0?TEXT("A"):TEXT("B"),X,Y,12,Mark,true);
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
        float W=(Wide?52:62)*S,H=(Wide?20:23)*S;
        if (FCString::Strlen(F.Label())==3)W+=10*S;
        if (FCString::Strlen(F.Label())==4)W+=17*S;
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
        Box(X-1,Y-1,W+2,H+2,Ink(11,18,24,.81f));
        Box(X,Y,W,H,F.bDead?Ink(70,69,68):TeamDark[Team]);
        Box(X,Y,16*S,H,Ink(9,19,29,.48f));
        Text(FString::FromInt(F.Number+1),X+8*S,Center.Y-1,10,TeamBright[Team],true);
        Text(F.Label(),Center.X+8*S,Center.Y-1,Wide?10.5f:11.4f,!F.Active()?Ink(255,227,156):Paper,true);
        Box(X,Y+H-2*S,W,2*S,Ink(26,30,35));
        if(F.Active())
            Box(X,Y+H-2*S,W*F.Health/100.f,2*S,F.Health<40?Gold:TeamBright[Team]);
    }
    if(B->bFinished)
    {
        Box(CX-156*S,Height-92*S,312*S,65*S,Panel);
        Text(B->Winner<0?TEXT("平局"):B->Winner==0?TEXT("蓝队获胜"):TEXT("红队获胜"),CX,Height-71*S,16,
            B->Winner<0?Paper:TeamBright[B->Winner],true);
        Text(TEXT("Backspace   再战一局"),CX,Height-43*S,10,Paper);
    }
    else if(B->Time<13)
    {
        Box(CX-219*S,Height-48*S,438*S,31*S,Panel);
        Text(TEXT("WASD 随视角平移     滚轮 升降     右键 旋转/俯仰     1 村心     Tab 标记"),CX,Height-33*S,10.5f,Paper);
    }
}
