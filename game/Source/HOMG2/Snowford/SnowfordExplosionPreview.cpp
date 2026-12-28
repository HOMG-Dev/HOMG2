#include "Snowford/SnowfordExplosionPreview.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Combat/CombatExplosion.h"
#include "Combat/CombatEffectsComponent.h"
#include "Components/InputComponent.h"
#include "EngineUtils.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#include "Audio.h"
#include "AudioDevice.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "UnrealClient.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogExplosionPreview,Log,All);

ASnowfordExplosionPreviewMode::ASnowfordExplosionPreviewMode()
{
    PlayerControllerClass=ASnowfordExplosionPreviewController::StaticClass();
    DefaultPawnClass=nullptr;
}

void ASnowfordExplosionPreviewController::BeginPlay()
{
    Super::BeginPlay();
    for(TActorIterator<ACameraActor> Camera(GetWorld());Camera;++Camera)
    {
        if(!Camera->ActorHasTag(TEXT("ExplosionPreviewCamera")))continue;
        OriginalView=Camera->GetActorRotation();
        OriginalLocation=Camera->GetActorLocation();
        OriginalFOV=Camera->GetCameraComponent()->FieldOfView;
        SetViewTarget(*Camera);
        break;
    }
    for(TActorIterator<ACombatExplosion> Candidate(GetWorld());Candidate;++Candidate)
    {
        if(!Candidate->ActorHasTag(TEXT("ExplosionPreviewSubject")))continue;
        Explosion=*Candidate;
        break;
    }
    FramePreset();
#if WITH_EDITOR
    if(Explosion)
    {
        FParse::Value(FCommandLine::Get(),TEXT("SnowfordExplosionSeed="),Explosion->VariationSeed);
        if(FParse::Param(FCommandLine::Get(),TEXT("SnowfordExplosionFixed")))Explosion->bVaryPlayback=false;
        if(FParse::Param(FCommandLine::Get(),TEXT("SnowfordExplosionGrenade")))Explosion->bLargeBlast=false;
        FString Style;
        if(FParse::Value(FCommandLine::Get(),TEXT("SnowfordExplosionStyle="),Style))
        {
            const int64 Value=StaticEnum<ECombatExplosionStyle>()->GetValueByNameString(Style);
            if(Value!=INDEX_NONE && Value<StaticEnum<ECombatExplosionStyle>()->GetMaxEnumValue())
                Explosion->ExplosionStyle=static_cast<ECombatExplosionStyle>(Value);
            FramePreset();
        }
    }
    // Baseline for a paired GPU profile in the same level, with the same
    // camera, warmed assets and render settings as the looping measurement.
    int32 Count=0;
    if(Explosion && (FParse::Param(FCommandLine::Get(),TEXT("SnowfordExplosionIdle")) ||
        FParse::Value(FCommandLine::Get(),TEXT("SnowfordExplosionCount="),Count)))
    {
        Explosion->bAutoPlay=false;
        Explosion->StopExplosion();
        Count=FMath::Clamp(Count,0,16);
        const FVector Right=GetViewTarget()->GetActorRightVector();
        for(int32 I=0;I<Count;++I)
        {
            const double Offset=(I-.5*(Count-1))*FMath::Min(210.,960./FMath::Max(1,Count-1));
            auto& Blast=ProfileBlasts.AddDefaulted_GetRef();
            Blast.Origin=Explosion->GetActorLocation()+Right*Offset;
            Blast.Kind=ECombatPayload::RPG;
            Blast.Ground=EImpactGround::Soil;
            Blast.CraterRadius=169.8f;
        }
        ProfileFrame=0;
        UE_LOG(LogExplosionPreview,Display,TEXT("Profiling %d simultaneous impacts at 60 Hz"),Count);
        return;
    }
    if(FParse::Value(FCommandLine::Get(),TEXT("SnowfordExplosionFrames="),CaptureDirectory))
    {
        CaptureDirectory=FPaths::ConvertRelativePathToFull(CaptureDirectory);
        IFileManager::Get().MakeDirectory(*CaptureDirectory,true);
        FParse::Value(FCommandLine::Get(),TEXT("SnowfordExplosionFrameCount="),CaptureLength);
        FParse::Value(FCommandLine::Get(),TEXT("SnowfordExplosionImpactFrame="),ImpactFrame);
        if(Explosion && FParse::Value(FCommandLine::Get(),TEXT("SnowfordExplosionOrbit="),OrbitDegrees))
        {
            OrbitStart=GetViewTarget()->GetActorLocation();
            const FVector Look=GetViewTarget()->GetActorForwardVector();
            const double Distance=FVector::Dist2D(Explosion->GetActorLocation(),OrbitStart)/FMath::Max(.001,Look.Size2D());
            OrbitCenter=OrbitStart+Look*Distance;
        }
        CaptureLength=FMath::Max(1,CaptureLength);
        ImpactFrame=FMath::Clamp(ImpactFrame,0,CaptureLength-1);
        bAudioOnly=FParse::Param(FCommandLine::Get(),TEXT("SnowfordExplosionAudioOnly"));
        if(bAudioOnly)
        {
            FApp::SetUnfocusedVolumeMultiplier(1.f);
            if(Explosion)Explosion->bPlaySound=true;
        }
    }
#endif
}

void ASnowfordExplosionPreviewController::SetupInputComponent()
{
    Super::SetupInputComponent();
    InputComponent->BindKey(EKeys::SpaceBar,IE_Pressed,this,&ASnowfordExplosionPreviewController::ReplayExplosion);
    const FKey Keys[]={EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,EKeys::Six,EKeys::Seven};
    for(int32 I=0;I<UE_ARRAY_COUNT(Keys);++I)
    {
        FInputKeyBinding Binding(FInputChord(Keys[I]),IE_Pressed);
        Binding.KeyDelegate.GetDelegateForManualSet().BindUObject(this,&ASnowfordExplosionPreviewController::SelectPreset,I+1);
        InputComponent->KeyBindings.Add(MoveTemp(Binding));
    }
}

void ASnowfordExplosionPreviewController::SelectPreset(int32 Number)
{
    if(!Explosion)return;
    using EStyle=ECombatExplosionStyle;
    const EStyle Styles[]={EStyle::Standard,EStyle::Standard,EStyle::Vehicle,EStyle::HeavyArtillery,
        EStyle::AirBomb,EStyle::SmokeScreen,EStyle::SmokePuffs};
    if(Number<1 || Number>UE_ARRAY_COUNT(Styles))return;
    Explosion->bLargeBlast=Number!=1;
    Explosion->ExplosionStyle=Styles[Number-1];
    FramePreset();
    ReplayExplosion();
}

void ASnowfordExplosionPreviewController::FramePreset()
{
    auto* Camera=Cast<ACameraActor>(GetViewTarget());
    if(!Explosion || !Camera || !Camera->ActorHasTag(TEXT("ExplosionPreviewCamera")))return;
    using EStyle=ECombatExplosionStyle;
    const auto Style=Explosion->ExplosionStyle;
#if WITH_EDITOR
    // The supplied close-up clips use a 35.264 degree isometric pitch.
    // Keep this review framing local to the requested preview session.
    if(Style==EStyle::Standard && FParse::Param(FCommandLine::Get(),TEXT("SnowfordExplosionClose")))
    {
        const FRotator Angle(-35.264,OriginalView.Yaw,0.);
        const float Scale=Explosion->bLargeBlast?1.f:1.15f/1.4f;
        const FVector Aim=Explosion->GetActorLocation()+FVector(0.,0.,Scale*297.);
        Camera->SetActorLocationAndRotation(Aim-Angle.Vector()*(3450.*Scale),Angle);
        Camera->GetCameraComponent()->SetFieldOfView(15.8f);
        return;
    }
#endif
    const bool Screen=Style==EStyle::SmokeScreen || Style==EStyle::SmokePuffs;
    const bool Heavy=Style==EStyle::AirBomb || Style==EStyle::HeavyArtillery;
    const float FOV=Screen?43.f:Heavy?36.f:Style==EStyle::Vehicle?24.f:OriginalFOV;
    Camera->GetCameraComponent()->SetFieldOfView(FOV);
    // Use more distance for the 42–64 m columns so the upper rolls and
    // ground stay in frame, including on a cut back to the close presets.
    const FVector At=Explosion->GetActorLocation();
    const float Range=Style==EStyle::AirBomb?2.74f:Heavy?2.36f:1.f;
    Camera->SetActorLocation(At+(OriginalLocation-At)*Range);
    if(Screen || Heavy || Style==EStyle::Vehicle)
    {
        const FVector Aim=At+FVector(0.,0.,Screen?190.:Style==EStyle::Vehicle?320.:
            Style==EStyle::AirBomb?1690.:1430.);
        Camera->SetActorRotation((Aim-Camera->GetActorLocation()).Rotation());
    }
    else Camera->SetActorRotation(OriginalView);
}

void ASnowfordExplosionPreviewController::ReplayExplosion()
{
    if(!Explosion)return;
    Explosion->PlayExplosion();
    if(Explosion->IsExplosionPlaying())
        UE_LOG(LogExplosionPreview,Display,TEXT("Played %s style=%d large=%d"),*Explosion->GetName(),
            int32(Explosion->ExplosionStyle),Explosion->bLargeBlast);
}

#if WITH_EDITOR
bool ASnowfordExplosionPreviewController::SaveCapturedAudio()
{
    auto* Device=GetWorld()->GetAudioDeviceRaw();
    if(!Device)return false;
    float Channels=0.f,Rate=0.f;
    const auto& Samples=Device->StopRecording(nullptr,Channels,Rate);
    if(Samples.IsEmpty() || Channels<=0.f || Rate<=0.f)return false;
    TArray<int16> PCM;
    PCM.Reserve(Samples.Num());
    float Peak=0.f;
    for(const float Sample:Samples)
    {
        Peak=FMath::Max(Peak,FMath::Abs(Sample));
        PCM.Add(int16(FMath::RoundToInt(FMath::Clamp(Sample,-1.f,1.f)*32767.f)));
    }
    UE_LOG(LogExplosionPreview,Display,TEXT("Audio capture %.3f seconds, peak %.5f"),Samples.Num()/(Channels*Rate),Peak);
    if(Peak<.001f)return false;
    TArray<uint8> Wav;
    SerializeWaveFile(Wav,reinterpret_cast<const uint8*>(PCM.GetData()),PCM.Num()*sizeof(int16),int32(Channels),int32(Rate));
    return FFileHelper::SaveArrayToFile(Wav,*(CaptureDirectory/TEXT("Explosion.wav")));
}

void ASnowfordExplosionPreviewController::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if(ProfileFrame!=INDEX_NONE)
    {
        if(WarmupFrames<120)
        {
            if(!FAssetCompilingManager::Get().GetNumRemainingAssets())++WarmupFrames;
            return;
        }
        auto* Effects=Explosion->FindComponentByClass<UCombatEffectsComponent>();
        if(ProfileFrame==0)Effects->Reset();
        Effects->UpdateBlasts(ProfileBlasts,ProfileFrame/60.f,Explosion->Wind);
        CSV_CUSTOM_STAT_GLOBAL(ExplosionPhase,ProfileFrame+1,ECsvCustomStatOp::Set);
        CSV_CUSTOM_STAT_GLOBAL(ExplosionPlumes,Effects->GetVisiblePlumeCount(),ECsvCustomStatOp::Set);
        ProfileFrame=(ProfileFrame+1)%240;
        return;
    }
    if(CaptureDirectory.IsEmpty())return;
    if(!Explosion || !GetViewTarget() || !GetViewTarget()->ActorHasTag(TEXT("ExplosionPreviewCamera")))
    {
        UE_LOG(LogExplosionPreview,Error,TEXT("The capture needs the placed explosion blueprint and preview camera"));
        FPlatformMisc::RequestExitWithStatus(false,1);
        return;
    }
    if(WarmupFrames==0)
    {
        Explosion->StopExplosion();
        if(FAssetCompilingManager::Get().GetNumRemainingAssets()!=0)return;
    }
    if(WarmupFrames<60)
    {
        ++WarmupFrames;
        return;
    }
    if(!bAudioOnly && FScreenshotRequest::IsScreenshotRequested())return;
    if(CaptureFrame==0)
    {
        if(bAudioOnly)
        {
            auto* Device=GetWorld()->GetAudioDeviceRaw();
            if(!Device || Device->IsNonRealtime())
            {
                UE_LOG(LogExplosionPreview,Error,TEXT("Use the real-time audio mixer for the audio-only capture"));
                FPlatformMisc::RequestExitWithStatus(false,1);
                return;
            }
            Device->StartRecording(nullptr,CaptureLength*DeltaSeconds+1.f);
        }
        UE_LOG(LogExplosionPreview,Display,TEXT("Recording %s for %d frames, impact on frame %d"),
            bAudioOnly?TEXT("audio"):TEXT("images"),CaptureLength,ImpactFrame);
    }
    if(OrbitDegrees!=0.f)
    {
        const double Angle=OrbitDegrees*double(CaptureFrame)/FMath::Max(1,CaptureLength-1);
        const FVector Offset=(OrbitStart-OrbitCenter).RotateAngleAxis(Angle,FVector::UpVector);
        GetViewTarget()->SetActorLocationAndRotation(OrbitCenter+Offset,(-Offset).Rotation());
    }
    if(CaptureFrame==ImpactFrame)
    {
        ReplayExplosion();
        if(!Explosion->IsExplosionPlaying())
        {
            UE_LOG(LogExplosionPreview,Error,TEXT("The placed blueprint did not start"));
            FPlatformMisc::RequestExitWithStatus(false,1);
            return;
        }
    }
    if(CaptureFrame<CaptureLength)
    {
        if(!bAudioOnly)
            FScreenshotRequest::RequestScreenshot(CaptureDirectory/FString::Printf(TEXT("Explosion_%04d.png"),CaptureFrame),false,false);
        ++CaptureFrame;
    }
    else
    {
        if(bAudioOnly && !SaveCapturedAudio())
        {
            UE_LOG(LogExplosionPreview,Error,TEXT("No audible audio was saved"));
            FPlatformMisc::RequestExitWithStatus(false,1);
            return;
        }
        UE_LOG(LogExplosionPreview,Display,TEXT("Captured %d frames%s in %s"),CaptureFrame,
            bAudioOnly?TEXT(" of audio timing"):TEXT(""),*CaptureDirectory);
        FPlatformMisc::RequestExit(false);
    }
}
#endif
