#include "Snowford/SnowfordExplosionPreview.h"

#include "Camera/CameraActor.h"
#include "Combat/CombatExplosion.h"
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
        SetViewTarget(*Camera);
        break;
    }
    for(TActorIterator<ACombatExplosion> Candidate(GetWorld());Candidate;++Candidate)
    {
        if(!Candidate->ActorHasTag(TEXT("ExplosionPreviewSubject")))continue;
        Explosion=*Candidate;
        break;
    }
#if WITH_EDITOR
    if(FParse::Value(FCommandLine::Get(),TEXT("SnowfordExplosionFrames="),CaptureDirectory))
    {
        CaptureDirectory=FPaths::ConvertRelativePathToFull(CaptureDirectory);
        IFileManager::Get().MakeDirectory(*CaptureDirectory,true);
        FParse::Value(FCommandLine::Get(),TEXT("SnowfordExplosionFrameCount="),CaptureLength);
        CaptureLength=FMath::Max(37,CaptureLength);
        bAudioOnly=FParse::Param(FCommandLine::Get(),TEXT("SnowfordExplosionAudioOnly"));
        if(bAudioOnly)FApp::SetUnfocusedVolumeMultiplier(1.f);
    }
#endif
}

void ASnowfordExplosionPreviewController::SetupInputComponent()
{
    Super::SetupInputComponent();
    InputComponent->BindKey(EKeys::SpaceBar,IE_Pressed,this,&ASnowfordExplosionPreviewController::ReplayExplosion);
}

void ASnowfordExplosionPreviewController::ReplayExplosion()
{
    if(!Explosion)return;
    Explosion->PlayExplosion();
    if(Explosion->IsExplosionPlaying())
        UE_LOG(LogExplosionPreview,Display,TEXT("Played %s (%s), smoke width %.2f rise %.2f density %.2f"),*Explosion->GetName(),
            *Explosion->GetClass()->GetPathName(),Explosion->SmokeWidthScale,Explosion->SmokeRiseScale,Explosion->SmokeDensityScale);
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
    constexpr int32 ImpactFrame=36;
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
