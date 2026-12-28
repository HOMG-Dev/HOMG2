#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Combat/CombatBattle.h"
#include "Combat/CombatBlastVolume.h"
#include "Combat/CombatExplosion.h"
#include "Combat/CombatEffectsComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture.h"
#include "Engine/Engine.h"
#include "InputKeyEventArgs.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Snowford/SnowfordExplosionPreview.h"
#include "Snowford/SnowfordPhotography.h"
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
        const auto HasInstances=[Actor](const TCHAR* Material=nullptr)
        {
            const TInlineComponentArray<UInstancedStaticMeshComponent*> Groups(Actor);
            return Groups.ContainsByPredicate([&](const auto* Group)
            {
                const auto* Surface=Group->GetMaterial(0);
                return Group->IsVisible() && Group->GetInstanceCount()>0 &&
                    (!Material || (Surface && Surface->GetName()==Material));
            });
        };
        if(Step==0 && Actor->IsExplosionPlaying())
        {
            Test.TestTrue(TEXT("The placed Blueprint starts automatically"),
                Actor->GetClass()->GetPathName().EndsWith(TEXT("BP_ProceduralExplosion.BP_ProceduralExplosion_C")));
            Test.TestTrue(TEXT("The placed asset auto-plays in a silent loop"),
                Actor->bAutoPlay && Actor->bLoopPlayback && !Actor->bPlaySound);
            Test.TestTrue(TEXT("Replays vary by default"),Actor->bVaryPlayback);
            FirstDomain=Actor->FindComponentByClass<UCombatBlastVolume>();
            Test.TestTrue(TEXT("The launch has separate source fragments, embers and contact smoke"),
                HasInstances(TEXT("M_BlastChunk")) && HasInstances(TEXT("M_BlastEmber")) && HasInstances(TEXT("M_BlastPuff")));
            auto* MID=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            Test.TestTrue(TEXT("Source materials are required"),Effects && Effects->UsesBlastSheets());
            Test.TestTrue(TEXT("Only the baked blast can play"),MID && MID->Parent &&
                MID->Parent->GetName()==TEXT("M_BlastSheet"));
            if(!MID)return true;
            FirstSeed=MID->K2_GetScalarParameterValue(TEXT("Seed"));
            FirstTake=MID->K2_GetTextureParameterValue(TEXT("ColorAtlas"));
            Test.TestTrue(TEXT("All four passes of the first take are bound"),FirstTake.IsValid() &&
                MID->K2_GetTextureParameterValue(TEXT("MotionAtlas")) &&
                MID->K2_GetTextureParameterValue(TEXT("LightAtlas")) &&
                MID->K2_GetTextureParameterValue(TEXT("GroundAtlas")));
            Test.TestTrue(TEXT("No old volume, turbulence or simulated jet inputs"),!MID->K2_GetTextureParameterValue(TEXT("Gas")) &&
                !MID->K2_GetTextureParameterValue(TEXT("FlowLight")) && !MID->K2_GetTextureParameterValue(TEXT("Eddies")));
            Test.TestTrue(TEXT("Rocket dimensions and tier rate match the source"),FMath::IsNearlyEqual(
                MID->K2_GetScalarParameterValue(TEXT("Span")),12.04f,.01f) &&
                FMath::IsNearlyEqual(FirstDomain->GetPlateDuration(),6.25f,.01f));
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
            Test.TestTrue(TEXT("The warm glow persists after the initial flash"),Visible && HasFlash());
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
            Test.TestTrue(TEXT("Camera movement preserves the take and advances its clock"),Before &&
                Before->K2_GetTextureParameterValue(TEXT("ColorAtlas"))==FirstTake.Get() &&
                Before->K2_GetScalarParameterValue(TEXT("FramePos"))>1.f);
            Actor->StopExplosion();
            Test.TestFalse(TEXT("Stop hides the thrown fragments"),HasInstances());
            Test.TestFalse(TEXT("Stop resets the playback state"),Actor->IsExplosionPlaying() || Actor->IsActorTickEnabled());
            Test.TestFalse(TEXT("Stop hides the flash and the smoke"),HasFlash() || (Effects && Effects->GetVisiblePlumeCount()!=0));
            Actor->PlayExplosion();
            auto* MID=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            SecondSeed=MID?MID->K2_GetScalarParameterValue(TEXT("Seed")):0.f;
            Test.TestTrue(TEXT("Restart picks a new seed"),FirstSeed!=SecondSeed);
            Test.TestTrue(TEXT("Replay starts at the first frame of the other take"),MID &&
                MID->K2_GetTextureParameterValue(TEXT("ColorAtlas"))!=FirstTake.Get() &&
                MID->K2_GetScalarParameterValue(TEXT("FramePos"))==0.f);
            Test.TestTrue(TEXT("Restart resets continuous age"),MID && MID->K2_GetScalarParameterValue(TEXT("Age"))==0.f);
            Test.TestTrue(TEXT("Another Blueprint call can start again"),
                Actor->IsExplosionPlaying() && HasFlash() && Effects && Effects->GetVisiblePlumeCount()==1);
            At=World->GetTimeSeconds();
            ++Step;
        }
        else if(Step==5 && World->GetTimeSeconds()-At>3.5f)
        {
            auto* MID=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            Test.TestTrue(TEXT("The main sheet is still playing as the original four-second cap approaches"),
                Visible && MID && Actor->GetPlaybackAge()>3.f && !HasFlash() &&
                MID->K2_GetScalarParameterValue(TEXT("Progress"))<1.f &&
                MID->K2_GetScalarParameterValue(TEXT("Seed"))==SecondSeed &&
                FMath::IsNearlyEqual(MID->K2_GetScalarParameterValue(TEXT("Age")),Actor->GetPlaybackAge(),.0001f));
            ++Step;
        }
        else if(Step==6 && World->GetTimeSeconds()-At>4.2f)
        {
            auto* Current=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            Test.TestTrue(TEXT("No premature restart after four seconds"),Visible && Actor->GetPlaybackAge()>4.f &&
                FirstDomain.IsValid() && FirstDomain->IsVisible() && Current &&
                Current->K2_GetScalarParameterValue(TEXT("Seed"))==SecondSeed);
            ++Step;
        }
        else if(Step==7 && World->GetTimeSeconds()-At>7.f)
        {
            Test.TestTrue(TEXT("The preview has residual smoke after the main plate"),Visible &&
                FirstDomain.IsValid() && !FirstDomain->IsVisible() && HasInstances(TEXT("M_BlastPuff")) &&
                !HasInstances(TEXT("M_BlastChunk")) && !HasInstances(TEXT("M_BlastEmber")) && !HasFlash());
            ++Step;
        }
        else if(Step==8 && World->GetTimeSeconds()-At>FCombatBlast::MaximumLifetime+.2f)
        {
            auto* Current=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            Test.TestTrue(TEXT("The full-length loop chooses a fresh take in the same slot"),Visible && Current &&
                FirstDomain->IsVisible() && Actor->GetPlaybackAge()<1.f &&
                Current->K2_GetScalarParameterValue(TEXT("Seed"))!=SecondSeed &&
                Current->K2_GetTextureParameterValue(TEXT("ColorAtlas"))==FirstTake.Get());
            if(!Effects || !Current)return true;
            Actor->bVaryPlayback=false;
            Actor->PlayExplosion();
            Test.TestTrue(TEXT("Disabling variation reproduces the first launch"),Current &&
                Current->K2_GetScalarParameterValue(TEXT("Seed"))==FirstSeed);
            Test.TestTrue(TEXT("The fixed take is repeatable"),Current &&
                Current->K2_GetTextureParameterValue(TEXT("ColorAtlas"))==FirstTake.Get());
            Actor->StopExplosion();
            // Reuse a live flash slot across a wall and a ground hit. No blast
            // should allocate point-light shadow views, even for a facade.
            const FVector Origin=Actor->GetActorLocation();
            FCombatBlast Hit{Origin,0.f,ECombatPayload::RPG,FVector::RightVector};
            Effects->UpdateBlasts(MakeArrayView(&Hit,1),.03f,FVector::ZeroVector);
            const TInlineComponentArray<UPointLightComponent*> Lights(Actor);
            auto* Flash=Lights.Num()==1?Lights[0]:nullptr;
            Test.TestTrue(TEXT("The new glow follows the wall, without shadow maps or the old mask"),
                Flash && Flash->IsVisible() && !Flash->CastShadows && !Flash->LightFunctionMaterial &&
                Flash->Intensity>0.f && Flash->GetComponentLocation().Y>Origin.Y);
            Test.TestTrue(TEXT("The plate knows the current wall normal"),
                Current->K2_GetVectorParameterValue(TEXT("Contact")).Equals(FLinearColor(Hit.Normal)) &&
                Current->K2_GetScalarParameterValue(TEXT("Wall"))==1.f);
            Hit.Ground=EImpactGround::Soil;
            Hit.Normal=FVector::UpVector;
            Hit.Born=.04f;
            Hit.Owner=3;
            Hit.StoryStamp=.01f;
            Effects->UpdateBlasts(MakeArrayView(&Hit,1),.05f,FVector::ZeroVector);
            Test.TestTrue(TEXT("A ground impact clears the wall orientation"),
                Current->K2_GetScalarParameterValue(TEXT("Wall"))==0.f && Flash &&
                Flash->GetComponentLocation().Z>Origin.Z);
            const auto* Slot=Effects->FindActiveBlast(Hit);
            FCombatBlast Other=Hit;
            Other.Owner=4;
            Test.TestTrue(TEXT("The camera finds only the fired round at the same point and time"),
                Slot && !Effects->FindActiveBlast(Other));
            if(!Slot)return true;
            SnowfordLens::FStagePlume Plume;
            Plume.Blast=&Hit;
            Plume.Volume=Slot;
            Plume.Age=.32f;
            const FVector Eye=Origin+FVector(-1000,0,190),Behind=Origin+FVector(1000,0,190);
            Test.TestTrue(TEXT("At the end of the flash the take masks the actor behind it, not one in front"),
                Slot->PlateOpacity(.32f,FVector(-10,0,1.9),FVector(10,0,1.9))>.54f &&
                Plume.Transmission(Eye,Behind,0.,false)<.46 &&
                Plume.Transmission(Eye,Eye+FVector(100,0,0),0.,false)>.99);
            TArray<FCombatBlastPuff> Residual;
            Slot->SampleSmoke(7.f,Residual);
            Test.TestTrue(TEXT("Seven seconds after impact only the independently moving haze remains"),
                !Residual.IsEmpty() && Slot->PlateOpacity(7.f,FVector(-10,0,1.9),FVector(10,0,1.9))==0.f);
            if(!Residual.IsEmpty())
            {
                const auto Centre=Origin+FVector(Residual[0].Centre)*100.;
                Test.TestTrue(TEXT("Lens forecast detects residual smoke without advancing the playing take"),
                    Plume.Transmission(Centre,Centre,6.68,true)<1. &&
                    Plume.Transmission(Centre,Centre,FCombatBlast::MaximumLifetime,true)==1. &&
                    FMath::IsNearlyEqual(Current->K2_GetScalarParameterValue(TEXT("Age")),.01f));
            }
            Effects->Reset();
            Slot->SampleSmoke(7.f,Residual);
            Test.TestTrue(TEXT("Released effects cannot mask the next shot"),
                !Effects->FindActiveBlast(Hit) && Residual.IsEmpty());
            TArray<FCombatBlast> Barrage;
            for(int32 I=23;I>=0;--I)
                Barrage.Add({Actor->GetActorLocation()+FVector(I*100.,0.,0.),0.f,ECombatPayload::RPG,FVector::UpVector});
            Effects->UpdateBlasts(Barrage,1.f,FVector::ZeroVector);
            Test.TestEqual(TEXT("A 24-impact barrage uses at most 16 domains"),Effects->GetVisiblePlumeCount(),16);
            Test.TestEqual(TEXT("Only the 16 drawn impacts can occlude director views"),
                Barrage.FilterByPredicate([&](const auto& B){return Effects->FindActiveBlast(B)!=nullptr;}).Num(),16);
            Effects->UpdateBlasts(Barrage,4.f,FVector::ZeroVector);
            Test.TestEqual(TEXT("All 16 remain past the old cutoff"),Effects->GetVisiblePlumeCount(),16);
            Effects->UpdateBlasts(Barrage,7.f,FVector::ZeroVector);
            Test.TestTrue(TEXT("After the last cell, residual particles continue on their own"),
                FirstDomain.IsValid() && !FirstDomain->IsVisible() && HasInstances(TEXT("M_BlastPuff")) && !HasFlash());
            Barrage.Add({Origin+FVector(42000.,0.,0.),7.f,ECombatPayload::RPG,FVector::UpVector});
            Effects->UpdateBlasts(Barrage,7.01f,FVector::ZeroVector);
            const TInlineComponentArray<UCombatBlastVolume*> Busy(Actor);
            Test.TestTrue(TEXT("A fresh impact takes precedence over nearer residuals"),Busy.Num()==16 && HasFlash() &&
                Busy.ContainsByPredicate([&](const auto* Slot){return Slot->Matches(Barrage.Last()) && Slot->IsVisible();}));
            Barrage.Pop();
            Effects->UpdateBlasts(Barrage,17.1f,FVector::ZeroVector);
            Test.TestEqual(TEXT("Expired plumes are hidden"),Effects->GetVisiblePlumeCount(),0);
            Test.TestFalse(TEXT("Expired debris is hidden"),HasInstances() || HasFlash());
            Effects->UpdateBlasts(MakeArrayView(Barrage.GetData(),1),1.013f,FVector::ZeroVector);
            auto* MID=FirstDomain.IsValid()?Cast<UMaterialInstanceDynamic>(FirstDomain->GetMaterial(0)):nullptr;
            Test.TestTrue(TEXT("Sub-frame times are preserved"),MID && FMath::IsNearlyEqual(MID->K2_GetScalarParameterValue(TEXT("Age")),1.013f));
            const TInlineComponentArray<UCombatBlastVolume*> Meshes(Actor);
            Test.TestEqual(TEXT("The pool reuses the existing domains"),Meshes.Num(),16);
            Effects->Reset();
            Actor->VariationSeed=0;
            ++Step;
        }
        else if(Step>=9)
        {
            const FKey Keys[]={EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,EKeys::Six,EKeys::Seven,EKeys::Two};
            const TCHAR* Expected[]={TEXT("Snap"),TEXT("Snap"),TEXT("Smoulder"),TEXT("Shell58"),
                TEXT("Bomb25"),TEXT("Screen1"),nullptr,TEXT("Snap")};
            const int32 Index=(Step-9)/2;
            if(Index>=UE_ARRAY_COUNT(Keys))return true;
            const bool Press=Step%2==1;
            FInputKeyEventArgs Event;
            Event.Key=Keys[Index];
            Event.Event=Press?IE_Pressed:IE_Released;
            Event.InputDevice=INPUTDEVICEID_NONE;
            Event.ControllerId=0;
            Event.AmountDepressed=Press?1.f:0.f;
            Event.NumSamples=1;
            Event.DeltaTime=1.f/60.f;
            PC->InputKey(Event);
            ++Step;
            if(Press)return false;
            const bool Screen=Index==5 || Index==6;
            const TInlineComponentArray<UStaticMeshComponent*> Components(Actor);
            UMaterialInstanceDynamic* NowPlaying=nullptr;
            int32 Active=0;
            for(auto* Mesh:Components)
            {
                if(!Mesh->IsVisible())continue;
                auto* Instance=Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
                if(Instance && Instance->Parent && Instance->Parent->GetName()==(Screen?TEXT("M_ScreenSheet"):TEXT("M_BlastSheet")))
                {
                    ++Active;
                    NowPlaying=Instance;
                }
            }
            Test.TestEqual(FString::Printf(TEXT("Key %s selects exactly one effect"),*Keys[Index].ToString()),Active,1);
            if(!NowPlaying)return true;
            const auto* Color=NowPlaying->K2_GetTextureParameterValue(TEXT("ColorAtlas"));
            if(Expected[Index])
                Test.TestTrue(FString::Printf(TEXT("Key %s binds %s"),*Keys[Index].ToString(),Expected[Index]),
                    Color && Color->GetName()==FString::Printf(TEXT("T_Blast_%s_Color"),Expected[Index]));
            Test.TestTrue(TEXT("Correct payload size and screen mode"),
                Actor->bLargeBlast==(Index!=0) &&
                NowPlaying->K2_GetScalarParameterValue(TEXT("ScreenMode"))==(Screen?float(Index-4):0.f));
            if(Screen)Test.TestFalse(TEXT("Smoke has no blast flash or fragments"),HasFlash() || HasInstances());
            if(Index==7)
            {
                Actor->StopExplosion();
                Test.TestFalse(TEXT("Stop after mode switch clears flash and fragments"),HasFlash() || HasInstances());
                return true;
            }
        }
        return false;
    }

private:
    FAutomationTestBase& Test;
    TWeakObjectPtr<UCombatBlastVolume> FirstDomain;
    TWeakObjectPtr<UTexture> FirstTake;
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
