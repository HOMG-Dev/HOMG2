#include "Snowford/SnowfordHUD.h"
#include "Snowford/SnowfordUIStyle.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"
#include "CanvasItem.h"
#include "GlobalRenderResources.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"

namespace SnowfordOrders
{
const FLinearColor Ice=FLinearColor::FromSRGBColor(FColor(104,219,255));
const FLinearColor Fire=FLinearColor::FromSRGBColor(FColor(255,141,88));
const FLinearColor Rocket=FLinearColor::FromSRGBColor(FColor(255,207,123));
const FLinearColor Reach=FLinearColor::FromSRGBColor(FColor(92,237,200));
const FLinearColor Shadow=FLinearColor(.003f,.009f,.015f,.79f);
float Scale(const UCanvas& C)
{
    return SnowfordUI::Scale(C.SizeX,C.SizeY);
}
}

void ASnowfordHUD::DrawRocketReach(ASnowfordController& PC,ACombatBattleSimulation& B,float S)
{
    using namespace SnowfordOrders;
    const auto& Input=PC.OrderState();
    // Reproject every frame, but only resurvey terrain as the gunner or
    // surrounding geometry moves. Nothing is sampled outside designation mode.
    constexpr int32 Samples=240;
    TArray<FCanvasUVTri> Fill;
    Fill.Reserve(Samples*2);
    const auto Triangle=[&](FVector A,FVector Z,FVector C,FLinearColor Tint)
    {
        if(A.Z<=0. || Z.Z<=0. || C.Z<=0.)return;
        auto& T=Fill.AddDefaulted_GetRef();
        T.V0_Pos=FVector2D(A);T.V1_Pos=FVector2D(Z);T.V2_Pos=FVector2D(C);
        T.V0_UV=T.V1_UV=T.V2_UV=FVector2D::ZeroVector;
        T.V0_Color=T.V1_Color=T.V2_Color=Tint;
    };
    const auto Line=[&](FVector A,FVector Z,FLinearColor C,float Weight)
    {
        if(A.Z<=0. || Z.Z<=0. || FVector::DistSquared2D(A,Z)<.01)return;
        const FVector2D Delta=FVector2D(Z-A);
        const float T=FMath::Max(1.f,Weight*S);
        DrawTexture(DeploymentArt,A.X,A.Y-T*.5f,Delta.Size()+.4,T,.765625f,.25f,.0625f,.0625f,
            C,BLEND_Translucent,1.f,false,FMath::RadiansToDegrees(FMath::Atan2(Delta.Y,Delta.X)),FVector2D(0,.5));
    };
    for(int32 Id:Input.Selected)
    {
        if(!B.CanCommand(Id,Input.Team) || B.Units[Id].AvailableRockets()<=0)continue;
        const auto& F=B.Units[Id];
        auto& Cache=RocketSectors.FindOrAdd(Id);
        if(Cache.Rim.IsEmpty() || B.Time<Cache.Updated || B.Time-Cache.Updated>=.24f ||
            FVector::DistSquared2D(Cache.Origin,F.Foot)>FMath::Square(65.))
        {
            B.SampleRocketReach(Id,Samples,Cache.Rim);
            Cache.Origin=F.Foot;
            Cache.Updated=B.Time;
        }
        if(Cache.Rim.IsEmpty())continue;
        const bool Focus=!Input.Rocket.Valid() || Input.Rocket.Shooter==Id;
        const auto Tint=Reach.CopyWithNewOpacity(Focus?.16f:.075f);
        FVector InnerPrev=FVector::ZeroVector,OuterPrev=FVector::ZeroVector;
        bool PrevOpen=false;
        for(int32 I=0;I<=Samples;++I)
        {
            const FVector Edge=Cache.Rim[I%Samples];
            const FVector Near=Cache.Origin+(Edge-Cache.Origin).GetSafeNormal2D()*FCombatRocketTask::MinRange;
            const bool Open=FVector::DistSquared2D(Edge,Cache.Origin)>FMath::Square(FCombatRocketTask::MinRange+1.);
            const FVector Inner=Canvas->Project(Near,true);
            const FVector Outer=Open?Canvas->Project(Edge,true):Inner;
            if(I>0)
            {
                if(Open)Triangle(InnerPrev,Inner,Outer,Tint);
                if(PrevOpen)Triangle(InnerPrev,Outer,OuterPrev,Tint);
                if((I%4)<2)Line(InnerPrev,Inner,FLinearColor::White.CopyWithNewOpacity(.76f),1.45f);
                if(PrevOpen && Open && FVector::DistSquared2D(Cache.Rim[I-1],Edge)<FMath::Square(1250.))
                    Line(OuterPrev,Outer,Reach.CopyWithNewOpacity(Focus?.84f:.4f),1.35f);
            }
            InnerPrev=Inner;
            OuterPrev=Outer;
            PrevOpen=Open;
        }
    }
    if(!Fill.IsEmpty())
    {
        FCanvasTriangleItem Item(Fill,GWhiteTexture);
        Item.BlendMode=SE_BLEND_Translucent;
        Canvas->DrawItem(Item);
    }
    if(!Input.Aiming())return;
    if(!Input.Preview.IsSet())
    {
        const FVector2D P=Input.Pointer;
        for(int Sign:{-1,1})
        {
            const FVector2D Arm(6.*S,6.*Sign*S);
            DrawLine(P.X-Arm.X,P.Y-Arm.Y,P.X+Arm.X,P.Y+Arm.Y,Fire,2.f*S);
        }
        return;
    }
    if(!Input.Rocket.WallNormal.IsZero())
    {
        // The white ring is projected directly onto the selected wall. These
        // short ticks still expose its exact centre from a steep overhead view.
        const FVector P=Canvas->Project(*Input.Preview,true);
        for(const FVector D:{FVector(1,0,0),FVector(-1,0,0),FVector(0,1,0),FVector(0,-1,0)})
        {
            Line(P+D*3.*S,P+D*8.*S,Shadow,3.6f);
            Line(P+D*3.*S,P+D*8.*S,Rocket,1.85f);
        }
        return;
    }
    // The thin amber circle is the nominal footprint. The actual projectile
    // still has dispersion and can collide before reaching this area.
    const double Radius=FCombatThrow::DamageRadiusFor(ECombatPayload::RPG);
    FVector Prev=FVector::ZeroVector;
    for(int32 I=0;I<=72;++I)
    {
        const FVector At=Canvas->Project(*Input.Preview+FRotator(0.,5.*I,0.).Vector()*Radius,true);
        if(I>0 && I%3!=0)
        {
            Line(Prev,At,Shadow,3.5f);
            Line(Prev,At,Rocket,1.8f);
        }
        Prev=At;
    }
}

void ASnowfordHUD::DrawOrderLines(ASnowfordController& PC,ACombatBattleSimulation& B,TArray<FBox2D>& Reserved)
{
    using namespace SnowfordOrders;
    const auto& Input=PC.OrderState();
    if(!Input.TargetingRocket())RocketSectors.Reset();
    if(!DeploymentArt || (Input.Selected.IsEmpty() && !Input.IsBox()))return;
    const float S=Scale(*Canvas);
    const float W=Canvas->SizeX,H=Canvas->SizeY;
    // Reserve exactly the same edge rectangles drawn and picked below.
    if(!Input.Selected.IsEmpty())
    {
        const auto Dock=SnowfordUI::OrderDock(W,H,S,Input.Rockets(B.Units).Heavies>0);
        for(const auto& R:{Dock.identity,Dock.actions,Dock.tip})
            Reserved.Add(SnowfordUI::Bounds(R).ExpandBy(3.*S));
    }
    if(Input.TargetingRocket())DrawRocketReach(PC,B,S);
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
    struct FFootprint {FVector Center,Normal;};
    TArray<FFootprint,TInlineAllocator<FCombatRoster::SquadSize>> Targets;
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
        const auto Target=Input.Destination(F);
        if(!Target.IsSet())continue;
        const FVector Wall=Input.TargetWallNormal(F);
        if(!Targets.ContainsByPredicate([&](const auto& T){return T.Center==*Target;}))
            Targets.Add({*Target,Wall.IsZero()?FVector::UpVector:Wall});
        if(!OnScreen || FVector::DistSquared2D(Foot,*Target)<=FMath::Square(Input.RingRadiusCm))continue;

        // Trim in world space before projection. The near and far edges project
        // differently at a grazing view, especially across a raised kerb.
        FVector Rim=*Target;
        if(Wall.IsZero())
        {
            Rim+=(Foot-*Target).GetSafeNormal2D()*Input.RingRadiusCm;
            const FVector Depth(0,0,Input.DecalHalfDepth);
            FHitResult Surface;
            if(GetWorld()->LineTraceSingleByChannel(Surface,Rim+Depth,Rim-Depth,ECC_Visibility)
               && Surface.ImpactNormal.Z>.7)Rim.Z=Surface.ImpactPoint.Z;
        }
        else
        {
            // Intersect the screen line with the decal plane, not the ground.
            FVector Camera,Ray;
            if(PC.DeprojectScreenPositionToWorld(From.X,From.Y,Camera,Ray))
            {
                const FVector D=Camera-*Target;
                const FVector Axis=(Ray*D.Dot(Wall)-D*Ray.Dot(Wall)).GetSafeNormal();
                Rim+=Axis*Input.RingRadiusCm;
            }
        }
        if(!PC.ProjectWorldLocationToScreen(Rim,To,true))continue;
        const bool Strike=Preview?Input.TargetingRocket():F.Strike.Active();
        const bool Attack=Preview?Input.Tool==EDeploymentControl::AttackOrder:F.Order.Attacking();
        const FLinearColor Color=(Strike?Rocket:Attack?Fire:Ice).CopyWithNewOpacity(Preview?.83f:1.f);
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
    for(const auto& Marker:Targets)
    {
        FBox2D Bounds(ForceInit);
        FVector Right,Up;
        Marker.Normal.FindBestAxisVectors(Right,Up);
        for(int32 I=0;I<12;++I)
        {
            FVector2D Pixel;
            const double Angle=UE_DOUBLE_PI*I/6.;
            const FVector Offset=(Right*FMath::Cos(Angle)+Up*FMath::Sin(Angle))*Input.RingRadiusCm;
            if(PC.ProjectWorldLocationToScreen(Marker.Center+Offset,Pixel,true))Bounds+=Pixel;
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
    if(S<=0 || H<=0)return;
    auto Text=[this,S,W](const FString& Str,float X,float Y,float Pt,FLinearColor Color,bool Bold=false)
    {
        FCanvasTextItem T(FVector2D(FMath::RoundToInt(X),FMath::RoundToInt(Y)),FText::FromString(Str),
            SnowfordUI::Font(Pt*S,Bold),Color);
        T.bCentreX=T.bCentreY=true;
        T.Scale.X=1.f+.035f*SnowfordUI::Periphery(X,W);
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
    if(LastShownSelection!=Input.Selected)
    {
        LastShownSelection=Input.Selected;
        SelectionChangedAt=B.Time;
    }
    if(Input.Selected.IsEmpty())return;
    using Ctrl=EDeploymentControl;
    const auto Info=Input.Rockets(B.Units);
    const bool HasHeavy=Info.Heavies>0;
    const auto Dock=SnowfordUI::OrderDock(W,H,S,HasHeavy);
    const float X=Dock.actions.x,Y=Dock.actions.y,Width=Dock.actions.w;
    auto Area=[&](float Left,float Top,float Width,float Height,EDeploymentControl Control)
    {
        Regions.Add({FBox2D(FVector2D(Left,Top),FVector2D(Left+Width,Top+Height)),{Control}});
    };
    const auto& ID=Dock.identity;
    DrawCommandPanel(ID.x,ID.y,ID.w,ID.h,S);
    Area(ID.x,ID.y,ID.w,ID.h,Ctrl::Panel);
    DrawRect(SnowfordUI::Amber(),ID.x+8*S,ID.y+10*S,2*S,22*S);
    const float Lock=FMath::Clamp(1.f-(B.Time-SelectionChangedAt)/.16f,0.f,1.f);
    if(Lock>0)DrawRect(SnowfordUI::Amber().CopyWithNewOpacity(Lock),
        ID.x+8*S,ID.y+ID.h-2*S,ID.w-16*S,2*S);
    const int32 First=Input.Selected[0];
    const bool Single=Input.Selected.Num()==1 && B.Units.IsValidIndex(First);
    const FString Identity=Single?FString::Printf(TEXT("蓝方 %02d"),B.Units[First].Number+1):
        FString::Printf(TEXT("选中 %d 人"),Input.Selected.Num());
    Text(Identity,ID.x+57*S,ID.y+20*S,14,SnowfordUI::Paper(),true);
    Text(TEXT("已选"),ID.x+111*S,ID.y+20*S,10.5f,SnowfordUI::Amber());
    for(int32 Slot=0;Slot<FCombatRoster::SquadSize;++Slot)
    {
        const float Tick=ID.x+(136+Slot*11)*S;
        const bool On=Input.Selected.Contains(FCombatRoster::SoldierId(0,Slot));
        DrawRect(On?SnowfordUI::Amber():SnowfordUI::Muted().CopyWithNewOpacity(.44f),
            Tick,ID.y+(On?16:19)*S,7*S,(On?8:3)*S);
        if(On)DrawRect(SnowfordUI::Panel(),Tick+2*S,ID.y+18*S,3*S,4*S);
    }

    // A hairline rises at the outer ends by at most two logical pixels.
    // Text, world points and hit targets are not projected through this curve.
    const auto RailY=[W,H,S](float PX){return H-(8.f+2.f*SnowfordUI::Periphery(PX,W))*S;};
    const float RailX=SnowfordUI::Edge*S;
    for(int32 I=0;I<8;++I)
    {
        const float L=RailX+(W-2*RailX)*I/8, R=RailX+(W-2*RailX)*(I+1)/8;
        DrawLine(L,RailY(L),R,RailY(R),SnowfordUI::Amber().CopyWithNewOpacity(.55f),FMath::Max(1.f,S));
    }
    DrawCommandPanel(X,Y,Width,Dock.actions.h,S);
    Area(X,Y,Width,Dock.actions.h,Ctrl::Panel);
    DrawTexture(DeploymentArt,X+10*S,Y+11*S,19*S,19*S,0,.5f,.0625f,.125f,SnowfordUI::Muted());
    Text(TEXT("行动指令"),X+63*S,Y+20*S,11,SnowfordUI::Paper());
    float L=X+101*S;
    auto Button=[&](Ctrl Control,int32 Icon,const TCHAR* Title,FLinearColor Tint,float Span=96.f,bool Enabled=true)
    {
        const float BW=Span*S;
        const bool Armed=Input.Tool==Control;
        const bool Hover=Input.bValidPointer && FBox2D(FVector2D(L,Y),FVector2D(L+BW,Y+42*S)).IsInsideOrOn(Input.Pointer);
        if(Enabled && (Hover || Armed))DrawRect(Tint.CopyWithNewOpacity(Armed?.26f:.16f),L+1,Y+1,BW-2,42*S-2);
        DrawRect(SnowfordUI::Divider(),L,Y+9*S,FMath::Max(1.f,S),24*S);
        if(Armed)
        {
            DrawRect(SnowfordUI::Amber(),L+5*S,Y+38*S,BW-10*S,2*S);
            DrawRect(SnowfordUI::Amber(),L+5*S,Y+33*S,2*S,7*S);
        }
        else if(!Enabled)
            DrawLine(L+9*S,Y+31*S,L+29*S,Y+9*S,SnowfordUI::Muted(),1.5f*S);
        else if(Hover)
            DrawRect(SnowfordUI::Paper(),L+6*S,Y+38*S,14*S,2*S);
        if(Control==Ctrl::MoveOrder)
        {
            for(int32 I=0;I<2;++I)
                DrawTexture(DeploymentArt,L+10*S,Y+10*S,21*S,21*S,I*.125f,.625f,.125f,.25f,Tint);
        }
        else DrawTexture(DeploymentArt,L+12*S,Y+12*S,17*S,17*S,Icon/16.f,.5f,.0625f,.125f,Tint);
        const bool Launcher=Control==Ctrl::RocketOrder || Control==Ctrl::CancelRocket;
        Text(Title,L+(Launcher?61.f:60.f)*S,Y+20*S,11.4f,Armed || !Enabled?Tint:FLinearColor::White);
        if(Launcher)
        {
            DrawRect(Shadow.CopyWithNewOpacity(.48f),L+95*S,Y+11*S,21*S,20*S);
            Text(FString::FromInt(Info.Rounds),L+105.5f*S,Y+20*S,10.5f,Tint);
        }
        if(Enabled)Area(L,Y,BW,42*S,Control);
        L+=BW;
    };
    Button(Ctrl::MoveOrder,INDEX_NONE,TEXT("移动"),Ice);
    Button(Ctrl::AttackOrder,1,TEXT("攻击"),Fire);
    if(HasHeavy)
    {
        if(Info.Assigned!=INDEX_NONE)
            Button(Ctrl::CancelRocket,10,Info.AssignedCount>1?TEXT("全部取消"):TEXT("取消打击"),Rocket,122.f);
        else Button(Ctrl::RocketOrder,10,TEXT("发射 RPG"),Info.Available>0?Rocket:FLinearColor(.56f,.56f,.56f,.65f),
            122.f,Info.Available>0);
    }
    Button(Ctrl::ReleaseOrder,0,TEXT("自主"),FLinearColor::White);
    FString Tip;
    FLinearColor Tint=FLinearColor::White;
    const auto* Last=B.Units.IsValidIndex(Info.LastShooter)?&B.Units[Info.LastShooter]:nullptr;
    if(Input.TargetingRocket())
    {
        const auto& Aim=Input.Rocket;
        if(!Input.Aiming())Tip=TEXT("选择地面或墙面    单发打击    右键取消");
        else if(Aim.Valid())
        {
            Tip=FString::Printf(TEXT("%02d 号  ·  %s %.0f 米    左键指定一发    右键取消"),
                B.Units[Aim.Shooter].Number+1,Aim.WallNormal.IsZero()?TEXT("地面"):TEXT("墙面"),Aim.Distance*.01);
            Tint=Rocket;
        }
        else
        {
            Tint=Fire;
            switch(Aim.Check)
            {
                case ERocketCheck::TooClose:
                    Tip=FString::Printf(TEXT("距离过近    最短 %.1f 米"),FCombatRocketTask::MinRange*.01);
                    break;
                case ERocketCheck::TooFar:
                    Tip=FString::Printf(TEXT("超出射程    最远 %.0f 米"),FCombatRocketTask::MaxRange*.01);
                    break;
                case ERocketCheck::Friendly:Tip=TEXT("友军在射线或爆炸范围内");break;
                case ERocketCheck::Blocked:Tip=TEXT("射线受阻    请另选位置");break;
                case ERocketCheck::Empty:Tip=TEXT("火箭弹已用尽");break;
                case ERocketCheck::WallGone:Tip=TEXT("请选择建筑墙面或地面");break;
                default:Tip=TEXT("请指定地面或墙面");break;
            }
        }
    }
    else if(B.Time<Input.NoticeUntil)
    {
        Tip=Input.Notice;
        if(Input.bError)Tint=Fire;
    }
    else if(Input.Tool==Ctrl::AttackOrder)Tip=TEXT("左键指定清剿区域    右键取消");
    else if(Input.Tool==Ctrl::MoveOrder)Tip=TEXT("左键指定移动位置    右键取消");
    else if(Info.AssignedCount>1)
    {
        Tip=FString::Printf(TEXT("已选中 %d 个指定打击    单选可分别取消"),Info.AssignedCount);
        Tint=Rocket;
    }
    else if(Info.Assigned!=INDEX_NONE)
    {
        const auto& F=B.Units[Info.Assigned];
        const bool Preparing=F.Pending.Owner==F.Id && F.Pending.IsPlayerStrike();
        const TCHAR* Status=TEXT("等待安全时机");
        if(Preparing)Status=TEXT("瞄准中");
        else if(F.Strike.Lane==ERocketCheck::Friendly)Status=TEXT("等待友军离开");
        else if(F.Strike.Lane==ERocketCheck::Blocked)Status=TEXT("射线受阻");
        else if(F.Strike.Lane==ERocketCheck::TooClose || F.Strike.Lane==ERocketCheck::TooFar)Status=TEXT("当前距离不合适");
        else if(B.Squads[F.Team].Helper==F.Id)Status=TEXT("优先救援");
        else if(F.bDressing)Status=TEXT("优先处理伤势");
        Tip=FString::Printf(TEXT("%02d 号  ·  %s     %s"),F.Number+1,F.Strike.OnWall()?TEXT("墙面打击"):TEXT("指定打击"),Status);
        Tint=Rocket;
    }
    else if(B.Time-Info.LastWallLost<2.1f && (!Last || Last->Strike.LastLaunch<Info.LastWallLost))
    {
        Tip=TEXT("目标墙面已损毁    打击已取消");
        Tint=Rocket;
    }
    else if(Last && B.Time-Last->Strike.LastLaunch<2.1f)
    {
        Tip=FString::Printf(TEXT("%02d 号  ·  已发射一枚    任务完成"),Last->Number+1);
        Tint=Rocket;
    }
    else if(Input.bValidPointer && Input.Pointer.Y>Y && Input.Pointer.Y<Y+42*S && Input.Pointer.X>X && Input.Pointer.X<X+Width)
    {
        if(HasHeavy && Input.Pointer.X>X+293*S && Input.Pointer.X<X+415*S)
            Tip=Info.Available>0?TEXT("指定地面或墙面    单发打击"):Info.Rounds?TEXT("正在发射最后一枚"):TEXT("火箭弹已用尽");
        else Tip=TEXT("右键移动    攻击清剿区域    自主交还指挥");
    }
    if(!Tip.IsEmpty())
    {
        const auto& R=Dock.tip;
        DrawCommandPanel(R.x,R.y,R.w,R.h,S);
        Text(Tip,R.x+R.w*.5f,R.y+R.h*.5f,10.5f,Tint);
        Area(R.x,R.y,R.w,R.h,EDeploymentControl::Panel);
    }
}
