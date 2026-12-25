#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Combat/CombatBattle.h"
#include "Combat/CombatBlastVolume.h"
#include "Combat/CombatExplosion.h"
#include "Combat/CombatEffectsComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Engine/Engine.h"
#include "Editor.h"
#include "EngineUtils.h"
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
        auto* Effects=Actor->FindComponentByClass<UCombatEffectsComponent>();
        const bool Visible=Effects && Effects->GetVisiblePlumeCount()==1;
        const auto HasDebris=[Actor]()
        {
            const TInlineComponentArray<UInstancedStaticMeshComponent*> Groups(Actor);
            return Groups.ContainsByPredicate([](const auto* Group){return Group->IsVisible() && Group->GetInstanceCount()>0;});
        };
        if(Step==0 && Actor->IsExplosionPlaying())
        {
            Test.TestTrue(TEXT("The placed Blueprint starts automatically"),
                Actor->GetClass()->GetPathName().EndsWith(TEXT("BP_ProceduralExplosion.BP_ProceduralExplosion_C")));
            Test.TestTrue(TEXT("The reusable asset uses the broad, dense smoke preset"),
                FMath::IsNearlyEqual(Actor->SmokeWidthScale,1.f) &&
                FMath::IsNearlyEqual(Actor->SmokeRiseScale,.78f) &&
                FMath::IsNearlyEqual(Actor->SmokeDensityScale,1.36f));
            Test.TestTrue(TEXT("The placed asset auto-plays in a silent loop"),
                Actor->bAutoPlay && Actor->bLoopPlayback && !Actor->bPlaySound);
            Test.TestTrue(TEXT("Replays vary by default"),Actor->bVaryPlayback);
            FirstDomain=Actor->FindComponentByClass<UCombatBlastVolume>();
            Test.TestTrue(TEXT("Real chip instances are visible at the launch"),HasDebris());
            auto* MID=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            Test.TestTrue(TEXT("Volume uses the procedural material"),MID && MID->Parent &&
                MID->Parent->GetPathName()==TEXT("/Game/Combat/Support/M_ProceduralBlast.M_ProceduralBlast"));
            const auto* Field=MID?Cast<UTextureRenderTargetVolume>(MID->K2_GetTextureParameterValue(TEXT("Eddies"))):nullptr;
            Test.TestTrue(TEXT("Static turbulence field is 96 cubed"),Field && Field->SizeX==96 && Field->SizeY==96 && Field->SizeZ==96);
            FirstSeed=MID?MID->K2_GetScalarParameterValue(TEXT("Seed")):0.f;
            Test.TestTrue(TEXT("Near blast uses density and lighting fields"),MID &&
                MID->K2_GetTextureParameterValue(TEXT("Gas")) && MID->K2_GetTextureParameterValue(TEXT("FlowLight")) &&
                FirstDomain->GetGridSize()==FIntVector(80,80,80));
            const FLinearColor Offset=MID?MID->K2_GetVectorParameterValue(TEXT("Source")):FLinearColor::Black;
            Test.TestTrue(TEXT("The field stays anchored to the impact as it expands"),FirstDomain.IsValid() &&
                FirstDomain->GetComponentQuat().Equals(FQuat::Identity) &&
                FVector::Dist(FirstDomain->GetComponentLocation()+FVector(Offset.R,Offset.G,Offset.B)*100.,
                    Actor->GetActorLocation())<.01);
            Test.TestTrue(TEXT("The placed preview camera is active"),
                PC->GetViewTarget() && PC->GetViewTarget()->ActorHasTag(TEXT("ExplosionPreviewCamera")));
            Test.TestFalse(TEXT("The preview runs without the battle simulation"),bool(TActorIterator<ACombatBattleSimulation>(World)));
            Test.TestEqual(TEXT("One impact uses one bounded domain"),Effects?Effects->GetVisiblePlumeCount():0,1);
            NearCameraLocation=PC->GetViewTarget()->GetActorLocation();
            At=World->GetTimeSeconds();
            ++Step;
        }
        else if(Step==1 && World->GetTimeSeconds()-At>.36f)
        {
            Test.TestTrue(TEXT("Smoke persists after the initial flash"),Visible && !HasFlash());
            PC->GetViewTarget()->SetActorLocation(NearCameraLocation+FVector(0,0,100000.));
            ++Step;
        }
        else if(Step==2)
        {
            Test.TestTrue(TEXT("Pulling away keeps the plume visible"),Visible && Actor->IsExplosionPlaying());
            PC->GetViewTarget()->SetActorLocation(NearCameraLocation);
            ++Step;
        }
        else if(Step==3)
        {
            Test.TestTrue(TEXT("Zooming back in keeps the same plume"),
                Actor->IsExplosionPlaying() && Visible && FirstDomain.IsValid() && FirstDomain->IsVisible());
            At=World->GetTimeSeconds();
            ++Step;
        }
        else if(Step==4 && World->GetTimeSeconds()-At>.20f)
        {
            Test.TestTrue(TEXT("Smoke continues after camera movement"),
                Actor->IsExplosionPlaying() && Visible);
            auto* Before=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            Test.TestTrue(TEXT("Camera movement preserves the active seed"),Before &&
                Before->K2_GetScalarParameterValue(TEXT("Seed"))==FirstSeed);
            Actor->StopExplosion();
            Test.TestFalse(TEXT("Stop hides the thrown fragments"),HasDebris());
            Test.TestFalse(TEXT("Stop resets the playback state"),Actor->IsExplosionPlaying() || Actor->IsActorTickEnabled());
            Test.TestFalse(TEXT("Stop hides the flash and the smoke"),HasFlash() || (Effects && Effects->GetVisiblePlumeCount()!=0));
            Actor->PlayExplosion();
            auto* MID=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            SecondSeed=MID?MID->K2_GetScalarParameterValue(TEXT("Seed")):0.f;
            Test.TestTrue(TEXT("Restart picks a new seed"),FirstSeed!=SecondSeed);
            Test.TestTrue(TEXT("Restart resets continuous age"),MID && MID->K2_GetScalarParameterValue(TEXT("Age"))==0.f);
            Test.TestTrue(TEXT("Another Blueprint call can start again"),
                Actor->IsExplosionPlaying() && HasFlash() && Effects && Effects->GetVisiblePlumeCount()==1);
            At=World->GetTimeSeconds();
            ++Step;
        }
        else if(Step==5 && World->GetTimeSeconds()-At>3.5f)
        {
            auto* MID=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            Test.TestTrue(TEXT("Material follows the actor continuously through the fade"),Visible && MID &&
                Actor->GetPlaybackAge()>3.f && MID->K2_GetScalarParameterValue(TEXT("Fade"))<1.f &&
                MID->K2_GetScalarParameterValue(TEXT("Seed"))==SecondSeed && FMath::IsNearlyEqual(MID->K2_GetScalarParameterValue(TEXT("Age")),Actor->GetPlaybackAge(),.0001f));
            ++Step;
        }
        else if(Step==6 && World->GetTimeSeconds()-At>4.2f)
        {
            Test.TestTrue(TEXT("The same domain restarted after four seconds"),Visible && Actor->IsExplosionPlaying() &&
                Actor->GetPlaybackAge()<1.f && FirstDomain.IsValid() && FirstDomain->IsVisible());
            if(!Effects)return true;
            auto* Current=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            Test.TestTrue(TEXT("Automatic looping varies the smoke"),Current &&
                Current->K2_GetScalarParameterValue(TEXT("Seed"))!=SecondSeed);
            Actor->bVaryPlayback=false;
            Actor->PlayExplosion();
            Test.TestTrue(TEXT("Disabling variation reproduces the first launch"),Current &&
                Current->K2_GetScalarParameterValue(TEXT("Seed"))==FirstSeed);
            Actor->StopExplosion();
            // Reuse a live flash slot across a wall and a ground hit. No blast
            // should allocate point-light shadow views, even for a facade.
            const FVector Origin=Actor->GetActorLocation();
            FCombatBlast Hit{Origin,0.f,ECombatPayload::RPG,FVector::RightVector};
            Effects->UpdateBlasts(MakeArrayView(&Hit,1),.03f,FVector::ZeroVector);
            const TInlineComponentArray<UPointLightComponent*> Lights(Actor);
            auto* Flash=Lights.Num()==1?Lights[0]:nullptr;
            auto* Mask=Flash?Cast<UMaterialInstanceDynamic>(Flash->LightFunctionMaterial):nullptr;
            Test.TestTrue(TEXT("A wall impact illuminates without cubemap shadows"),
                Flash && Flash->IsVisible() && !Flash->CastShadows && Flash->Intensity>0.f);
            Test.TestTrue(TEXT("The flash mask uses the current impact plane"),Mask && Mask->Parent &&
                Mask->Parent->GetName()==TEXT("M_ImpactFlash") &&
                Mask->K2_GetVectorParameterValue(TEXT("ContactPoint")).Equals(FLinearColor(Origin)) &&
                Mask->K2_GetVectorParameterValue(TEXT("ContactNormal")).Equals(FLinearColor(Hit.Normal)));
            Hit.Ground=EImpactGround::Soil;
            Hit.Normal=FVector::UpVector;
            Hit.Born=.04f;
            Effects->UpdateBlasts(MakeArrayView(&Hit,1),.05f,FVector::ZeroVector);
            Test.TestTrue(TEXT("A new ground hit clears the mask on the reused light"),
                Flash && Flash->IsVisible() && !Flash->CastShadows && !Flash->LightFunctionMaterial);
            Effects->Reset();
            TArray<FCombatBlast> Barrage;
            for(int32 I=23;I>=0;--I)
                Barrage.Add({Actor->GetActorLocation()+FVector(I*100.,0.,0.),0.f,ECombatPayload::RPG,FVector::UpVector});
            Effects->UpdateBlasts(Barrage,1.f,FVector::ZeroVector);
            Test.TestEqual(TEXT("A 24-impact barrage uses at most 16 domains"),Effects->GetVisiblePlumeCount(),16);
            Effects->UpdateBlasts(Barrage,4.f,FVector::ZeroVector);
            Test.TestEqual(TEXT("Expired plumes are hidden"),Effects->GetVisiblePlumeCount(),0);
            Test.TestFalse(TEXT("Expired debris is hidden"),HasDebris());
            Effects->UpdateBlasts(MakeArrayView(Barrage.GetData(),1),1.013f,FVector::ZeroVector);
            auto* MID=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            Test.TestTrue(TEXT("Sub-frame times are preserved"),MID && FMath::IsNearlyEqual(MID->K2_GetScalarParameterValue(TEXT("Age")),1.013f));
            const TInlineComponentArray<UCombatBlastVolume*> Meshes(Actor);
            Test.TestEqual(TEXT("The pool reuses the existing domains"),Meshes.Num(),16);
            for(auto* Mesh:Meshes)
            {
                auto* Instance=Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
                Test.TestTrue(TEXT("All impacts share the same noise field"),Instance && MID &&
                    Instance->K2_GetTextureParameterValue(TEXT("Eddies"))==MID->K2_GetTextureParameterValue(TEXT("Eddies")));
            }
            Effects->Reset();
            return true;
        }
        return false;
    }

private:
    FAutomationTestBase& Test;
    TWeakObjectPtr<UCombatBlastVolume> FirstDomain;
    float FirstSeed=0.f,SecondSeed=0.f;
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
