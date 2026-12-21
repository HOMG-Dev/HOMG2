#include "Snowford/SnowfordHUD.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"
#include "CanvasItem.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"

namespace SnowfordOrders
{
const FLinearColor Ice=FLinearColor::FromSRGBColor(FColor(104,219,255));
const FLinearColor Fire=FLinearColor::FromSRGBColor(FColor(255,141,88));
const FLinearColor Shadow=FLinearColor(.003f,.009f,.015f,.79f);
float Scale(const UCanvas& C)
{
    return FMath::Min(C.SizeX/460.f,FMath::Clamp(FMath::Min(C.SizeX/1536.f,C.SizeY/864.f),.83f,2.5f));
}
}

void ASnowfordHUD::DrawOrderLines(ASnowfordController& PC,ACombatBattleSimulation& B,TArray<FBox2D>& Reserved)
{
    using namespace SnowfordOrders;
    const auto& Input=PC.OrderState();
    if(!DeploymentArt || (Input.Selected.IsEmpty() && !Input.IsBox()))return;
    const float S=Scale(*Canvas);
    const float W=Canvas->SizeX,H=Canvas->SizeY;
    auto Stroke=[&](FVector2D A,FVector2D Z,FLinearColor C,float Thickness)
    {
        const FVector2D Delta=Z-A;
        if(!DeploymentArt || Delta.SizeSquared()<.1)return;
        const float T=FMath::Max(1.f,Thickness*S);
        DrawTexture(DeploymentArt,A.X,A.Y-T*.5f,Delta.Size(),T,.765625f,.25f,.0625f,.0625f,
            C,BLEND_Translucent,1.f,false,FMath::RadiansToDegrees(FMath::Atan2(Delta.Y,Delta.X)),FVector2D(0,.5));
    };
    auto FootRing=[&](FVector2D XY,float R,FLinearColor C)
    {
        for(int32 I=0;I<2;++I)
            DrawTexture(DeploymentArt,XY.X-R,XY.Y-R*.69f,R*2,R*1.38f,I?.625f:.5f,.21875f,.125f,.25f,I?C:Shadow);
    };
    // Position the animated dashes from the destination edge. They keep flowing
    // inward at a constant screen speed even as a soldier shortens the line.
    const double Seconds=GetWorld()->GetTimeSeconds();
    const double Period=17.*S;
    const double Dash=9.5*S;
    const double Phase=FMath::Fmod(Seconds*42.*S,Period);
    const bool Preview=Input.Preview.IsSet();
    TArray<FVector,TInlineAllocator<FCombatRoster::SquadSize>> Targets;
    for(const auto& F:B.Units)
    {
        const bool Boxed=PC.InSelectionBox(F.Id);
        const bool Selected=Input.Selected.Contains(F.Id);
        if(!F.Active() || (!Boxed && !Selected))continue;
        FVector2D From,To;
        const FVector Foot=B.Figures[F.Id]->GetActorLocation();
        const bool OnScreen=PC.ProjectWorldLocationToScreen(Foot,From,true)
            && From.X>=0 && From.X<=W && From.Y>=0 && From.Y<=H;
        const float R=S*FMath::Clamp(78000./PC.GetEyeHeight(),11.,60.);
        if(OnScreen)FootRing(From,R,Boxed?FLinearColor::White:Ice);
        if(!Selected)continue;
        const auto Target=Input.Destination(F.Order);
        if(!Target.IsSet())continue;
        Targets.AddUnique(*Target);
        if(!OnScreen || FVector::DistSquared2D(Foot,*Target)<=FMath::Square(Input.RingRadiusCm))continue;

        // Trim in world space before projection. The near and far edges project
        // differently at a grazing view, especially across a raised kerb.
        FVector Rim=*Target+(Foot-*Target).GetSafeNormal2D()*Input.RingRadiusCm;
        const FVector Depth(0,0,Input.DecalHalfDepth);
        FHitResult Surface;
        if(GetWorld()->LineTraceSingleByChannel(Surface,Rim+Depth,Rim-Depth,ECC_Visibility)
           && Surface.ImpactNormal.Z>.7)Rim.Z=Surface.ImpactPoint.Z;
        if(!PC.ProjectWorldLocationToScreen(Rim,To,true))continue;
        const bool Attack=Preview?Input.Tool==ECombatOrder::Attack:F.Order.Attacking();
        const FLinearColor Color=(Attack?Fire:Ice).CopyWithNewOpacity(Preview?.72f:1.f);
        const FVector2D Delta=To-From;
        const double End=Delta.Size();
        const double Begin=R*.8;
        if(End<=Begin)continue;
        const FVector2D Axis=Delta/End;
        // Clip against both ends and cap work for targets beyond the viewport.
        const double Limit=FMath::Min(End,double(FMath::Sqrt(W*W+H*H)));
        const double First=Begin+FMath::Fmod(End-Begin+Phase,Period)-Period;
        const auto Segment=[&](double A,double Z)
        {
            if(Z<=A)return;
            const FVector2D P=From+Axis*A,Q=From+Axis*Z;
            Stroke(P,Q,Shadow,4.f);
            Stroke(P,Q,Color,2.3f);
        };
        for(double D=First;D<Limit;D+=Period)
            Segment(FMath::Max(D,Begin),FMath::Min(D+Dash,Limit));
        // Leave a small, flush contact with the rim during gaps in the pattern.
        if(End<=Limit)Segment(FMath::Max(Begin,End-2.25*S),End);
    }
    // Keep names clear of the projected footprint. The world decal draws both arcs.
    for(const FVector& Target:Targets)
    {
        FBox2D Bounds(ForceInit);
        for(int32 I=0;I<12;++I)
        {
            FVector2D Pixel;
            const FVector Offset=FRotator(0,30.*I,0).Vector()*Input.RingRadiusCm;
            if(PC.ProjectWorldLocationToScreen(Target+Offset,Pixel,true))Bounds+=Pixel;
        }
        if(Bounds.bIsValid && Bounds.Intersect(FBox2D(FVector2D::ZeroVector,FVector2D(W,H))))
            Reserved.Add(Bounds.ExpandBy(2.*S));
    }
}

void ASnowfordHUD::DrawOrderControls(ASnowfordController& PC,ACombatBattleSimulation& B)
{
    using namespace SnowfordOrders;
    const auto& Input=PC.OrderState();
    const float S=Scale(*Canvas),W=Canvas->SizeX,H=Canvas->SizeY;
    auto Text=[this,S](const FString& Str,float X,float Y,float Pt,FLinearColor Color)
    {
        FSlateFontInfo Font(GEngine->GetLargeFont(),FMath::Max(8,FMath::RoundToInt(Pt*S)),FName(TEXT("Regular")));
        FCanvasTextItem T(FVector2D(FMath::RoundToInt(X),FMath::RoundToInt(Y)),FText::FromString(Str),Font,Color);
        T.bCentreX=T.bCentreY=true;
        Canvas->DrawItem(T);
    };
    if(Input.IsBox())
    {
        const auto R=Input.Rect();
        const auto Size=R.GetSize();
        DrawRect(Ice.CopyWithNewOpacity(.12f),R.Min.X,R.Min.Y,Size.X,Size.Y);
        const auto Start=R.Min,End=R.Max;
        for(int32 I=0;I<2;++I)
        {
            const auto Color=I?Ice:Shadow;
            const float Line=I?1.35f*S:3.f*S;
            DrawLine(Start.X,Start.Y,End.X,Start.Y,Color,Line);
            DrawLine(Start.X,End.Y,End.X,End.Y,Color,Line);
            DrawLine(Start.X,Start.Y,Start.X,End.Y,Color,Line);
            DrawLine(End.X,Start.Y,End.X,End.Y,Color,Line);
        }
    }
    if(Input.Selected.IsEmpty())return;
    const float X=W*.5f-196*S,Y=H-60*S;
    auto Area=[&](float Left,float Top,float Width,float Height,EDeploymentControl Control)
    {
        Regions.Add({FBox2D(FVector2D(Left,Top),FVector2D(Left+Width,Top+Height)),{Control}});
    };
    DrawCommandPanel(X,Y,392*S,42*S,S);
    Area(X,Y,392*S,42*S,EDeploymentControl::Panel);
    DrawTexture(DeploymentArt,X+10*S,Y+11*S,19*S,19*S,0,.5f,.0625f,.125f,Ice);
    Text(FString::Printf(TEXT("选中 %d 人"),Input.Selected.Num()),X+63*S,Y+20*S,11,Ice);
    const auto Button=[&](int32 Index,EDeploymentControl Ctrl,int32 Icon,const TCHAR* Title,
                          ECombatOrder Type,FLinearColor Tint)
    {
        const float L=X+(101+96*Index)*S;
        const bool Armed=Type!=ECombatOrder::Auto && Input.Tool==Type;
        const bool Hover=Input.bValidPointer && FBox2D(FVector2D(L,Y),FVector2D(L+96*S,Y+42*S)).IsInsideOrOn(Input.Pointer);
        if(Hover || Armed)DrawRect(Tint.CopyWithNewOpacity(Armed?.26f:.16f),L+1,Y+1,96*S-2,42*S-2);
        DrawRect(FLinearColor(1,1,1,.22f),L,Y+9*S,1,24*S);
        if(Armed)DrawRect(Tint,L+5*S,Y+39*S,86*S,2*S);
        if(Type==ECombatOrder::Move)
        {
            for(int32 I=0;I<2;++I)
                DrawTexture(DeploymentArt,L+10*S,Y+10*S,21*S,21*S,I*.125f,.625f,.125f,.25f,Tint);
        }
        else DrawTexture(DeploymentArt,L+12*S,Y+12*S,17*S,17*S,Icon/16.f,.5f,.0625f,.125f,Tint);
        Text(Title,L+60*S,Y+20*S,11.4f,Armed?Tint:FLinearColor::White);
        Area(L,Y,(Index==2?99:96)*S,42*S,Ctrl);
    };
    Button(0,EDeploymentControl::MoveOrder,INDEX_NONE,TEXT("移动"),ECombatOrder::Move,Ice);
    Button(1,EDeploymentControl::AttackOrder,1,TEXT("攻击"),ECombatOrder::Attack,Fire);
    Button(2,EDeploymentControl::ReleaseOrder,0,TEXT("自主"),ECombatOrder::Auto,FLinearColor::White);
    FString Tip;
    FLinearColor Tint=FLinearColor::White;
    if(B.Time<Input.NoticeUntil)
    {
        Tip=Input.Notice;
        if(Input.bError)Tint=Fire;
    }
    else if(Input.Tool==ECombatOrder::Attack)Tip=TEXT("左键指定清剿区域    右键取消");
    else if(Input.Tool==ECombatOrder::Move)Tip=TEXT("左键指定移动位置    右键取消");
    else if(Input.bValidPointer && Input.Pointer.Y>Y && Input.Pointer.Y<Y+42*S && Input.Pointer.X>X && Input.Pointer.X<X+392*S)
        Tip=TEXT("右键移动    攻击清剿区域    自主交还指挥");
    if(!Tip.IsEmpty())
    {
        DrawCommandPanel(W*.5f-156*S,Y-34*S,312*S,29*S,S);
        Text(Tip,W*.5f,Y-20*S,10.5f,Tint);
        Area(W*.5f-156*S,Y-34*S,312*S,29*S,EDeploymentControl::Panel);
    }
}
