#include "Snowford/SnowfordMode.h"
#include "Snowford/SnowfordDirectorAdapter.h"

#include "Snowford/SnowfordCamera.h"
#include "Snowford/SnowfordBattle.h"
#include "Combat/CombatDestruction.h"
#include "Snowford/SnowfordHUD.h"
#include "InputKeyEventArgs.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Misc/App.h"
#include "EngineUtils.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/StaticMesh.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/DecalComponent.h"
#include "Materials/MaterialInterface.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigUtilities.h"
#include "UObject/ConstructorHelpers.h"
#include "InputCoreTypes.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#include "UnrealClient.h"
#include "AudioDevice.h"
#include "Engine/GameViewportClient.h"
#include "ImageUtils.h"
#include "Audio.h"
#include "Misc/FileHelper.h"
#endif

namespace
{
    // Metres above the actual soil surface. These don't place camera widgets in the crops.
    struct FFieldView
    {
        double East, South, FocusHeight, Radius, Heading, DownAngle, FOV;
    };
    const FFieldView FieldViews[] = {
        {330.26,203.45,.27,3.65,-104.,10.,47.},
        {305.59,155.19,.39,3.38,-65.,12.,42.},
        {-385.02,423.80,.63,5.72,-123.,12.,47.},
        {319.,218.,.32,29.,-105.,28.,55.},
        {64.85,-397.05,.32,5.21,-81.,10.,49.},
        {-393.38,346.06,.34,8.1,155.,12.,47.},
        {330.26,203.45,.22,7.8,-103.,65.,46.},
        {303.,148.,.44,11.,-26.,25.,42.},
        {-379.,349.,.32,44.,173.,34.,50.},
        {339.30,206.15,.28,2.54,-113.,11.,46.}
    };
}

ASnowfordMode::ASnowfordMode()
{
    PlayerControllerClass = ASnowfordController::StaticClass();
    DefaultPawnClass = nullptr;
    HUDClass=ASnowfordHUD::StaticClass();
}

bool ASnowfordMode::WantsDeployment()
{
    const TCHAR* Args=FCommandLine::Get();
    if(FParse::Param(Args,TEXT("CombatAutoStart")) || FParse::Param(Args,TEXT("CombatCQBProbe")))return false;
#if WITH_EDITOR
    // Existing autonomous test/recording loops advance the clock without a player.
    for(const TCHAR* Param:{TEXT("CombatCheck"),TEXT("CombatCameraCheck"),TEXT("CombatEvacTest"),
        TEXT("CombatSupportTest"),TEXT("CombatPoseTrace")})
        if(FParse::Param(Args,Param))return false;
    FString Value;
    if(FParse::Value(Args,TEXT("CombatRecord="),Value) || FParse::Value(Args,TEXT("CombatListen="),Value)
        || FParse::Value(Args,TEXT("SnowfordShots="),Value))return false;
#endif
    return true;
}

#if WITH_EDITOR
static void RehearseFormation(ACombatBattleSimulation& Battle)
{
    const auto* Map=Battle.SpectatorRoutes();
    const TCHAR* Args=FCommandLine::Get();
    int32 Pattern=0;
    if(!Map || !FApp::IsUnattended() || !FParse::Param(Args,TEXT("CombatAutoStart")) ||
        !FParse::Param(Args,TEXT("SnowfordDirectorTrace")) || !FParse::Value(Args,TEXT("SnowfordStageLayout="),Pattern) ||
        Pattern<1 || Pattern>3)return;
    Battle.BeginDeployment();
    int32 Placed=0;
    for(const auto& Unit:Battle.View().Units)
    {
        const double Side=Unit.Team==0?-1.:1.;
        const int32 Index=Unit.Number;
        const double Row=Index/2;
        const double Wing=Index%2?-1.:1.;
        const FVector Goal=Pattern==1?FVector(Side*(3850.+Row*440.),Wing*625.+Row*165.,0.):
            Pattern==2?FVector(Side*(6200.+Row*390.),Wing*(3100.+Row*490.),0.):
            FVector(Side*(1850.+Row*420.),1880.+Wing*(270.+Row*170.),0.);
        double Best=FMath::Square(2400.);
        int32 Slot=INDEX_NONE;
        for(int32 Node=0;Node<Map->Nodes.Num();++Node)
        {
            const auto& Point=Map->Nodes[Node];
            const double Distance=FVector::DistSquared2D(Point.Foot,Goal);
            if(Distance>=Best || Point.Nearby.IsEmpty() || FMath::Abs(Point.Foot.Z)>190.)continue;
            FVector Verified;
            if(Battle.CheckDeployment(Unit.Id,Point.Foot,Verified)!=ECombatPlacement::Clear)continue;
            Slot=Node;
            Best=Distance;
        }
        if(Slot>=0 && Battle.PlaceSoldier(Unit.Id,Map->Nodes[Slot].Foot,true)==ECombatPlacement::Clear)++Placed;
    }
    Battle.StartEncounter();
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector stage_layout pattern=%d placed=%d total=%d"),Pattern,Placed,Battle.View().Units.Num());
}
#endif

void ASnowfordMode::StartPlay()
{
    Super::StartPlay();
    if(!Battle)
    {
        Battle=GetWorld()->SpawnActor<ASnowfordBattle>();
        if(Battle && Battle->View().Units.IsEmpty())
        {
            Battle->Destroy();
            Battle=nullptr;
            return;
        }
        if(Battle && WantsDeployment())Battle->BeginDeployment();
#if WITH_EDITOR
        else if(Battle)RehearseFormation(*Battle);
#endif
    }
}

ACombatBattleSimulation* ASnowfordController::GetBattle() const
{
    if(auto* Mode=GetWorld()->GetAuthGameMode<ASnowfordMode>())return Mode->Battle;
    return nullptr;
}

ASnowfordController::ASnowfordController()
{
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> GroundRing(
        TEXT("/Game/Combat/UI/M_OrderGround.M_OrderGround"));
    OrderGroundMaterial=GroundRing.Object;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> WallRing(
        TEXT("/Game/Combat/UI/M_OrderWall.M_OrderWall"));
    OrderWallMaterial=WallRing.Object;
    bAutoManageActiveCameraTarget=false;
    bShowMouseCursor=true;
}

void ASnowfordController::ApplyFrameLimit()
{
    // This override belongs to this launch only. Leave fixed-time captures alone.
    if(!GEngine || GetWorld()->WorldType!=EWorldType::Game || FApp::IsBenchmarking() ||
        FApp::UseFixedTimeStep())return;
    FString Value;
    if(!FParse::Value(FCommandLine::Get(),TEXT("-SnowfordMaxFPS="),Value))return;
    const float Limit=FCString::Atof(*Value);
    if(!Value.IsNumeric() || !FMath::IsFinite(Limit) || (Limit!=0.f && Limit<1.f))
    {
        UE_LOG(LogTemp,Warning,TEXT("Snowford: invalid FPS limit '%s', use 0 or a number >= 1."),*Value);
        return;
    }
    PriorMaxFPS=GEngine->GetMaxFPS();
    GEngine->SetMaxFPS(Limit);
    UE_LOG(LogTemp,Display,TEXT("Snowford MaxFPS=%g source=command"),GEngine->GetMaxFPS());
}

FBattleDirectorDebug ASnowfordController::ReadDirectorPage(int32 Page) const
{
    auto Out=Director.DescribeShot();
    Out.Page=Page;
    if(!bDirectorEnabled)Out.Move=TEXT("自动导演已关闭");
    if(const auto* Battle=GetBattle())
    {
        Out.BattleTime=Battle->View().Time;
        const auto Label=[Battle](int32 Id,const TCHAR* RoleLabel)
        {
            if(!Battle->View().Units.IsValidIndex(Id))return FString();
            const auto& Unit=Battle->View().Units[Id];
            return FString::Printf(TEXT("%s  %s%d号 · %s  ID%d"),RoleLabel,
                Unit.Team?TEXT("红"):TEXT("蓝"),Unit.Number+1,Unit.Label(),Id);
        };
        Out.PrimaryLabel=Label(Out.Primary,Out.PrimaryRole);
        Out.SecondaryLabel=Label(Out.Secondary,Out.SecondaryRole);
        if(bDirectorEnabled)
            Out.Details=Director.DescribePage(Page);
    }
    return Out;
}

bool ASnowfordController::GetDirectorDebug(FBattleDirectorDebug& Out) const
{
    if(!bDirectorDebug)return false;
    const bool bFrozen=Director.IsActive() && FrozenDirectorPages.IsValidIndex(DirectorPage);
    Out=bFrozen?FrozenDirectorPages[DirectorPage]:ReadDirectorPage(DirectorPage);
    Out.CurrentFPS=CurrentFPS;
    Out.bFrozen=bFrozen;
    Out.bCompact=bDirectorCompact;
    Out.bRight=bDirectorRight;
    Out.Scroll=DirectorScroll;
    return true;
}

void ASnowfordController::SnowfordFast(int32 Mode)
{
    if (Mode<0 || Mode>3 || Mode==FastRenderMode) return;
    if (Mode && (!IsLocalController() || !FApp::CanEverRender())) return;

    // CVars are process-wide. Remove only this controller's overrides, even in PIE.
    const FName Tag(TEXT("HOMG2.SnowfordFast"),GetUniqueID()+1);
    if (FastRenderMode) IConsoleManager::Get().UnsetAllConsoleVariablesWithTag(Tag,ECVF_SetByTemp);
    FastRenderMode=Mode;
    if(auto* Encounter=Cast<ASnowfordBattle>(GetBattle()))Encounter->EnableRoomLighting(UsesRoomLighting());
    if (!Mode) return;

    const TCHAR* Lighting=Mode==1 ? TEXT("SnowfordFast.Lumen") : TEXT("SnowfordFast.Direct");
    UE::ConfigUtilities::ApplyCVarSettingsFromIni(TEXT("SnowfordFast"),*GScalabilityIni,ECVF_SetByTemp,false,Tag);
    UE::ConfigUtilities::ApplyCVarSettingsFromIni(Lighting,*GScalabilityIni,ECVF_SetByTemp,false,Tag);
}

void ASnowfordController::BeginPlay()
{
    Super::BeginPlay();
    if(!IsLocalController())return;
    Director.Reset(GetWorld()?GetWorld()->GetTimeSeconds():0.);
    bDirectorEnabled=!FParse::Param(FCommandLine::Get(),TEXT("NoSnowfordDirector"));
    bDirectorDebug=FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorDebug"));
    int32 RequestedPage=1;
    if(bDirectorDebug && FParse::Value(FCommandLine::Get(),TEXT("SnowfordDirectorPage="),RequestedPage))
        DirectorPage=FMath::Clamp(RequestedPage,1,FBattleDirectorDebug::PageCount)-1;
    ApplyFrameLimit();
    int32 StartupMode=0;
    if(FParse::Value(FCommandLine::Get(),TEXT("SnowfordFast="),StartupMode))SnowfordFast(StartupMode);
    else if(FParse::Param(FCommandLine::Get(),TEXT("SnowfordFast")))SnowfordFast(1);
    else SnowfordFast(3);
#if WITH_EDITOR
    // Order decals are spawned only on demand, so the editor's initial
    // primitive scan misses them. Warm just these two during deployment.
    if(FApp::CanEverRender())
        for(auto* Marker:{OrderGroundMaterial.Get(),OrderWallMaterial.Get()})
            if(Marker && !Marker->IsComplete())Marker->CacheShaders(EMaterialShaderPrecompileMode::Background);
#endif
    for (TActorIterator<ACameraActor> It(GetWorld()); It; ++It)
        if(It->ActorHasTag(TEXT("SnowfordView"))&&It->Tags.Num()>=4)
            Locations.Add(FCString::Atoi(*It->Tags[1].ToString()), *It);
    for (TActorIterator<AActor> It(GetWorld());It;++It)
    {
        if(!It->ActorHasTag(TEXT("SF_Ground")))GroundQuery.AddIgnoredActor(*It);
        auto* Grove=Cast<UInstancedStaticMeshComponent>(It->GetRootComponent());
        if (Grove&&Grove->GetStaticMesh()&&Grove->GetCollisionEnabled()==ECollisionEnabled::NoCollision)
        {
            const FString Name=Grove->GetStaticMesh()->GetName();
            if (Name.StartsWith(TEXT("SM_Birch"))||Name.StartsWith(TEXT("SM_Spruce")))
            {
                for(int I=0;I<Grove->GetInstanceCount();++I)
                {
                    FTransform Tr;
                    if(Grove->GetInstanceTransform(I,Tr,true))Canopies.Add({Grove,Tr,I,false});
                }
            }
        }
        if(It->ActorHasTag(TEXT("SF_Roof"))||It->ActorHasTag(TEXT("SF_Upper"))||It->ActorHasTag(TEXT("SF_Third")))
        {
            Shells.Add(*It);
            if(FVector::DistSquared2D(It->GetActorLocation(),FVector(300.,-1800.,0.))<100.*100.)
                HallShells.Add(*It);
        }
    }
    Rig=GetWorld()->SpawnActor<ACameraActor>();
    Rig->GetCameraComponent()->bConstrainAspectRatio=false;
    Rig->GetCameraComponent()->SetFieldOfView(62.f);
    SetViewTarget(Rig);
#if !UE_BUILD_SHIPPING
    bFilmDeployment=FParse::Param(FCommandLine::Get(),TEXT("CombatDeploymentFilm"));
    bDeploymentTest=bFilmDeployment || FParse::Param(FCommandLine::Get(),TEXT("CombatDeploymentCheck"));
    if(bDeploymentTest)bShowMouseCursor=false;
#endif
    FocusBattle(0);
    SetInputMode(FInputModeGameAndUI().SetLockMouseToViewportBehavior(EMouseLockMode::LockOnCapture)
        .SetHideCursorDuringCapture(true));
#if WITH_EDITOR
    FParse::Value(FCommandLine::Get(),TEXT("SnowfordShots="),ShotList);
    FParse::Value(FCommandLine::Get(),TEXT("SnowfordWarmup="),Warmup);
    FParse::Value(FCommandLine::Get(),TEXT("SnowfordFrames="),TourLength);
    Warmup=FMath::Clamp(Warmup,10,2000);
    TourLength=FMath::Clamp(TourLength,0,600);
    if (!ShotList.IsEmpty() && TourLength>0)
        IFileManager::Get().MakeDirectory(*(FPaths::ProjectSavedDir()/TEXT("Snowford/Tour")),true);
    bAudit=FParse::Param(FCommandLine::Get(),TEXT("CombatCheck"));
    bRecord=FParse::Value(FCommandLine::Get(),TEXT("CombatRecord="),RecordDir);
    FParse::Value(FCommandLine::Get(),TEXT("CombatAt="),AuditAt);
    int32 BeginMs=0;
    if (FParse::Value(FCommandLine::Get(),TEXT("CombatAtMs="),BeginMs))AuditAt=BeginMs*.001f;
    bListen=FParse::Value(FCommandLine::Get(),TEXT("CombatListen="),ListenFromMs);
    FParse::Value(FCommandLine::Get(),TEXT("CombatRounds="),CheckRounds);
    FParse::Value(FCommandLine::Get(),TEXT("CombatScene="),SceneIndex);
    FParse::Value(FCommandLine::Get(),TEXT("CombatFrames="),FrameCount);
    bTestCamera=FParse::Param(FCommandLine::Get(),TEXT("CombatCameraCheck"));
    bSeries=FParse::Param(FCommandLine::Get(),TEXT("CombatSeries"));
    // Real-time acceptance uses the normal controller, without AuditTick,
    // a fixed simulation rate or any persistent settings.
    float RequestedSeconds=0.f;
    if(GetWorld()->WorldType==EWorldType::Game && !bRecord && !bAudit &&
       FParse::Value(FCommandLine::Get(),TEXT("SnowfordDirectorAudit="),RequestedSeconds) &&
       RequestedSeconds>0.f && FMath::IsFinite(RequestedSeconds))
    {
        DirectorAuditSeconds=FMath::Clamp(RequestedSeconds,5.f,600.f);
        // A take follows the actual device clock, including rendering stalls.
        // Never label a benchmark or separately recorded run as synchronous.
        if(FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorTake")))
        {
            FString Windows;
            bDirectorTake=GetWorld()->GetAudioDeviceRaw() && !FApp::IsBenchmarking() &&
                !FApp::UseFixedTimeStep() && !FParse::Param(FCommandLine::Get(),TEXT("DeterministicAudio")) &&
                !FParse::Value(FCommandLine::Get(),TEXT("SnowfordMotionWindows="),Windows) &&
                !UGameViewportClient::OnScreenshotCaptured().IsBound();
            if(!bDirectorTake)
                UE_LOG(LogTemp,Error,TEXT("Snowford director take requires real-time audio and exclusive viewport capture"));
        }
        bDirectorAudio=bDirectorTake || FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorAudio"));
        if(bDirectorAudio)
        {
            RecordDir=FPaths::ProjectSavedDir()/TEXT("Snowford/DirectorAudio")/
                FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"));
            IFileManager::Get().MakeDirectory(*RecordDir,true);
            FrameCount=FMath::CeilToInt(DirectorAuditSeconds*30.f);
        }
    }
    if(!ShotList.IsEmpty()||bRecord||bAudit)bShowMouseCursor=false;
    if (bRecord) IFileManager::Get().MakeDirectory(*RecordDir,true);
	MotionCapture.Start(GetWorld());
#endif
}

void ASnowfordController::EndPlay(const EEndPlayReason::Type Reason)
{
#if WITH_EDITOR
	MotionCapture.Stop(true);
    if(TakeHandle.IsValid())UGameViewportClient::OnScreenshotCaptured().Remove(TakeHandle);
#endif
    if(GEngine && PriorMaxFPS.IsSet())GEngine->SetMaxFPS(PriorMaxFPS.GetValue());
    SnowfordFast(0);
    for(UDecalComponent* Decal:OrderDecals)
        if(IsValid(Decal))Decal->DestroyComponent();
    OrderDecals.Reset();
    if (bAnyClipped)ClearSightline(true);
    Super::EndPlay(Reason);
}

void ASnowfordController::ClearSightline(bool Restore)
{
    Restore=Restore||EyeHeight>3200.;
    if (Restore&&!bAnyClipped)return;
    bAnyClipped=false;
    const FVector Eye=Restore?FVector::ZeroVector:Rig->GetActorLocation();
    const FVector Target=Pivot+FVector(0,0,118);
    FVector Points[2];
    const int32 Lines=Restore?0:Director.Sightlines(Points);
    TSet<UInstancedStaticMeshComponent*> Changed;
    auto* Encounter=GetBattle();
    auto* Structures=Encounter?Encounter->Structures():nullptr;
    for (auto& Tree:Canopies)
    {
        const FVector Root=Tree.Original.GetLocation();
        if(!Tree.Hidden && (Restore || FVector::DistSquared2D(Pivot,Root)>FMath::Square(5000.)))continue;
        if(Structures && Structures->IsFelled(Tree.Component.Get(),Tree.Index))
        {
            Tree.Hidden=false;
            continue;
        }
        bool Hide=false;
        if(!Restore && FVector::DistSquared2D(Pivot,Root)<4200.*4200.)
        {
            const double Scale=Tree.Original.GetScale3D().Z;
            const double Padding=Tree.Hidden?108.:0.;
            // Select individual visual-only trees intersecting the central viewing ray.
            const FVector Crown=Root+FVector(0,0,810.*Scale);
            const double RadiusXY=508.*Scale+Padding;
            Hide=FMath::PointDistToSegmentSquared(Crown,Eye,Target)<RadiusXY*RadiusXY
                || FMath::PointDistToSegmentSquared(Root+FVector(0,0,465.*Scale),Eye,Target)<FMath::Square(342.*Scale+Padding);
            for(int32 I=0;I<Lines && !Hide;++I)
                Hide=FMath::PointDistToSegmentSquared(Crown,Eye,Points[I])<FMath::Square(RadiusXY)
                    || FMath::PointDistToSegmentSquared(Root+FVector(0,0,465.*Scale),Eye,Points[I])<FMath::Square(342.*Scale+Padding);
        }
        bAnyClipped|=Hide;
        if(Tree.Hidden==Hide)continue;
        if(auto* Grove=Tree.Component.Get())
        {
            if(Structures)Structures->ShowStem(Grove,Tree.Index,Hide);
            FTransform Tr=Tree.Original;
            if(Hide)Tr.AddToTranslation(FVector(0,0,-6000));
            Grove->UpdateInstanceTransform(Tree.Index,Tr,true,false,true);
            Changed.Add(Grove);
            Tree.Hidden=Hide;
        }
    }
    for(auto* Grove:Changed)Grove->MarkRenderStateDirty();
}

void ASnowfordController::RefreshHall(bool bOpen)
{
    if(bHallOpen==bOpen)return;
    bHallOpen=bOpen;
    for(auto& Weak:HallShells)
        if(AActor* A=Weak.Get())
            A->SetActorHiddenInGame(bOpen);
}
void ASnowfordController::FocusBattle(int Index)
{
    ManualRadiusScale=1.;
    bPreserveDirectorGround=false;
    bFloorPlan=Index==2 && GetBattle() && GetBattle()->IsDeploying();
    Look=FRotator(bFloorPlan?-72.:-57.,-90,0);
    ShowStorey(0); bHallOpen=false;
    Rig->GetCameraComponent()->SetFieldOfView(62.f);
    Pivot=FVector(0,310,0);
    EyeHeight=26500.;
    if(Index==0 && ASnowfordMode::WantsDeployment())
    {
        // Centre the two spawn groups between the roster and the soldier card.
        Look.Pitch=-60.;
        Pivot.Y=1120.;
        int32 Width,Height;
        GetViewportSize(Width,Height);
        if(Height>0)EyeHeight*=FMath::Max(1.,Width/(2.15*Height));
    }
    if(Index==1){EyeHeight=7800.;Pivot=FVector(165,76,0);}
    if(Index==2){EyeHeight=3110.;Pivot=FVector(300,-1720,0);ShowStorey(1);}
    if(Index==3){EyeHeight=2410.;Pivot=FVector(160,1849,0);}
    DesiredHeight=EyeHeight;
    LocalPanVelocity=FVector2D::ZeroVector;
    FreeLook(0.f);
    if(PlayerCameraManager)PlayerCameraManager->SetGameCameraCutThisFrame();
}

bool ASnowfordController::InputKey(const FInputKeyEventArgs& P)
{
    if(bDirectorDebug && (P.Key==EKeys::PageUp || P.Key==EKeys::PageDown ||
        P.Key==EKeys::Left || P.Key==EKeys::Right ||
        P.Key==EKeys::Up || P.Key==EKeys::Down || P.Key==EKeys::Insert || P.Key==EKeys::End))
    {
        const int32 Pages=FBattleDirectorDebug::PageCount;
        if(P.Event==IE_Pressed && (P.Key==EKeys::PageUp || P.Key==EKeys::PageDown))
        {
            DirectorPage=(DirectorPage+Pages+(P.Key==EKeys::PageUp?-1:1))%Pages;
            DirectorScroll=0;
            bDirectorCompact=false;
        }
        if(P.Event==IE_Pressed && P.Key==EKeys::End)bDirectorCompact=!bDirectorCompact;
        if(P.Event==IE_Pressed && (P.Key==EKeys::Left || P.Key==EKeys::Right))
            bDirectorRight=P.Key==EKeys::Right;
        if(P.Event==IE_Pressed && P.Key==EKeys::Insert && Director.IsActive())
        {
            if(FrozenDirectorPages.IsEmpty())
                for(int32 Page=0;Page<Pages;++Page)FrozenDirectorPages.Add(ReadDirectorPage(Page));
            else FrozenDirectorPages.Reset();
        }
        if((P.Event==IE_Pressed || P.Event==IE_Repeat) && (P.Key==EKeys::Up || P.Key==EKeys::Down))
        {
            DirectorScroll=FMath::Clamp(DirectorScroll+(P.Key==EKeys::Up?-3:3),0,DirectorMaxScroll);
        }
        return true;
    }
    const bool bMouseAxis=P.Key==EKeys::MouseX || P.Key==EKeys::MouseY;
    const bool bMouseOrbit=bMouseAxis && bOrbit && P.Event==IE_Axis &&
        FMath::Abs(P.AmountDepressed)>.01f;
    const bool bMouseZoom=P.Key==EKeys::MouseWheelAxis && P.Event==IE_Axis &&
        FMath::Abs(P.AmountDepressed)>.01f;
    const bool bIntentionalClick=(P.Key==EKeys::LeftMouseButton ||
        P.Key==EKeys::RightMouseButton) &&
        (P.Event==IE_Pressed || P.Event==IE_DoubleClick);
    // Mouse movement exists even when the player is only moving the cursor or
    // another window is being dismissed. Only an orbit delta or a real camera
    // or command gesture may interrupt the shared cinematic camera.
    if(bMouseOrbit || bMouseZoom || bIntentionalClick)
        Director.MarkPlayerActivity(GetWorld()?GetWorld()->GetTimeSeconds():0.);
    const bool Handled=Super::InputKey(P);
    if((P.Key==EKeys::LeftMouseButton || P.Key==EKeys::RightMouseButton) && HandleDeploymentInput(P))return true;
    if(HandleOrderInput(P))return true;
    if(P.Key==EKeys::RightMouseButton)
    {
        bOrbit=P.Event!=IE_Released;
        return true;
    }
    if(P.Key==EKeys::MouseX && bOrbit)
    {
        PendingTurn+=P.AmountDepressed;
        return true;
    }
    if(P.Key==EKeys::MouseY && bOrbit)
    {
        PendingTilt+=P.AmountDepressed;
        return true;
    }
    if(P.Key==EKeys::MouseWheelAxis)
    {
        DesiredHeight=SnowfordCamera::Zoom(DesiredHeight,P.AmountDepressed);
        return true;
    }
    return Handled;
}

void ASnowfordController::FlushPressedKeys()
{
    Super::FlushPressedKeys();
    // Unreal calls this when focus changes and when a modal window consumes
    // input. Losing focus is not a camera command and must not stop the
    // director's film. The held camera state is still cleared below.
    Orders.bShiftLeft=Orders.bShiftRight=false;
    CancelOrderGesture();
    CancelDeploymentInput();
    bOrbit=false;
    PendingTurn=PendingTilt=0.;
    LocalPanVelocity=FVector2D::ZeroVector;
}

void ASnowfordController::FreeLook(float Dt)
{
    if(!Rig)return;
    const float Step=FMath::Min(Dt,.08f);
    if(Dt>0)
    {
        Look.Yaw=SnowfordCamera::WrappedYaw(Look.Yaw,PendingTurn);
        Look.Pitch=SnowfordCamera::MousePitch(Look.Pitch,PendingTilt);
        PendingTurn=PendingTilt=0.;
        EyeHeight=FMath::FInterpTo(EyeHeight,DesiredHeight,Step,12.);
        const FVector2D Input(double(IsInputKeyDown(EKeys::W))-double(IsInputKeyDown(EKeys::S)),
            double(IsInputKeyDown(EKeys::D))-double(IsInputKeyDown(EKeys::A)));
        const double Speed=SnowfordCamera::PanRate(EyeHeight)*(IsInputKeyDown(EKeys::LeftShift)?2.:1.);
        // Smooth in camera space so holding W through a turn follows the new heading immediately.
        LocalPanVelocity=FMath::Vector2DInterpTo(LocalPanVelocity,Input.GetSafeNormal()*Speed,Step,13.);
        const FVector Heading=FRotator(0.,Look.Yaw,0.).Vector();
        const FVector Right(-Heading.Y,Heading.X,0.);
        // Beyond vertical the forward projection reverses. At the pole, use yaw as a stable fallback.
        const FVector Projected=Look.Vector().GetSafeNormal2D();
        const FVector Forward=Projected.IsNearlyZero()?Heading:Projected;
        Pivot+=(Forward*LocalPanVelocity.X+Right*LocalPanVelocity.Y)*Step;
        if(!LocalPanVelocity.IsNearlyZero())bPreserveDirectorGround=false;
        Pivot.X=FMath::Clamp(Pivot.X,-99900.,99900.);
        Pivot.Y=FMath::Clamp(Pivot.Y,-99900.,99900.);
    }
    FHitResult Hit;
    if(!bPreserveDirectorGround &&
        GetWorld()->LineTraceSingleByChannel(Hit,Pivot+FVector(0,0,16000),Pivot-FVector(0,0,16000),ECC_Visibility,GroundQuery))
    {
        const double Level=Hit.ImpactPoint.Z+double(FMath::Max(0,Storey-1))*327.;
        Pivot.Z=Dt>0?FMath::FInterpTo(Pivot.Z,Level,Step,9.):Level;
    }
    Look.Roll=0;
    // Zoom retains its calibrated elevation curve. Camera pitch can now move
    // through the horizon without changing the camera's physical height.
    const double BasePitch=bFloorPlan?-72.:SnowfordCamera::Tilt(EyeHeight)-90.;
    Radius=EyeHeight*ManualRadiusScale/FMath::Max(.01,-FRotator(BasePitch,0.,0.).Vector().Z);
    if(!Storey)
        if(const auto* Encounter=GetBattle())
            RefreshHall(Encounter->HasIndoorPresence() || (EyeHeight<3800. && FVector::Dist2D(Pivot,Encounter->View().Zones[0].Center)<1750.));
    UpdateRig();
    ClearSightline();
}

void ASnowfordController::PlayerTick(float DeltaSeconds)
{
    Super::PlayerTick(DeltaSeconds);
#if WITH_EDITOR
	MotionCapture.Tick();
#endif
    if(DeltaSeconds>UE_SMALL_NUMBER)
    {
        FPSWindowSeconds+=DeltaSeconds;
        ++FPSWindowFrames;
        if(FPSWindowSeconds>=.5)
        {
            CurrentFPS=float(FPSWindowFrames/FPSWindowSeconds);
            FPSWindowSeconds=0.;
            FPSWindowFrames=0;
        }
    }
    if(!Rig)return;
#if WITH_EDITOR
    if(bTestCamera) CheckCamera();
    if(!ShotList.IsEmpty()){CaptureTick();return;}
    if (bAudit||bRecord) { AuditTick(DeltaSeconds);return; }
#endif
    const double DirectorNow=GetWorld()?GetWorld()->GetTimeSeconds():0.;
    const bool bCameraShortcut=WasInputKeyJustPressed(EKeys::Home)||WasInputKeyJustPressed(EKeys::Zero)||
        WasInputKeyJustPressed(EKeys::One)||WasInputKeyJustPressed(EKeys::Two)||WasInputKeyJustPressed(EKeys::Three)||
        WasInputKeyJustPressed(EKeys::Four)||WasInputKeyJustPressed(EKeys::Five)||WasInputKeyJustPressed(EKeys::Six)||
        WasInputKeyJustPressed(EKeys::Seven)||WasInputKeyJustPressed(EKeys::Eight)||WasInputKeyJustPressed(EKeys::Nine)||
        WasInputKeyJustPressed(EKeys::F)||WasInputKeyJustPressed(EKeys::G)||WasInputKeyJustPressed(EKeys::H)||
        WasInputKeyJustPressed(EKeys::J)||WasInputKeyJustPressed(EKeys::R)||WasInputKeyJustPressed(EKeys::BackSpace);
    if(bCameraShortcut)Director.MarkPlayerActivity(DirectorNow);
    if(WasInputKeyJustPressed(EKeys::Home)||WasInputKeyJustPressed(EKeys::Zero))FocusBattle(0);
    if(WasInputKeyJustPressed(EKeys::One))FocusBattle(1);
    if(WasInputKeyJustPressed(EKeys::Four))FocusBattle(2);
    if(WasInputKeyJustPressed(EKeys::Three))FocusBattle(3);
    const FKey Keys[] = { EKeys::Two,EKeys::Five,EKeys::Six,EKeys::Seven,EKeys::Eight,EKeys::Nine,
        EKeys::F,EKeys::G,EKeys::H,EKeys::J };
    const int Slots[] = {2,5,6,7,8,9,10,11,12,13};
    for(int I=0;I<10;++I)if(WasInputKeyJustPressed(Keys[I]))
    {
        MoveTo(Slots[I]);
        ManualRadiusScale=1.;
        bPreserveDirectorGround=false;
        EyeHeight=DesiredHeight=FMath::Clamp(-Look.Vector().Z*Radius,SnowfordCamera::Minimum,SnowfordCamera::Maximum);
        Rig->GetCameraComponent()->SetFieldOfView(62.f);
        LocalPanVelocity=FVector2D::ZeroVector;
    }
    if(WasInputKeyJustPressed(EKeys::R)){ShowStorey((Storey+1)%4);bHallOpen=false;bPreserveDirectorGround=false;}
    if(WasInputKeyJustPressed(EKeys::Tab)) bDrawStatus=!bDrawStatus;
    if(WasInputKeyJustPressed(EKeys::BackSpace))
    {
        if(auto* B=GetBattle())
        {
            CancelOrderGesture();
            Orders={};
            CancelDeploymentInput();
            Deployment={};
            B->ResetEncounter();
            Director.Reset(DirectorNow);
            FrozenDirectorPages.Reset();
            DirectorScroll=0;
            if(ASnowfordMode::WantsDeployment())B->BeginDeployment();
            FocusBattle(0);
        }
    }
    const bool bPanHeld=IsInputKeyDown(EKeys::W) || IsInputKeyDown(EKeys::A) ||
        IsInputKeyDown(EKeys::S) || IsInputKeyDown(EKeys::D);
    const bool bManualHeld=bOrbit || bPanHeld || Orders.bLeft || Orders.bRight ||
        Orders.Tool!=EDeploymentControl::None;
    if(bManualHeld)Director.MarkPlayerActivity(DirectorNow);
#if WITH_EDITOR
    const double TickStart=DirectorAuditSeconds>0.f?FPlatformTime::Seconds():0.;
#endif
    FSnowfordCameraHost CameraHost(*this);
    TOptional<FSnowfordObservation> Observation;
    if(const auto* Simulation=GetBattle())Observation.Emplace(*Simulation);
    const bool bDirectorTicked=Director.Tick(CameraHost,Observation?&Observation.GetValue():nullptr,DeltaSeconds,DirectorNow,
        bDirectorEnabled && !bManualHeld,IsInputKeyDown(EKeys::SpaceBar));
    if(bDirectorDebug && !bDirectorTicked)
    {
        FrozenDirectorPages.Reset();
        DirectorScroll=0;
    }
#if WITH_EDITOR
    if(DirectorAuditSeconds>0.f && DirectorAuditElapsed>=3.f)
    {
        // Wall time inside Tick, including any optional traces. dt is the
        // engine's preceding frame interval, not GPU time or present rate.
        const double TickMS=1000.*(FPlatformTime::Seconds()-TickStart);
        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector timings t=%.4f enabled=%d active=%d dt=%.6f tickms=%.4f"),
            DirectorAuditElapsed,int32(bDirectorEnabled),int32(bDirectorTicked),DeltaSeconds,TickMS);
    }
#endif
    if(!bDirectorTicked)FreeLook(DeltaSeconds);
#if WITH_EDITOR
    if(DirectorAuditSeconds>0.f)
    {
        if(bDirectorAudio && bDirectorTicked && AudioStart<0.f)
        {
            AudioStart=DirectorAuditElapsed;
            TakeStart=FPlatformTime::Seconds();
            RecordOutput(true);
            UE_LOG(LogTemp,Display,TEXT("Snowford director audio start=%.4f directory=%s"),
                AudioStart,*FPaths::ConvertRelativePathToFull(RecordDir));
        }
        DirectorAuditElapsed+=DeltaSeconds;
        if(DirectorAuditElapsed>=DirectorAuditSeconds)
        {
            if(bDirectorTake && AudioStart>=0.f)
            {
                UE_LOG(LogTemp,Display,TEXT("SnowfordDirector live_end wall=%.6f frames=%d"),
                    FPlatformTime::Seconds()-TakeStart,TakeFrames);
            }
            if(bDirectorAudio && AudioStart>=0.f)RecordOutput(false);
            UE_LOG(LogTemp,Display,TEXT("Snowford director audit seconds=%.3f active=%d"),
                DirectorAuditElapsed,int32(bDirectorTicked));
            DirectorAuditSeconds=0.f;
            FPlatformMisc::RequestExit(false);
        }
        else if(bDirectorTake && AudioStart>=0.f && !FScreenshotRequest::IsScreenshotRequested() &&
            !TakeHandle.IsValid())
        {
            TakeStamp=FPlatformTime::Seconds()-TakeStart;
            TakeBattleTime=GetBattle()?GetBattle()->View().Time:0.f;
            TakeHandle=UGameViewportClient::OnScreenshotCaptured().AddUObject(
                this,&ASnowfordController::WriteTakeFrame);
            FScreenshotRequest::RequestScreenshot(false,true);
        }
    }
#endif
#if !UE_BUILD_SHIPPING
    if(bDeploymentTest)CheckDeploymentInput();
#endif
    if(auto* B=GetBattle(); B && B->IsDeploying())TickDeployment(DeltaSeconds);
    else TickOrders(DeltaSeconds);
}

#if WITH_EDITOR
// Each timestamp belongs to the actual submitted view, not the time a
// JPEG finished writing. A slow frame stays on screen for its real duration.
void ASnowfordController::WriteTakeFrame(int32 Width,int32 Height,const TArray<FColor>& Pixels)
{
    UGameViewportClient::OnScreenshotCaptured().Remove(TakeHandle);
    TakeHandle.Reset();
    TArray64<uint8> Data;
    const FString File=RecordDir/FString::Printf(TEXT("take_%06d.jpg"),TakeFrames);
    if(Width<=0 || Height<=0 || Pixels.Num()!=int64(Width)*Height ||
       !FImageUtils::CompressImage(Data,TEXT("jpg"),FImageView(Pixels.GetData(),Width,Height),93) ||
       !FFileHelper::SaveArrayToFile(Data,*File))
    {
        UE_LOG(LogTemp,Error,TEXT("Snowford director take could not save %s"),*File);
        bDirectorTake=false;
        return;
    }
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector live_frame t=%.4f wall=%.6f frame=%d"),
        TakeBattleTime,TakeStamp,TakeFrames);
    ++TakeFrames;
}

// Only used by opt-in editor captures. WAVs come from the UE master submix.
void ASnowfordController::RecordOutput(bool Start)
{
    FAudioDevice* Device=GetWorld()->GetAudioDeviceRaw();
    if(!Device)
    {
        UE_LOG(LogTemp,Error,TEXT("CombatAudio: no mixer device"));
        return;
    }
    if(Start)
    {
        Device->StartRecording(nullptr,FrameCount/30.f+1.f);
        return;
    }
    float Channels=0,Rate=0;
    const auto& Samples=Device->StopRecording(nullptr,Channels,Rate);
    TArray<int16> PCM;
    PCM.Reserve(Samples.Num());
    float Peak=0.f;
    for(float Sample:Samples)
    {
        Peak=FMath::Max(Peak,FMath::Abs(Sample));
        PCM.Add(int16(FMath::RoundToInt(FMath::Clamp(Sample,-1.f,1.f)*32767.f)));
    }
    if(!PCM.IsEmpty() && Channels>0 && Rate>0)
    {
        TArray<uint8> Wav;
        SerializeWaveFile(Wav,reinterpret_cast<const uint8*>(PCM.GetData()),PCM.Num()*sizeof(int16),
                          int32(Channels),int32(Rate));
        FFileHelper::SaveArrayToFile(Wav,*(RecordDir/TEXT("Master.wav")));
    }
    UE_LOG(LogTemp,Display,TEXT("CombatAudio %d samples @%.0f x %.0f peak %.5f"),Samples.Num(),Rate,Channels,Peak);
}

void ASnowfordController::AuditTick(float Dt)
{
    ACombatBattleSimulation* B=GetBattle();
    if(!B||B->View().Units.IsEmpty())return;
    if(bRecord && FParse::Param(FCommandLine::Get(),TEXT("CombatMixCheck")))
    {
        CheckCombatMix(*B);
        return;
    }
    if(bAudit)
    {
        static const bool LivePhysics=FParse::Param(FCommandLine::Get(),TEXT("CombatPhysics"));
        B->SetFastForward(!LivePhysics);
        if(!LivePhysics)
            for(int J=0;J<20*ACombatBattleSimulation::ClockHz&&!B->View().bFinished;++J)B->StepSimulation();
        // Optional watchdog for offline diagnostics only. An unfinished
        // sample has no winner and never affects the playable rules.
        float CheckLimit=0.f;
        FParse::Value(FCommandLine::Get(),TEXT("CombatAuditLimit="),CheckLimit);
        const bool Incomplete=!B->View().bFinished && CheckLimit>0.f && B->View().Time>=CheckLimit;
        if(Incomplete)
            UE_LOG(LogCombat,Display,TEXT("incomplete %.2f remaining %d %d"),B->View().Time,B->CountActive(0),B->CountActive(1));
        if(B->View().bFinished || Incomplete)
        {
            if (--CheckRounds>0) B->ResetEncounter();
            else FPlatformMisc::RequestExit(false);
        }
        return;
    }
    if(RecordIndex==0)
    {
        if(FAssetCompilingManager::Get().GetNumRemainingAssets()!=0)return;
        B->SetFastForward(true);
        while (B->View().Time<AuditAt&&!B->View().bFinished) B->StepSimulation();
        B->SetFastForward(false);
        FocusBattle(SceneIndex<=3?SceneIndex:1);
        if(SceneIndex==4){EyeHeight=DesiredHeight=4550.;Pivot=FVector(0,-200,0);}
        if(SceneIndex==5){EyeHeight=DesiredHeight=1670.;Pivot=FVector(330,-1120,0);}
        if(SceneIndex==6){EyeHeight=DesiredHeight=1420.;Pivot=FVector(630,1920,0);}
        if(SceneIndex==7){EyeHeight=DesiredHeight=1980.;Pivot=FVector(460,-1680,41);ShowStorey(1);}
        if(SceneIndex==8){EyeHeight=DesiredHeight=3600.;Pivot=FVector(-5350,0,0);}
        if(SceneIndex==9){EyeHeight=DesiredHeight=1100.;Pivot=FVector(-280,1250,0);}
        if(SceneIndex==24){EyeHeight=DesiredHeight=920.;Pivot=FVector(960,2290,0);Look.Yaw=-45;}
        if(SceneIndex==25){EyeHeight=DesiredHeight=1780.;Pivot=FVector(0,-431,0);Look.Yaw=-116;}
        if(SceneIndex==26){EyeHeight=DesiredHeight=1300.;Pivot=FVector(665,-1680,41);ShowStorey(1);}
        if(SceneIndex==27)
        {
            FParse::Value(FCommandLine::Get(),TEXT("CombatX="),Pivot.X);
            FParse::Value(FCommandLine::Get(),TEXT("CombatY="),Pivot.Y);
            FParse::Value(FCommandLine::Get(),TEXT("CombatYaw="),Look.Yaw);
            FParse::Value(FCommandLine::Get(),TEXT("CombatHeight="),EyeHeight);
            DesiredHeight=EyeHeight;
        }
        OriginAim=Pivot;OriginHeight=EyeHeight;OriginYaw=Look.Yaw;
        if(PlayerCameraManager)PlayerCameraManager->SetGameCameraCutThisFrame();
    }
    if(bListen)ShotNumber=FMath::Max(0,FMath::RoundToInt((B->View().Time-ListenFromMs*.001f)*30.f));
    const double Alpha=FrameCount>1?FMath::Clamp(double(ShotNumber)/(FrameCount-1),0.,1.):.5;
    if(SceneIndex==28)
    {
        // The opt-in road evacuation recording follows the patient without moving any actor.
        const auto& D=B->View().Units[0];
        const auto& H=B->View().Units[1];
        const double Follow=FMath::SmoothStep(2.6,4.8,double(B->View().Time));
        const FVector Focus=FMath::Lerp(FVector(-1000,-35,0),(D.Foot+H.Foot)*.5,Follow);
        Look.Yaw=14.+Alpha*14.;
        const FVector Goal=Focus-FRotator(0.,Look.Yaw,0.).Vector()*75.;
        Pivot=RecordIndex==0?Goal:FMath::VInterpTo(Pivot,Goal,Dt,7.);
        EyeHeight=DesiredHeight=FMath::Lerp(1040.,546.,Follow);
        Look.Pitch=SnowfordCamera::Tilt(EyeHeight)-90.;
    }
    else if (SceneIndex>=10&&SceneIndex<=23 && B->Figures.IsValidIndex(SceneIndex-10))
    {
        const auto& F=B->View().Units[SceneIndex-10];
        Pivot=B->Figures[F.Id]->GetActorLocation();
        DesiredHeight=EyeHeight=FMath::Lerp(625.,478.,Alpha);
        Look.Yaw=F.Team==0?-127.:-48.;
        FParse::Value(FCommandLine::Get(),TEXT("CombatYaw="),Look.Yaw);
        Look.Yaw+=(Alpha-.5)*27.;
        // Frame the animated torso, even when the spectator's free pitch
        // differs from the old automatic zoom curve. Capture mode only.
        FParse::Value(FCommandLine::Get(),TEXT("CombatHeight="),EyeHeight);
        DesiredHeight=EyeHeight;
        const double Back=EyeHeight*FMath::Tan(FMath::DegreesToRadians(SnowfordCamera::Tilt(EyeHeight)));
        Look.Pitch=-FMath::RadiansToDegrees(FMath::Atan2(EyeHeight-101.,Back));
        Rig->GetCameraComponent()->SetFieldOfView(53);
    }
    else if (FrameCount>0)
    {
        const double T=FMath::SmoothStep(0.,1.,Alpha);
        Pivot=OriginAim;
        const bool Still=FParse::Param(FCommandLine::Get(),TEXT("CombatStaticCamera"));
        Look.Yaw=OriginYaw+(Still?0.:(T-.5)*(SceneIndex==0?0.:14.));
        DesiredHeight=EyeHeight=OriginHeight*(Still?1.:FMath::Lerp(1.09,.91,T));
        if(SceneIndex==27)Look.Pitch=SnowfordCamera::Tilt(EyeHeight)-90.;
    }
    ++RecordIndex;
    FreeLook(Dt);
    if(SceneIndex==29 && B->Figures.Num())
    {
        // Close review lens, confined to an explicit editor capture.
        int Subject=0;
        FParse::Value(FCommandLine::Get(),TEXT("CombatSubject="),Subject);
        if(!B->View().Units.IsValidIndex(Subject))Subject=0;
        const auto& Unit=B->View().Units[Subject];
        const auto& Body=Unit.Body;
        double Azimuth=74.;
        FParse::Value(FCommandLine::Get(),TEXT("CombatYaw="),Azimuth);
        const auto Target=B->Figures[Subject]->GetActorLocation()+FVector(0,0,87.-52.*Body.Prone-19.*Unit.Crouch);
        const auto Rotation=FRotator(-9.-7.*Body.Prone,Azimuth,0.);
        Rig->GetCameraComponent()->SetFieldOfView(47.f);
        Rig->SetActorLocationAndRotation(Target-Rotation.Vector()*437.,Rotation);
    }
    if(SceneIndex==30 && !B->View().Vehicles.IsEmpty())
    {
        // Use the simulated support vehicle as the capture subject. A custom
        // deployment need not match a hard-coded map coordinate.
        int Index=0;
        double Azimuth=66.,Distance=615.;
        FParse::Value(FCommandLine::Get(),TEXT("CombatVehicle="),Index);
        FParse::Value(FCommandLine::Get(),TEXT("CombatYaw="),Azimuth);
        FParse::Value(FCommandLine::Get(),TEXT("CombatDistance="),Distance);
        const auto& V=B->View().Vehicles[FMath::Clamp(Index,0,B->View().Vehicles.Num()-1)];
        const auto Rotation=FRotator(-14.,Azimuth+(Alpha-.5)*16.,0.);
        Rig->GetCameraComponent()->SetFieldOfView(48.f);
        Rig->SetActorLocationAndRotation(V.Foot+FVector(0,0,76)-Rotation.Vector()*Distance,Rotation);
    }
    if(FParse::Param(FCommandLine::Get(),TEXT("FractureExterior")))
    {
        RefreshHall(false);
        ClearSightline(true);
        if(FParse::Param(FCommandLine::Get(),TEXT("FractureClose")))
        {
            // Test lens for measuring the first three strikes at the same
            // point on a facade. Does not change the spectator controls.
            const FVector Centre(OriginAim.X,OriginAim.Y,EyeHeight);
            const auto Direction=FRotator(-13.,OriginYaw,0.);
            Rig->GetCameraComponent()->SetFieldOfView(62.f);
            Rig->SetActorLocationAndRotation(Centre-Direction.Vector()*468.,Direction);
        }
    }
    if(bListen)
    {
        if(AudioStart<0.f && B->View().Time>=ListenFromMs*.001f)
        {
            AudioStart=B->View().Time;
            UE_LOG(LogTemp,Display,TEXT("Audio in %.4f"),AudioStart);
            RecordOutput(true);
        }
        if((AudioStart>=0.f && B->View().Time-AudioStart>=FrameCount/30.f) || B->View().bFinished)
        {
            if(AudioStart>=0.f)RecordOutput(false);
            UE_LOG(LogTemp,Display,TEXT("Audio out %.4f"),B->View().Time);
            FPlatformMisc::RequestExit(false);
        }
        return;
    }
    if(FrameCount>0)
    {
        if(RecordIndex>=Warmup && (RecordIndex-Warmup)%2==0 && !FScreenshotRequest::IsScreenshotRequested())
        {
            if(FParse::Param(FCommandLine::Get(),TEXT("CombatAudio")) && (!ShotNumber || ShotNumber>=FrameCount))
                RecordOutput(!ShotNumber);
            if(ShotNumber>=FrameCount) {FPlatformMisc::RequestExit(false);return;}
            if(!ShotNumber)UE_LOG(LogTemp,Display,TEXT("Film in %.4f"),B->View().Time);
            FScreenshotRequest::RequestScreenshot(RecordDir/FString::Printf(TEXT("Frame_%04d.png"),ShotNumber),false,false);
            ++ShotNumber;
            if(ShotNumber==FrameCount)UE_LOG(LogTemp,Display,TEXT("Film out %.4f"),B->View().Time);
        }
        return;
    }
    if(RecordIndex==Warmup)
    {
        const int32 U=SceneIndex>=10?FMath::Clamp(SceneIndex-10,0,13):2;
        auto* A=B->Figures[B->Figures.IsValidIndex(U)?U:0].Get();
        UE_LOG(LogTemp,Display,TEXT("SnowfordView shot %d %.2fs H=%.0f incline=%.1f body=%s muzzle=%s"),SceneIndex,B->View().Time,EyeHeight,Look.Pitch+90.,
            *A->GetActorRotation().ToCompactString(),*A->GetActorTransform().InverseTransformPosition(A->Muzzle()).ToCompactString());
        FScreenshotRequest::RequestScreenshot(RecordDir/FString::Printf(TEXT("View_%02d.png"),SceneIndex),false,false);
    }
    if(RecordIndex>Warmup+4 && !FScreenshotRequest::IsScreenshotRequested())
    {
        if (bSeries&&Substep<12)
        {
            const int32 Indices[]={12,18,8,4,3,6,24,25,1,5,7,26};
            const float When[]={2.4f,9.5f,25.f,42.f,51.f,55.f,58.f,66.f,72.f,80.f,96.f,107.f};
            SceneIndex=Indices[Substep]; AuditAt=When[Substep++];
            RecordIndex=0;
            Rig->GetCameraComponent()->SetFieldOfView(62);
        }
        else FPlatformMisc::RequestExit(false);
    }
}
#endif

void ASnowfordController::ShowStorey(int32 Index)
{
    Storey = Index;
    for (auto& Weak : Shells)
    {
        if (AActor* A = Weak.Get())
        {
            const bool bCut = Index != 0 && (A->ActorHasTag(TEXT("SF_Roof"))
                || (Index == 1 && A->ActorHasTag(TEXT("SF_Upper")))
                || (Index <= 2 && A->ActorHasTag(TEXT("SF_Third"))));
            A->SetActorHiddenInGame(bCut);
        }
    }
}

void ASnowfordController::MoveTo(int32 Index)
{
    bFloorPlan=false;
    if (Rig && Index >= 10 && Index < 10+int32(UE_ARRAY_COUNT(FieldViews)))
    {
        const FFieldView& V = FieldViews[Index-10];
        Pivot = FVector(V.East*100., V.South*100., 0.);
        FHitResult Hit;
        if (GetWorld()->LineTraceSingleByChannel(Hit, Pivot + FVector(0,0,12000),
            Pivot - FVector(0,0,12000), ECC_Visibility, GroundQuery))
            Pivot.Z = Hit.Location.Z;
        Pivot.Z += V.FocusHeight*100.;
        Radius=V.Radius*100.;
        Look=FRotator(-V.DownAngle,V.Heading,0.);
        Rig->GetCameraComponent()->SetFieldOfView(V.FOV);
        ShowStorey(0);
        UpdateRig();
        if (PlayerCameraManager) PlayerCameraManager->SetGameCameraCutThisFrame();
        return;
    }
    ACameraActor* Cam = Locations.FindRef(Index).Get();
    if (!Cam || !Rig) return;
    Look = Cam->GetActorRotation();
    Radius = FCString::Atod(*Cam->Tags[2].ToString());
    Pivot = Cam->GetActorLocation() + Look.Vector() * Radius;
    Rig->GetCameraComponent()->SetFieldOfView(Cam->GetCameraComponent()->FieldOfView);
    ShowStorey(FCString::Atoi(*Cam->Tags[3].ToString()));
    UpdateRig();
    if (PlayerCameraManager) PlayerCameraManager->SetGameCameraCutThisFrame();
}

void ASnowfordController::UpdateRig()
{
    // Orbit around the ground focus at the requested real altitude, and rotate
    // the viewing axis independently. This allows looking overhead, level, or
    // upward while keeping terrain level and the observer above the map.
    const double Horizontal=FMath::Sqrt(FMath::Max(0.,FMath::Square(Radius)-FMath::Square(EyeHeight)));
    const FVector Back=FRotator(0.,Look.Yaw,0.).Vector()*-Horizontal;
    Rig->SetActorLocationAndRotation(Pivot+Back+FVector(0,0,EyeHeight), Look);
}

void ASnowfordController::ApplyDirectorPose(const FBattleDirectorPose& Pose,bool bCut)
{
    if(!Rig)return;
    bFloorPlan=false;
    Pivot=Pose.Pivot;
    Look=Pose.Look;
    Look.Roll=0.f;
    EyeHeight=FMath::Clamp(Pose.EyeHeight,SnowfordCamera::Minimum,SnowfordCamera::Maximum);
    DesiredHeight=EyeHeight;
    Radius=FMath::Max(Pose.Radius,EyeHeight);
    ManualRadiusScale=Radius/EyeHeight*(-FRotator(SnowfordCamera::Tilt(EyeHeight)-90.,0.,0.).Vector().Z);
    bPreserveDirectorGround=true;
    LocalPanVelocity=FVector2D::ZeroVector;
    Rig->GetCameraComponent()->SetFieldOfView(Pose.FOV);
    if(!Storey)
        if(const auto* Encounter=GetBattle())
            RefreshHall(Encounter->HasIndoorPresence() || (EyeHeight<3800. &&
                FVector::Dist2D(Pivot,Encounter->View().Zones[0].Center)<1750.));
    UpdateRig();
    ClearSightline();
    if(bCut && PlayerCameraManager)PlayerCameraManager->SetGameCameraCutThisFrame();
}

#if WITH_EDITOR
// Opt-in offscreen regression captures, always rendered through the same playable camera.
void ASnowfordController::CaptureTick()
{
    const int32 View = ShotList[0] >= 'A' ? 10 + ShotList[0]-'A' : ShotList[0]-'0';
    if (ShotFrame == 0)
    {
        MoveTo(View);
        OriginalLook = Look;
        OriginalRadius = Radius;
        OriginalPivot = Pivot;
        UE_LOG(LogTemp, Display, TEXT("Snowford shot %c at %s"), ShotList[0], *Rig->GetActorLocation().ToString());
    }
    if (FAssetCompilingManager::Get().GetNumRemainingAssets() > 0 && ShotFrame > 3) return;
    ++ShotFrame;
    if (TourLength > 0 && TourFrame < TourLength)
    {
        const double Progress = double(TourFrame)/FMath::Max(1,TourLength-1);
        const double T = .42*Progress + .58*Progress*Progress*(3.-2.*Progress);
        const double Arc = View>=10 ? (View==11 ? -64. : 51.) : ((View == 6 || View == 7) ? -13. : 11.);
        Look.Yaw = OriginalLook.Yaw + Arc * (T-.5);
        Look.Pitch = OriginalLook.Pitch + (View==9 ? 8. : 3.)*(T-.5);
        Radius = OriginalRadius * (View==9 ? (1.28-.55*T) : (1.09-.164*T));
        Pivot = OriginalPivot + FRotator(0.,OriginalLook.Yaw,0.).RotateVector(
            FVector(0.,(T-.5)*OriginalRadius*.064,0.));
        UpdateRig();
        if (ShotFrame>=Warmup && ((ShotFrame-Warmup)%2)==0 && !FScreenshotRequest::IsScreenshotRequested())
        {
            const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Snowford/Tour")/
                FString::Printf(TEXT("Frame_%05d.png"),TourSegment*TourLength+TourFrame));
            FScreenshotRequest::RequestScreenshot(File,false,false);
            ++TourFrame;
        }
        return;
    }
    if (TourLength == 0 && ShotFrame == Warmup)
    {
        FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Snowford")/
            FString::Printf(TEXT("View_%c.png"),ShotList[0]));
        FScreenshotRequest::RequestScreenshot(File,false,false);
    }
    if (ShotFrame > Warmup+4 && !FScreenshotRequest::IsScreenshotRequested())
    {
        ShotFrame=0;
        TourFrame=0;
        ++TourSegment;
        ShotList.RightChopInline(1);
        if (ShotList.IsEmpty()) FPlatformMisc::RequestExit(false);
    }
}
#endif

#if WITH_EDITOR
// Opt-in input path test, never activated in a normal PIE or packaged game.
void ASnowfordController::CheckCamera()
{
    ++RecordIndex;
    const auto Key=[this](FKey Button,EInputEvent Event,float Amount=1.f)
    {
        FInputKeyEventArgs P;
        P.Key=Button;P.Event=Event;P.AmountDepressed=Amount;
        P.InputDevice=INPUTDEVICEID_NONE;
        P.ControllerId=0;
        P.NumSamples=1;P.DeltaTime=1.f/60.f;
        InputKey(P);
    };
    const auto Hold=[&](FKey Button,int Start,int End)
    {
        if(RecordIndex==Start)Key(Button,IE_Pressed);
        if(RecordIndex==End)Key(Button,IE_Released,0);
    };
    Hold(EKeys::W,8,28);
    if(RecordIndex==40)Key(EKeys::MouseWheelAxis,IE_Axis,30);
    Hold(EKeys::RightMouseButton,90,114);
    if(RecordIndex==91)Key(EKeys::MouseY,IE_Axis,50);
    if(RecordIndex==92)Key(EKeys::MouseY,IE_Axis,-50);
    if(RecordIndex>=94 && RecordIndex<114)
    {
        Key(EKeys::MouseX,IE_Axis,RecordIndex<104?100:130);
        Key(EKeys::MouseY,IE_Axis,RecordIndex<104?100:-100);
    }
    if(RecordIndex==115){Key(EKeys::MouseX,IE_Axis,200);Key(EKeys::MouseY,IE_Axis,200);}
    // Keep W pressed through the downwards pole, then test the other axes and a moving turn.
    Hold(EKeys::W,118,141);
    Hold(EKeys::RightMouseButton,123,135);
    if(RecordIndex==124)Key(EKeys::MouseY,IE_Axis,-33.f/.227f);
    if(RecordIndex==129)Key(EKeys::MouseY,IE_Axis,-30.f/.227f);
    if(RecordIndex==134)Key(EKeys::MouseY,IE_Axis,63.f/.227f);
    if(RecordIndex==146)Key(EKeys::MouseWheelAxis,IE_Axis,-17);
    Hold(EKeys::D,190,210);
    Hold(EKeys::S,245,265);
    Hold(EKeys::A,300,320);
    Hold(EKeys::W,355,380);
    Hold(EKeys::RightMouseButton,360,375);
    if(RecordIndex>=362 && RecordIndex<372)Key(EKeys::MouseX,IE_Axis,40);
    Hold(EKeys::BackSpace,390,391);
    const FVector Eye=Rig->GetActorLocation();
    const FVector Forward=Rig->GetActorForwardVector();
    const FVector Right=Rig->GetActorRightVector();
    UE_LOG(LogTemp,Display,TEXT("SnowfordInput %d %.3f %.3f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.7f %.7f %.7f %.7f %.7f %.3f"),
        RecordIndex,EyeHeight,DesiredHeight,Look.Pitch,Look.Yaw,Look.Roll,Pivot.X,Pivot.Y,
        Eye.X,Eye.Y,Eye.Z-Pivot.Z,Forward.X,Forward.Y,Forward.Z,Right.X,Right.Y,GetBattle()?GetBattle()->View().Time:0.);
    if(RecordIndex>=400)FPlatformMisc::RequestExit(false);
}
#endif
