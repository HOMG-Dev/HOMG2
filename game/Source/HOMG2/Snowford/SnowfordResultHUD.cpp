#include "Snowford/SnowfordHUD.h"
#include "Snowford/SnowfordUIStyle.h"
#include "Snowford/SnowfordUILayout.h"
#include "Combat/CombatBattle.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"

void ASnowfordHUD::DrawResult(const ACombatBattleSimulation& Battle,float Scale)
{
    if(!Canvas || Scale<=0.f || !Battle.bFinished)return;

    const SnowfordUI::Box Frame=SnowfordUI::ResultBox(Canvas->SizeX,Canvas->SizeY,Scale);
    if(Frame.w<=0.f || Frame.h<=0.f)return;
    const float S=Frame.w/384.f;
    DrawCommandPanel(Frame.x,Frame.y,Frame.w,Frame.h,S);

    // All content shares the same scale and origin as the reserved result card.
    const auto Rect=[this,&Frame,S](float X,float Y,float W,float H,FLinearColor Color)
    {
        const float L=FMath::RoundToInt(Frame.x+X*S),T=FMath::RoundToInt(Frame.y+Y*S);
        DrawRect(Color,L,T,
            FMath::Max(1.f,float(FMath::RoundToInt(Frame.x+(X+W)*S))-L),
            FMath::Max(1.f,float(FMath::RoundToInt(Frame.y+(Y+H)*S))-T));
    };
    const auto Label=[this,&Frame,S](const FString& Text,float X,float Y,float Size,FLinearColor Color,bool Bold=false)
    {
        FCanvasTextItem Item(FVector2D(FMath::RoundToInt(Frame.x+X*S),FMath::RoundToInt(Frame.y+Y*S)),
            FText::FromString(Text),SnowfordUI::Font(Size*S,Bold),Color);
        Item.bCentreX=Item.bCentreY=true;
        Canvas->DrawItem(Item);
    };

    const int32 Winner=Battle.Winner;
    const bool bDecisive=Winner==0 || Winner==1;
    Label(TEXT("战斗结束"),60.f,18.f,10.5f,SnowfordUI::Muted());
    Label(Winner==0?TEXT("蓝方获胜"):Winner==1?TEXT("红方获胜"):TEXT("平局"),
        192.f,18.f,16.f,bDecisive?SnowfordUI::Team(Winner):SnowfordUI::Paper(),true);
    Rect(12.f,34.f,360.f,1.f,SnowfordUI::Amber());

    // CountActive is the simulation's action-capable subset, not a death count.
    for(int32 Team=0;Team<2;++Team)
    {
        const int32 Active=Battle.CountActive(Team);
        const int32 Incapacitated=FCombatRoster::SquadSize-Active;
        const float RowY=50.f+28.f*Team;
        Label(Team==0?TEXT("蓝方"):TEXT("红方"),48.f,RowY,12.f,SnowfordUI::Team(Team),true);
        Label(FString::Printf(TEXT("可行动 %d"),Active),151.f,RowY,11.f,SnowfordUI::Paper(),true);
        Label(FString::Printf(TEXT("失去战斗力 %d"),Incapacitated),290.f,RowY,11.f,SnowfordUI::Muted());
    }
    Rect(24.f,64.f,336.f,1.f,SnowfordUI::Divider());
    Rect(12.f,92.f,360.f,1.f,SnowfordUI::Divider());

    Label(TEXT("Backspace  返回部署"),192.f,106.f,11.f,SnowfordUI::Paper());
}
