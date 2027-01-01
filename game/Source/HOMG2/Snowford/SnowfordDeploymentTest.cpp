#include "Snowford/SnowfordMode.h"

#if !UE_BUILD_SHIPPING
#include "Snowford/SnowfordHUD.h"
#include "Combat/CombatBattle.h"
#include "InputKeyEventArgs.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#include "Combat/CombatEffectsComponent.h"
#include "Combat/CombatGround.h"
#include "Snowford/SnowfordBattle.h"
#endif

FVector2D ASnowfordHUD::TestPoint(FDeploymentTarget Target) const
{
    for(const auto& Region:Regions)
        if(Region.Target==Target)return Region.Rect.GetCenter();
    return FVector2D(-1,-1);
}

void ASnowfordController::CheckDeploymentInput()
{
    auto* B=GetBattle();
    auto* View=Cast<ASnowfordHUD>(GetHUD());
    if(!B || !View || B->View().Units.IsEmpty())return;
#if WITH_EDITOR
    if(DeploymentFrame<30 && FAssetCompilingManager::Get().GetNumRemainingAssets()!=0)return;
#endif
    int32 Width,Height;
    GetViewportSize(Width,Height);
    const int32 Frame=++DeploymentFrame;
    const FString Dir=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/
        (B->View().bCombined?TEXT("Support/CombinedDeployment"):TEXT("Support/Deployment")));
    const auto Shot=[&](const FString& Name)
    {
        if(!FScreenshotRequest::IsScreenshotRequested())
            FScreenshotRequest::RequestScreenshot(Dir/(Name+TEXT(".png")),false,false);
    };
    using Control=EDeploymentControl;
    const auto At=[&](Control Which,int32 Id=INDEX_NONE){return View->TestPoint({Which,Id});};
    const auto Key=[&](FKey Button,EInputEvent Event)
    {
        FInputKeyEventArgs P;
        P.Key=Button; P.Event=Event; P.AmountDepressed=Event==IE_Released?0.f:1.f;
        P.InputDevice=INPUTDEVICEID_NONE; P.ControllerId=0; P.NumSamples=1; P.DeltaTime=1.f/60.f;
        InputKey(P);
    };
    const auto Left=[&](bool Press){Key(EKeys::LeftMouseButton,Press?IE_Pressed:IE_Released);};
    const auto Click=[&](FVector2D Pos)
    {
        TestPointer=Pos; Left(true); Left(false);
    };
    const auto Check=[&](bool Expected,const TCHAR* What)
    {
        if(!Expected)
        {
            ++DeploymentFailures;
            UE_LOG(LogCombat,Error,TEXT("Deployment check %d: %s, pointer %s selected=%d result=%d"),
                Frame,What,*TestPointer.ToString(),Deployment.Selected,int32(Deployment.Placement));
        }
        else UE_LOG(LogCombat,Display,TEXT("Deployment passed: %s"),What);
    };
    if(B->View().bCombined)
    {
        if(Frame==1)IFileManager::Get().MakeDirectory(*Dir,true);
        if(Frame==48)
        {
            bool Access=true;
            for(const auto& F:B->View().Units)
            {
                const FVector2D Pt=At(Control::Roster,F.Id);
                Access&=Pt.X>0 && Pt.Y>0 && Pt.X<Width && Pt.Y<Height &&
                    View->Pick(Pt)==FDeploymentTarget{Control::Roster,F.Id};
            }
            Check(Access && B->IsDeploying(),TEXT("combined roster hit targets"));
            Click(At(Control::Roster,B->View().Units.Num()-1));
        }
        if(Frame==51)
        {
            Check(Deployment.Selected==B->View().Units.Num()-1,TEXT("last additional squad slot selectable"));
            Shot(TEXT("Roster"));
        }
        if(Frame==55)Click(At(Control::Start));
        if(Frame==72)
        {
            Check(!B->IsDeploying() && B->View().Time>0,TEXT("start combined engagement"));
            const auto Member=B->View().Units.FindByPredicate([&](const auto& F){
                return F.Squad>=2 && B->CanCommand(F.Id,0);});
            if(Member)
            {
                Key(EKeys::LeftControl,IE_Pressed);
                Click(At(Control::Soldier,Member->Id));
                Key(EKeys::LeftControl,IE_Released);
                TArray<int32> Expected;
                for(const auto& F:B->View().Units)
                    if(F.Squad==Member->Squad && B->CanCommand(F.Id,0))Expected.Add(F.Id);
                Check(Orders.Selected==Expected,TEXT("choose a single additional squad"));
                Key(EKeys::LeftShift,IE_Pressed);
                Key(EKeys::LeftControl,IE_Pressed);
                Click(At(Control::Soldier,0));
                Key(EKeys::LeftControl,IE_Released);
                Key(EKeys::LeftShift,IE_Released);
                Check(Orders.Selected.Num()==B->View().TeamSize[0],TEXT("add another squad to selection"));
            }
        }
        if(Frame==75)Shot(TEXT("Selection"));
        if(Frame>=81 && !FScreenshotRequest::IsScreenshotRequested())
        {
            UE_LOG(LogCombat,Display,TEXT("Combined deployment complete failures=%d"),DeploymentFailures);
            FPlatformMisc::RequestExitWithStatus(false,DeploymentFailures?1:0);
        }
        return;
    }
    if(B->View().Units.Num()!=FCombatRoster::Total)return;
    const auto Project=[&](FVector Foot)
    {
        FVector2D Pt(-1,-1);
        ProjectWorldLocationToScreen(Foot,Pt,true);
        return Pt;
    };
    const auto BeginDrag=[&](Control Source,int32 Id,FVector2D To)
    {
        TestPointer=At(Source,Id);
        Left(true);
        TestPointer=To;
    };
    const auto Moved=[&](int32 Id)
    {
        const auto& F=B->View().Units[Id];
        return !F.Foot.Equals(TestFormation[Id],50.) && F.Foot==F.PreviousFoot
            && F.Foot.Equals(B->Figures[Id]->GetActorLocation(),1.);
    };
#if WITH_EDITOR
    int32 ViewIndex=INDEX_NONE;
    if(FParse::Value(FCommandLine::Get(),TEXT("ProjectileView="),ViewIndex))
    {
        FString Out=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Support/SupportUse/Frames"));
        FParse::Value(FCommandLine::Get(),TEXT("ProjectileFramesDir="),Out);
        if(Frame==1)IFileManager::Get().MakeDirectory(*Out,true);
        if(Frame==50)
        {
            B->StartEncounter();
            bDrawStatus=bDrawBattleStatus=false;
        }
        const bool Quick=FParse::Param(FCommandLine::Get(),TEXT("ProjectileQuick"));
        const int32 Age=Frame-50;
        const bool Slow=FParse::Param(FCommandLine::Get(),TEXT("ProjectileSlow"));
        const int32 Scale=Slow?4:1; // -UseFixedTimeStep -FPS=240 for slow motion capture
        const double Seconds=Age/(60.*Scale);
        FVector Centre(-1420.,0.,125.);
        double Distance=1940.;
        Look=FRotator(-55.,-90.,0.);
        if(ViewIndex==1 || ViewIndex==4)
        {
            Centre=FVector(-2200.,0.,117.);
            Distance=515.;
            Look=FRotator(-11.,-77.,0.);
        }
        if(ViewIndex==2)
        {
            Centre=FVector(590.,0.,145.);
            Distance=5850.;
            Look=FRotator(-39.,-90.,0.);
        }
        if(ViewIndex==3)
        {
            Centre=FVector(3700.,-150.,264.);
            Distance=1860.;
            Look=FRotator(-10.,-105.,0.);
        }
        if(ViewIndex>=8)
        {
            const double T=FMath::Max(0.,Seconds-2.117);
            const double Phase=FMath::SmoothStep(0.,18.,T);
            Centre=FVector(3400.,0.,250.+Phase*371.)+B->View().Wind*(T*.655);
            Distance=1940.+Phase*1500.;
            const double Azimuth=ViewIndex==8?-94.:ViewIndex==9?
                -20.-225.*FMath::SmoothStep(0.,11.,T):20.;
            Look=FRotator(ViewIndex==10?-71.:ViewIndex==9?-35.-Phase*24.:-19.-Phase*26.,Azimuth,0.);
        }
        if(ViewIndex==11)
        {
            const double T=FMath::Clamp(Seconds-2.117,0.,6.);
            Centre=FVector(3475.,-10.,143.+T*43.)+B->View().Wind*T*.53;
            Distance=1090.+T*201.;
            Look=FRotator(-9.,-108.+T*3.,0.);
        }
        if(ViewIndex==12 || ViewIndex==14 || ViewIndex==16)
        {
            Centre=FVector(3400.,0.,220.);
            Distance=3560.;
            Look=FRotator(-55.,-90.,0.);
        }
        if(ViewIndex==13)
        {
            Centre=FVector(1120.,-959.,223.);
            Distance=1370.;
            Look=FRotator(-8.,-118.,0.);
        }
        if(ViewIndex==15)
        {
            const double T=FMath::Max(0.,Seconds-4.85);
            Centre=FVector(-625.,0.,128.+T*25.)+B->View().Wind*T*.52;
            Distance=1280.+T*99.;
            Look=FRotator(-14.-T*1.27,-94.,0.);
        }
        if(ViewIndex==17 || ViewIndex==18)
        {
            const double T=FMath::Max(0.,Seconds-2.117);
            Centre=FVector(3400.,0.,118.+FMath::Min(T,6.)*37.)+B->View().Wind*(T*.50);
            Distance=(ViewIndex==17?1790.:1340.)+T*72.;
            Look=ViewIndex==17?FRotator(-49.,123.,0.):FRotator(-21.,-88.,0.);
        }
        if(ViewIndex==19)
        {
            const double T=FMath::Max(0.,Seconds-1.05);
            Centre=FVector(1740.,-734.,151.+FMath::Min(T,6.)*45.)+B->View().Wind*(T*.54);
            Distance=1920.+T*70.;
            Look=FRotator(-38.,-126.,0.);
        }
        if(ViewIndex>=20 && ViewIndex<=24)
        {
            const bool Earth=ViewIndex==21 || ViewIndex==23;
            const bool Grenade=ViewIndex==22 || ViewIndex==23;
            Centre=Earth?FVector(4200.,850.,32.):FVector(3400.,0.,39.);
            const double Zoom=FMath::SmoothStep(2.4,4.7,Seconds);
            Look=FRotator(-33.-Zoom*7.,-108.+Zoom*27.,0.);
            Distance=FMath::Lerp(Grenade?1110.:1690.,Grenade?393.:746.,Zoom);
            if(ViewIndex==24){Centre=FVector(3600.,22.,6.);Distance=1120.;Look=FRotator(-65.,-90.,0.);}
        }
        const bool TestGun=ViewIndex==25 || ViewIndex==26;
        if(TestGun)
        {
            // Actual scene traces, no injected contact points or material IDs.
            // The first single shot is followed by four close hits. A separate
            // sky miss and a body hit must not generate ground debris.
            const bool Road=ViewIndex==26;
            Centre=Road?FVector(3400.,0.,39.):FVector(4200.,850.,42.);
            Look=FRotator(-32.,-103.,0.);
            Distance=Road?408.:508.;
            auto* Battle=CastChecked<ASnowfordBattle>(B);
            const auto* Map=Battle->CreateRouteProvider();
            constexpr int32 Frames[]={60,113,118,122,127,161,165};
            const FVector2D Offset[]={{-46.,-1.},{-108.,16.},{-15.,-27.},{68.,12.},{117.,-11.},{0.,0.},{0.,0.}};
            for(int I=0;I<UE_ARRAY_COUNT(Frames);++I)
            {
                if(Age!=Frames[I]*Scale)continue;
                const auto Point=Map->Ground(Centre+FVector(Offset[I],0.));
                const FVector Start=Point+FVector(-1170.,253.,230.);
                const FVector End=I>=5?Start+FVector(0.,0.,900.):Point+(Point-Start)*.05;
                FHitResult Hit;
                const bool Blocked=!Map->Sees(Start,End,&Hit);
                auto* FX=B->FindComponentByClass<UCombatEffectsComponent>();
                auto* Ground=B->FindComponentByClass<UCombatGroundComponent>();
                Check(FX && Ground && Blocked==(I<5),TEXT("gun effect contact"));
                if(FX && Ground)FX->Gunshot({0,Start,Blocked?Hit.ImpactPoint:End,B->View().Time},Start,I>1,I==6,Hit,*Map,*Ground);
            }
        }
        // Optional side light for comparing the same impact from different
        // azimuths. Only the review camera changes, never the light or seed.
        float PlumeYaw=0.f;
        const bool PlumeView=ViewIndex==8 || ViewIndex==9 || ViewIndex==18 || ViewIndex==19;
        if(PlumeView && FParse::Value(FCommandLine::Get(),TEXT("PlumeYaw="),PlumeYaw))
        {
            const double T=FMath::Max(0.,Seconds-(ViewIndex==19?1.042:2.117));
            const FVector Origin=ViewIndex==19?FVector(1655.,-513.,93.):FVector(3400.,0.,22.);
            const double Lift=188.+147.*(1.-FMath::Exp(-T*1.3))+FMath::Min(T,12.)*28.;
            const double Drift=.59+.12*FMath::SmoothStep(4.,17.,T);
            Centre=Origin+FVector(0.,0.,Lift)+B->View().Wind*(T*Drift);
            const double Follow=FMath::SmoothStep(1.8,6.5,T);
            Centre.Z+=115.*Follow;
            Distance=2010.+FMath::Min(T,15.)*96.+FMath::Max(0.,T-15.)*42.+213.*Follow;
            const double Sweep=ViewIndex==9?FMath::SmoothStep(0.,11.,T):0.;
            const double AboveTrees=ViewIndex==9?
                29.*FMath::SmoothStep(1.4,4.65,T)-15.*FMath::SmoothStep(5.2,8.5,T):0.;
            Look=FRotator(-31.-AboveTrees,PlumeYaw-162.*Sweep,0.);
        }
        if(ViewIndex==5)
        {
            Centre=FVector(-770.,0.,62.);
            Distance=790.;
            Look=FRotator(-14.,-87.,0.);
        }
        if(ViewIndex==6)
        {
            Centre=FVector(-2220.,0.,160.);
            if(B->View().Projectiles.Num())
            {
                const auto& P=B->View().Projectiles[0];
                Centre=P.DisplayPoint(B->ProjectileAlpha())-P.Velocity.GetSafeNormal()*134.;
            }
            else if(B->View().Blasts.Num())Centre=B->View().Blasts[0].Origin;
            Distance=540.;
            Look=FRotator(-24.,-78.,0.);
        }
        if(ViewIndex==7)
        {
            Centre=FVector(-2180.,0.,168.);
            if(B->View().Projectiles.Num())Centre=B->View().Projectiles[0].DisplayPoint(B->ProjectileAlpha());
            else if(B->View().Blasts.Num())Centre=B->View().Blasts[0].Origin;
            Centre.Z+=16.;
            Distance=321.;
            Look=FRotator(-16.,-87.,0.);
        }
        // Hold a fixed world-space camera for comparing the same initial
        // impulse and the return of the debris in plan and elevation.
        const bool BurstView=ViewIndex>=20 && ViewIndex<=23 && FParse::Param(FCommandLine::Get(),TEXT("BurstView"));
        if(BurstView)
        {
            const bool Earth=ViewIndex==21 || ViewIndex==23;
            const float Size=ViewIndex>=22?.62f:1.f;
            float Angle=35.f,Heading=-108.f,Range=2210.f;
            FParse::Value(FCommandLine::Get(),TEXT("BurstAngle="),Angle);
            FParse::Value(FCommandLine::Get(),TEXT("PlumeYaw="),Heading);
            FParse::Value(FCommandLine::Get(),TEXT("BurstRange="),Range);
            Look=FRotator(-FMath::Clamp(Angle,3.f,89.f),Heading,0.);
            Centre=Earth?FVector(4200.,850.,16.):FVector(3400.,0.,20.);
            // Keep the pre-impact elevation even after the crater is cut.
            float Coordinate=0.f;
            if(FParse::Value(FCommandLine::Get(),TEXT("BurstX="),Coordinate) ||
               FParse::Value(FCommandLine::Get(),TEXT("BurstY="),Coordinate))
            {
                if(Frame==1)TestPosition=B->ProjectilePreviewTarget();
                Centre=TestPosition+FVector(0.,0.,16.);
            }
            Centre.Z+=Size*452.*FMath::Cos(FMath::DegreesToRadians(Angle));
            Distance=Size*Range;
        }
        const bool TestScreens=ViewIndex==27;
        if(TestScreens)
        {
            Centre=FVector(3400.,0.,175.);
            Distance=5400.;
            Look=FRotator(-36.,-83.,0.);
        }
        Pivot=Centre;
        Radius=Distance;
        EyeHeight=DesiredHeight=-Look.Vector().Z*Distance;
        UpdateRig();
        // Frame windows in 60 Hz time, including the complete residual plume.
        constexpr int32 Starts[]={30,30,86,110,30,132,109,98,102,102,102,102,102,40,102,244,102,90,90,36};
        constexpr int32 Ends[]={336,252,438,764,150,336,133,292,2730,906,2730,472,912,576,720,1710,2730,526,436,536};
        const int32 Index=FMath::Clamp(ViewIndex,0,int32(UE_ARRAY_COUNT(Starts))-1);
        const bool FullTake=BurstView && FParse::Param(FCommandLine::Get(),TEXT("BurstFullTake"));
        const int32 Begin=(TestScreens?36:Starts[Index])*Scale,Count=(TestScreens?1240:FullTake?1110:Ends[Index])*Scale;
        bool Sample=Slow || ViewIndex==7 || Age%2==0;
        if(Quick)
        {
            const int32 Impact=Index==15?291:Index==13?64:127;
            const int32 Since=Age-Impact;
            Sample=Age%12==0 || (Age>=90 && Age<=160 && Age%4==0);
            if(Index>=8)Sample=Age%(Since<54?(Index==11?2:4):Since<505?30:60)==0;
        }
        else if(FParse::Param(FCommandLine::Get(),TEXT("BlastReel")) && ViewIndex==8 && Age>660)
            Sample=Age%8==0;
        if(FParse::Param(FCommandLine::Get(),TEXT("BlastReel")))
        {
            if(Index==11 && Age>325)Sample=false;
            if(Index==9 && Age>824)Sample=false;
            if(Index==13 && Age>380)Sample=false;
            if(Index==15 && Age>634)Sample=false;
        }
        const bool SparkClip=FParse::Param(FCommandLine::Get(),TEXT("SparkClip"));
        const int Hit=Index==15?291:Index==13?65:Index==19?63:127;
        if(SparkClip)
        {
            const int Relative=Age-Hit*Scale;
            if(Quick)Sample=Relative>=-4 && Relative<=34?true:Age%12==0;
            if(Slow)Sample=Relative>=-30 && Relative<=219;
            if(Quick && Index==17 && Relative>200)Sample=false;
            if(Index==15 && Relative>220)Sample=false;
        }
        if(ViewIndex>=20 && ViewIndex<=24)
        {
            if(Quick)Sample=(Age>=56 && Age<=82 && Age%2==0) || Age==100 || Age==170 || Age==240 || Age==305 || Age==348;
            if(Slow)Sample=Age>=224 && Age<348;
        }
        if(BurstView)Sample=!Quick || (Age>=60 && Age<100 && Age%2==0) || Age%10==0;
        if(FullTake && !Slow)Sample=Quick?Sample && (Age<221 || Age%60==0):Age%2==1;
        if(TestGun)Sample=Age>=42*Scale && Age<192*Scale && (!Quick || Age%3==0);
        if(TestScreens)Sample=Age%(Quick?(Age<264?24:60):2)==0 || Age==1230;
        const int32 EndFrame=TestGun?192*Scale:FullTake?Count:BurstView?(Quick?220:288)*Scale:
            ViewIndex>=20 && ViewIndex<=24?(Slow?350:360):Count+2;
        if(Age>=Begin && Age<Count && Age<EndFrame && Sample && !FScreenshotRequest::IsScreenshotRequested())
            FScreenshotRequest::RequestScreenshot(Out/FString::Printf(TEXT("FX%d_%04d.png"),ViewIndex,Age),false,false);
        if(Age>=EndFrame && !FScreenshotRequest::IsScreenshotRequested())
        {
            UE_LOG(LogCombat,Display,TEXT("Projectile clip %d complete %.2f"),ViewIndex,Seconds);
            FPlatformMisc::RequestExit(false);
        }
        return;
    }
#endif
    // Opt-in encounter capture. Only deployment, orders and the spectator
    // are scripted. Both teams fight using the live decision loop.
    if(FParse::Param(FCommandLine::Get(),TEXT("CombatContactFilm")))
    {
        const FString Output=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Support/CombatIntent/Contact"));
        const bool Close=FParse::Param(FCommandLine::Get(),TEXT("ContactClose"));
        if(Frame==1)IFileManager::Get().MakeDirectory(*Output,true);
        if(Frame==25)
        {
            Pivot=FVector(Close?-3420.:-5200.,0,0);
            EyeHeight=DesiredHeight=Close?1750.:3680.;
            Look=FRotator(-53.,-90.,0.);
            FreeLook(0);
            for(int32 I=0;I<(Close?1:3);++I)
            {
                const double Y=Close?0.:(I-1)*290.;
                Check(B->PlaceSoldier(I,FVector(Close?-3940.:-6310.,Y,16.),true)==ECombatPlacement::Clear,
                    TEXT("contact: west starting positions"));
                Check(B->PlaceSoldier(I+7,FVector(Close?-3100.:-3920.,Y,16.),true)==ECombatPlacement::Clear,
                    TEXT("contact: east starting positions"));
            }
        }
        if(Frame==65)Click(At(Control::Start));
        if(Frame==70)
        {
            Orders.Selected={0};
            if(!Close)Orders.Selected.Append({1,2});
            GiveOrder(Project(FVector(Close?-2630.:-3450.,0.,16.)),ECombatOrder::Move);
            Check(B->View().Units[0].Order.Kind==ECombatOrder::Move,TEXT("contact: move accepted"));
        }
        if(Frame==366 && !Close)
        {
            GiveOrder(Project(FVector(-3800.,0.,16.)),ECombatOrder::Attack);
            Check(B->View().Units[0].Order.Attacking(),TEXT("contact: area accepted"));
        }
        const int32 Count=Close?180:315;
        if(Frame>=72 && Frame<72+2*Count && Frame%2==0 && !FScreenshotRequest::IsScreenshotRequested())
            FScreenshotRequest::RequestScreenshot(Output/FString::Printf(TEXT("%s_%04d.png"),
                Close?TEXT("Close"):TEXT("Team"),(Frame-72)/2),false,false);
        if(Frame>=75+2*Count && !FScreenshotRequest::IsScreenshotRequested())
        {
            UE_LOG(LogCombat,Display,TEXT("Contact clip complete failures=%d"),DeploymentFailures);
            FPlatformMisc::RequestExit(false);
        }
        return;
    }
    // Opt-in capture for inspecting marker animation on the real game clock.
    // Combine -CombatDeploymentCheck with -CombatOrderFilm, fixed 60 Hz.
    if(FParse::Param(FCommandLine::Get(),TEXT("CombatOrderFilm")))
    {
        const bool Orbit=FParse::Param(FCommandLine::Get(),TEXT("CombatOrderOrbit"));
        const FString Output=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Support/Orders/Flow"));
        if(Frame==1)IFileManager::Get().MakeDirectory(*Output,true);
        if(Frame==25)
        {
            Pivot=FVector(-4650,0,0);
            EyeHeight=DesiredHeight=4950.;
            Look=FRotator(-54.,-90.,0.);
            FreeLook(0);
            for(int32 I=0;I<3;++I)
                Check(B->PlaceSoldier(I,FVector(Orbit?-5540.:-6400.,(I-1)*304.,15.),true)==ECombatPlacement::Clear,
                    TEXT("orders: starting positions"));
        }
        if(Frame==65)Click(At(Control::Start));
        if(Frame==70 || Frame==286)
        {
            Orders.Selected={0,1,2};
            const bool Assault=Frame==286;
            const FVector Goal(Assault?-2340.:-3760.,0.,16.);
            GiveOrder(Project(Goal),Assault?ECombatOrder::Attack:ECombatOrder::Move);
            const auto& Order=B->View().Units[0].Order;
            Check(Order.Active() && Order.Attacking()==Assault,TEXT("orders: valid marker"));
            UE_LOG(LogCombat,Display,TEXT("Order clip target %s"),*Project(Order.Anchor).ToString());
        }
        if(Frame>=70 && Orbit)
        {
            // Move the camera around a fixed world anchor. Hold distance constant
            // during the low-angle pass to isolate foreshortening from zoom.
            const double Close=FMath::SmoothStep(88.,154.,double(Frame))-FMath::SmoothStep(223.,284.,double(Frame));
            const double Low=FMath::SmoothStep(147.,208.,double(Frame))-FMath::SmoothStep(223.,284.,double(Frame));
            const double Attack=FMath::SmoothStep(287.,391.,double(Frame));
            Radius=FMath::Lerp(4900.,2260.,Close)-Attack*2030.;
            Look=FRotator(-71.+Low*45.+Attack*28.,-90.+Low*14.-Attack*16.,0.);
            EyeHeight=DesiredHeight=-Look.Vector().Z*Radius;
            Pivot=FVector(-3760.+Attack*1420.,0.,16.)-FRotator(0.,Look.Yaw+90.,0.).Vector()*(.16*Radius);
            UpdateRig();
        }
        if(Frame>=72 && Frame<432 && (Frame%2)==0 && !FScreenshotRequest::IsScreenshotRequested())
            FScreenshotRequest::RequestScreenshot(Output/FString::Printf(TEXT("Flow_%04d.png"),(Frame-72)/2),false,false);
        if(Frame>=435 && !FScreenshotRequest::IsScreenshotRequested())
        {
            UE_LOG(LogCombat,Display,TEXT("Order clip complete failures=%d"),DeploymentFailures);
            FPlatformMisc::RequestExit(false);
        }
        return;
    }
    // Optional demonstration, driven by the same clicks, drags and collision checks.
    if(bFilmDeployment)
    {
        const int32 T=Frame-60;
        if(T<0)return;
        const bool Audio=FParse::Param(FCommandLine::Get(),TEXT("CombatDeploymentSound"));
        const auto Slide=[&](int32 Begin,int32 End,FVector2D Target)
        {
            if(T<Begin || T>End)return;
            if(T==Begin)TestPosition=FVector(TestPointer,0.);
            TestPointer=FMath::Lerp(FVector2D(TestPosition),Target,
                FMath::SmoothStep(0.,1.,double(T-Begin)/(End-Begin)));
        };
        if(T==0)
        {
            IFileManager::Get().MakeDirectory(*(Dir/TEXT("Demo")),true);
            TestPointer=FVector2D(Width*.43,Height*.66);
        }
        Slide(26,68,At(Control::Soldier,3));
        if(T==72)Left(true);
        if(T==77)Left(false);
        if(T==122)Left(true);
        Slide(128,185,Project(FVector(-3240,0,16)));
        if(T==204)Left(false);
        Slide(240,278,FVector2D(Width*.49,Height*.33));
        if(T==283)Key(EKeys::Four,IE_Pressed);
        if(T==290)Key(EKeys::Four,IE_Released);
        Slide(321,365,At(Control::Roster,1));
        if(T==374)Left(true);
        Slide(383,435,Project(FVector(-296,-1800,41)));
        if(T==450)Left(false);
        Slide(470,525,At(Control::Roster,10));
        if(T==532)Left(true);
        Slide(542,595,Project(FVector(902,-1800,41)));
        if(T==613)Left(false);
        Slide(640,686,At(Control::Start));
        if(T==698)Left(true);
        if(T==708)
        {
            Check(B->View().Time==0 && B->IsInside(0,B->View().Units[1].Foot) && B->IsInside(0,B->View().Units[10].Foot)
                && FVector::Dist2D(B->View().Units[3].Foot,FVector(-3240,0,16))<80.,TEXT("film formation"));
            Left(false);
        }
#if WITH_EDITOR
        if(Audio && T==708)
        {
            RecordDir=Dir/TEXT("Demo");
            FrameCount=180;
            RecordOutput(true);
        }
        if(Audio && T==1068)RecordOutput(false);
#endif
        if(T>=708 && T<910)
            DesiredHeight=FMath::Lerp(3110.,1910.,FMath::SmoothStep(0.,1.,(T-708.)/200.));
        if(!Audio && T%2==0 && T<1068)Shot(FString::Printf(TEXT("Demo/Frame_%04d"),T/2));
        if(T>=1068 && !FScreenshotRequest::IsScreenshotRequested())
        {
            UE_LOG(LogCombat,Display,TEXT("Deployment film complete failures=%d"),DeploymentFailures);
            FPlatformMisc::RequestExit(false);
        }
        return;
    }
    const FVector Road(-3240,0,16.5),Hall(-310,-1800,41);
    if(Frame==1)IFileManager::Get().MakeDirectory(*Dir,true);
    if(Frame==25)
    {
        for(const auto& F:B->View().Units)TestFormation.Add(F.Foot);
        Check(B->IsDeploying() && B->View().Time==0 && !B->View().bFinished,TEXT("default entry"));
    }
    if(Frame<30)return;
    if(Frame==34)
    {
        bool Access=true;
        for(const auto& F:B->View().Units)
        {
            for(auto Source:{Control::Roster,Control::Soldier})
            {
                auto Pt=At(Source,F.Id);
                Access &= Pt.X>0 && Pt.Y>0 && View->Pick(Pt)==FDeploymentTarget{Source,F.Id};
            }
        }
        Check(Access,TEXT("all roster slots and world labels clickable"));
        const float Scale=FMath::Min3(Width/1160.f,Height/620.f,FMath::Clamp(FMath::Min(Width/1536.f,Height/864.f),.86f,2.5f));
        Check(!View->Pick(FVector2D(Width*.5,66.*Scale)).IsPanel(),TEXT("top camera row removed"));
        TestPointer=FVector2D(Width*.56,Height*.64);
    }
    if(Frame==65)Shot(TEXT("Overview"));
    if(Frame==66)Click(Project(B->View().Units[7].Foot+FVector(0,0,72)));
    if(Frame==68)
    {
        Check(Deployment.Selected==7,TEXT("direct body selection"));
        Click(At(Control::Soldier,3));
    }
    if(Frame==72)
    {
        Check(Deployment.Selected==3 && B->View().Units[Deployment.Selected].Kit.IsHeavy(),TEXT("blue heavy selection"));
        Shot(TEXT("Heavy"));
    }
    if(Frame==74)BeginDrag(Control::Soldier,3,Project(Road));
    if(Frame==78)
    {
        Check(Deployment.bDragging && Moved(3) && !B->HasCustomDeployment(),TEXT("live preview without commit"));
        Shot(TEXT("Drag"));
    }
    if(Frame==80)Left(false);
    if(Frame==83)
    {
        // World units per pixel change with resolution and zoom. Verify that
        // the committed foot projects back to the exact cursor pixel.
        const auto Placed=Project(B->View().Units[3].Foot);
        Check(B->CanUndoDeployment() && Moved(3) && FMath::Abs(Placed.X-TestPointer.X)<=1.01
            && FMath::Abs(Placed.Y-TestPointer.Y)<=1.01,TEXT("accurate ground position"));
        TestPosition=B->View().Units[3].Foot;
        BeginDrag(Control::Roster,10,Project(TestPosition));
    }
    if(Frame==86)
    {
        Check(Deployment.Placement==ECombatPlacement::Occupied && !Moved(10),TEXT("reject overlap"));
        Shot(TEXT("Blocked"));
        Left(false);
    }
    if(Frame==88)BeginDrag(Control::Roster,10,Project(B->View().Zones[0].Center+FVector(0,0,1030)));
    if(Frame==90)
    {
        Check(Deployment.Placement!=ECombatPlacement::Clear && !Moved(10),TEXT("reject rooftop"));
        Left(false);
        BeginDrag(Control::Roster,10,At(Control::Start));
    }
    if(Frame==92)
    {
        Left(false);
        Check(B->IsDeploying() && !Moved(10),TEXT("drag across start never starts game"));
        BeginDrag(Control::Roster,10,Project(FVector(3500,0,0)));
    }
    if(Frame==94)
    {
        Check(Moved(10),TEXT("red preview"));
        Key(EKeys::RightMouseButton,IE_Pressed);
        Key(EKeys::RightMouseButton,IE_Released);
        Left(false);
        Check(!Moved(10) && !Deployment.bDragging,TEXT("right click rolls back"));
        BeginDrag(Control::Roster,10,Project(FVector(3500,0,0)));
    }
    if(Frame==96)
    {
        FlushPressedKeys();
        Check(!Moved(10) && !Deployment.bDragging,TEXT("focus loss rolls back"));
        Click(At(Control::Restore));
        Check(!B->HasCustomDeployment() && !Moved(3),TEXT("restore defaults"));
    }
    if(Frame==98)
    {
        Click(At(Control::Undo));
        Check(Moved(3) && B->View().Units[3].Foot==TestPosition,TEXT("restore can be undone"));
        Click(At(Control::Undo));
        Check(!Moved(3) && !B->CanUndoDeployment(),TEXT("undo history"));
        FVector Foot;
        Check(B->CheckDeployment(4,FVector(38000,0,0),Foot)!=ECombatPlacement::Clear,TEXT("reject outside route graph"));
        Key(EKeys::Four,IE_Pressed);
    }
    if(Frame==100)Key(EKeys::Four,IE_Released);
    if(Frame==116)BeginDrag(Control::Roster,10,Project(Hall));
    if(Frame==119)
    {
        Check(Moved(10) && B->IsInside(0,B->View().Units[10].Foot),TEXT("deploy into cutaway first floor"));
        Shot(TEXT("HallDrag"));
    }
    if(Frame==120)Left(false);
    if(Frame==124)
    {
        Check(Moved(10) && Deployment.Selected==10 && B->HasCustomDeployment(),TEXT("red heavy deployed"));
        TestPosition=B->View().Units[10].Foot;
        TestPointer=FVector2D(Width*.6,Height*.64);
    }
    if(Frame==139)Shot(TEXT("Interior"));
    if(Frame==140)Click(At(Control::Locate));
    if(Frame==152)
    {
        Check(EyeHeight==1860. && FVector::Dist2D(Pivot,TestPosition)<.01,TEXT("focus selected"));
        Shot(TEXT("Locate"));
    }
    if(Frame==154)Key(EKeys::Three,IE_Pressed);
    if(Frame==156)Key(EKeys::Three,IE_Released);
    if(Frame==168)
    {
        Check(EyeHeight==2410.,TEXT("square focus"));
        BeginDrag(Control::Roster,4,Project(FVector(-310,1780,14)));
        Left(false);
        Check(Moved(4) && B->IsInside(1,B->View().Units[4].Foot),TEXT("quick drag between frames"));
    }
    if(Frame==179)Shot(TEXT("Square"));
    if(Frame==180)Key(EKeys::Zero,IE_Pressed);
    if(Frame==182)Key(EKeys::Zero,IE_Released);
    if(Frame==191)
    {
        B->StepSimulation();
        Check(B->View().Time==0 && B->View().Shots.IsEmpty() && B->View().Projectiles.IsEmpty()
            && !B->View().bFinished && B->View().Winner==INDEX_NONE && !B->View().Units.ContainsByPredicate([](const auto& F)
            {return F.Shots || F.Moving() || F.Health!=100 || F.Suppression || F.Ammo!=F.Kit.Capacity();}),
            TEXT("deployment freezes decisions, ammunition, elimination and clock"));
        TestFormation.Reset();
        for(const auto& F:B->View().Units)TestFormation.Add(F.Foot);
        TestPointer=At(Control::Start);
        Left(true);
    }
    if(Frame==193)
    {
        Left(false);
        Check(!B->IsDeploying() && B->View().Time==0 && B->View().Units[10].Foot==TestPosition,TEXT("start uses formation"));
        Check(B->PlaceSoldier(10,Road,true)!=ECombatPlacement::Clear && B->View().Units[10].Foot==TestPosition,
            TEXT("placement locked in combat"));
    }
    if(Frame==214)
    {
        Check(B->View().Time>0 && !B->IsDeploying() && At(Control::Start).X<0,TEXT("live simulation"));
        Shot(TEXT("Fight"));
    }
    if(Frame==225)Key(EKeys::BackSpace,IE_Pressed);
    if(Frame==226)Key(EKeys::BackSpace,IE_Released);
    if(Frame==233)
    {
        bool Restored=B->IsDeploying() && B->HasCustomDeployment() && B->View().Time==0;
        for(const auto& F:B->View().Units)Restored &= F.Foot==TestFormation[F.Id] && F.Foot==F.PreviousFoot;
        Check(Restored,TEXT("restart reuses confirmed positions"));
        Click(At(Control::Restore));
        Check(!B->HasCustomDeployment(),TEXT("defaults remain available after restart"));
    }
    // Check icon hit areas and capture a three-quarter view of the same deployment.
    if(Frame==239)
    {
        const auto Locate=At(Control::Locate);
        const float Scale=FMath::Min3(Width/1160.f,Height/620.f,FMath::Clamp(FMath::Min(Width/1536.f,Height/864.f),.86f,2.5f));
        TestPointer=Locate+FVector2D(-169,30)*Scale;
        Check(View->Pick(TestPointer).Control==Control::Panel,TEXT("status strip consumes clicks"));
    }
    if(Frame==243)Shot(TEXT("Attribute"));
    if(Frame==245)
    {
        FocusBattle(2);
        bFloorPlan=false;
        Pivot=FVector(240,-1330,0);
        EyeHeight=DesiredHeight=3700.;
        Look=FRotator(-49,-56,0);
        // Put two opposing soldiers into the cutaway for the final presentation frame.
        // Use real inventory cards and the actual player input path.
        TestPointer=FVector2D(-1,-1);
    }
    if(Frame==254)
    {
        // Check the real top-down and oblique rays separately. On this bearing
        // the sill blocks the right door, while the far tile strip is visible.
        BeginDrag(Control::Roster,10,Project(FVector(902,-1800,41)));
        Left(false);
        Check(Deployment.Placement==ECombatPlacement::Blocked && !B->IsInside(0,B->View().Units[10].Foot),
            TEXT("near wall rejects occluded floor"));
        BeginDrag(Control::Roster,1,Project(FVector(-312,-1800,41)));
        Left(false);
        for(double X:{1020.,1130.,780.,630.,470.,910.,1350.,1410.,1540.})
        {
            for(double Y:{-1860.,-1800.,-1760.,-1660.,-1550.,-2160.,-2280.})
            {
                const FVector Target(X,Y,41.);
                FVector Floor;
                if(B->CheckDeployment(10,Target,Floor)!=ECombatPlacement::Clear)continue;
                BeginDrag(Control::Roster,10,Project(Target));
                Left(false);
                if(B->IsInside(0,B->View().Units[10].Foot))break;
            }
            if(B->IsInside(0,B->View().Units[10].Foot))break;
        }
        TestPointer=FVector2D(-1,-1);
        Check(B->IsInside(0,B->View().Units[1].Foot) && B->IsInside(0,B->View().Units[10].Foot),
            TEXT("oblique camera deployment"));
    }
    if(Frame==335)Shot(TEXT("HallView"));
    if(Frame==336)
    {
        Click(At(Control::Restore));
        TestPointer=FVector2D(-1,-1);
        FocusBattle(1);
        Pivot=FVector(330,-50,0);
        EyeHeight=DesiredHeight=5020.;
        Look=FRotator(-46,-56,0);
    }
    if(Frame==425)Shot(TEXT("TownView"));
    if(Frame==426)
    {
        Pivot=FVector(-790,100,0);
        EyeHeight=DesiredHeight=2180.;
        Look=FRotator(-39,-32,0);
    }
    if(Frame==460)Shot(TEXT("StreetView"));
    if(Frame>=464 && !FScreenshotRequest::IsScreenshotRequested())
    {
        UE_LOG(LogCombat,Display,TEXT("Deployment checks complete %dx%d failures=%d"),Width,Height,DeploymentFailures);
        FPlatformMisc::RequestExit(false);
    }
}
#endif
