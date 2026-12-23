#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Combat/CombatBattle.h"
#include "Combat/CombatBlastVolume.h"
#include "Combat/CombatExplosion.h"
#include "Components/PointLightComponent.h"
#include "Engine/Engine.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Snowford/SnowfordExplosionPreview.h"
#include "Tests/AutomationEditorCommon.h"

namespace
{
constexpr const TCHAR* MapPath=TEXT("/Game/Combat/FX/L_SnowfordExplosionPreview");

class FVerifyExplosionPreview final : public IAutomationLatentCommand
{
public:
    explicit FVerifyExplosionPreview(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override
    {
        if(FPlatformTime::Seconds()>Deadline)
        {
            Test.AddError(FString::Printf(TEXT("Explosion preview timed out at step %d"),Step));
            return true;
        }
        UWorld* World=GEditor->PlayWorld;
        if(!World || !World->HasBegunPlay())return false;
        auto* PC=Cast<ASnowfordExplosionPreviewController>(World->GetFirstPlayerController());
        if(!PC)return false;
        TActorIterator<ACombatExplosion> Item(World);
        auto* Actor=Item?*Item:nullptr;
        if(!Actor)
        {
            Test.AddError(TEXT("No explosion in the preview map"));
            return true;
        }
        const auto HasFlash=[Actor]()
        {
            const TInlineComponentArray<UPointLightComponent*> Lights(Actor);
            return Lights.ContainsByPredicate([](const auto* Light){return Light->IsVisible();});
        };
        auto* Plume=Actor->FindComponentByClass<UCombatBlastVolume>();
        if(Step==0 && Actor->IsExplosionPlaying())
        {
            Test.TestTrue(TEXT("The placed Blueprint starts automatically"),
                Actor->GetClass()->GetPathName().EndsWith(TEXT("BP_SnowfordExplosion.BP_SnowfordExplosion_C")));
            Test.TestTrue(TEXT("The reusable asset uses the current tight, dark smoke preset"),
                FMath::IsNearlyEqual(Actor->SmokeWidthScale,.70f) &&
                FMath::IsNearlyEqual(Actor->SmokeRiseScale,.74f) &&
                FMath::IsNearlyEqual(Actor->SmokeDensityScale,1.36f));
            Test.TestTrue(TEXT("The placed preview camera is active"),
                PC->GetViewTarget() && PC->GetViewTarget()->ActorHasTag(TEXT("ExplosionPreviewCamera")));
            Test.TestFalse(TEXT("The preview runs without the battle simulation"),bool(TActorIterator<ACombatBattleSimulation>(World)));
            Test.TestTrue(TEXT("The original smoke volume is visible"),Plume && Plume->IsVisible());
            Test.TestTrue(TEXT("Close preview starts with full smoke detail"),
                Plume && Plume->GetGridSize()==FIntVector(96,96,80));
            FirstPlume=Plume;
            NearCameraLocation=PC->GetViewTarget()->GetActorLocation();
            At=World->GetTimeSeconds();
            ++Step;
        }
        else if(Step==1 && World->GetTimeSeconds()-At>.36f)
        {
            Test.TestTrue(TEXT("Smoke persists after the initial flash"),Plume && Plume->IsVisible() && !HasFlash());
            PC->GetViewTarget()->SetActorLocation(NearCameraLocation+FVector(0,0,100000.));
            ++Step;
        }
        else if(Step==2 && Actor->IsExplosionPlaying() && Plume &&
            Plume->GetGridSize()==FIntVector(56,56,48))
        {
            Test.TestTrue(TEXT("Pulling away lowers the live smoke grid"),Plume->IsVisible());
            PC->GetViewTarget()->SetActorLocation(NearCameraLocation);
            ++Step;
        }
        else if(Step==3 && Plume && Plume->GetGridSize()==FIntVector(96,96,80))
        {
            Test.TestTrue(TEXT("Zooming back in promotes the existing smoke without restarting the explosion"),
                Actor->IsExplosionPlaying() && Plume->IsVisible() && FirstPlume.Get()==Plume);
            At=World->GetTimeSeconds();
            ++Step;
        }
        else if(Step==4 && World->GetTimeSeconds()-At>.20f)
        {
            Test.TestTrue(TEXT("Smoke continues after the live grid has been resampled in both directions"),
                Actor->IsExplosionPlaying() && Plume && Plume->IsVisible() && FirstPlume.Get()==Plume);
            Actor->StopExplosion();
            Test.TestFalse(TEXT("Stop resets the playback state"),Actor->IsExplosionPlaying());
            Test.TestFalse(TEXT("Stop hides the flash and the smoke"),HasFlash() || (Plume && Plume->IsVisible()));
            Actor->PlayExplosion();
            Test.TestTrue(TEXT("Another Blueprint call can start again"),
                Actor->IsExplosionPlaying() && HasFlash() && Plume && Plume->GetGridSize()==FIntVector(96,96,80));
            return true;
        }
        return false;
    }

private:
    FAutomationTestBase& Test;
    TWeakObjectPtr<UCombatBlastVolume> FirstPlume;
    FVector NearCameraLocation=FVector::ZeroVector;
    double Deadline=FPlatformTime::Seconds()+60.;
    float At=0.f;
    int32 Step=0;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnowfordExplosionPreviewPIE,"HOMG2.FX.SnowfordExplosionPreviewPIE",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FSnowfordExplosionPreviewPIE::RunTest(const FString&)
{
    if(!GEditor || GEditor->PlayWorld)return false;
    if(!GEditor->GetEditorWorldContext().World()->GetMapName().EndsWith(TEXT("L_SnowfordExplosionPreview")))
        ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(MapPath));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(FVerifyExplosionPreview(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
