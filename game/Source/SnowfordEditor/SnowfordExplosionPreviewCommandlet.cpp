#include "SnowfordExplosionPreviewCommandlet.h"

#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Combat/CombatExplosion.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/Level.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "Snowford/SnowfordExplosionPreview.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogBuildExplosionPreview,Log,All);

namespace
{
const TCHAR* const LoopBlueprintPath=TEXT("/Game/Combat/FX/BP_ProceduralExplosion");
const TCHAR* const MapPath=TEXT("/Game/Combat/FX/L_SnowfordExplosionPreview");
const FVector Impact(4400.,1350.,8.);
constexpr double StageRadius=2600.;

bool SaveNewAsset(UObject* Asset,const FString& Filename)
{
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Filename),true);
    FAssetRegistryModule::AssetCreated(Asset);
    FSavePackageArgs Args;
    Args.TopLevelFlags=RF_Public|RF_Standalone;
    const bool bSaved=UPackage::SavePackage(Asset->GetOutermost(),Asset,*Filename,Args);
    if(bSaved)
    {
        UE_LOG(LogBuildExplosionPreview,Display,TEXT("Saved %s"),*Asset->GetPathName());
    }
    else
    {
        UE_LOG(LogBuildExplosionPreview,Error,TEXT("Could not save %s"),*Filename);
    }
    return bSaved;
}

bool CloseToImpact(const FBox& Bounds)
{
    const FVector Nearest=Bounds.GetClosestPointTo(Impact);
    return FVector::DistSquared2D(Nearest,Impact)<FMath::Square(StageRadius);
}

// The close-up only needs the original terrain and light. Nearby trees,
// power lines and houses would hide the impact or its crown.
int32 CopyScenery(UWorld& Target,UWorld& Source)
{
    int32 Count=0;
    for(AActor* Actor:Source.PersistentLevel->Actors)
    {
        if(!Actor || Actor->IsHidden() || !Actor->GetRootComponent())continue;
        auto* Root=Actor->GetRootComponent();
        Root->UpdateComponentToWorld();
        const bool bLight=Actor->IsA<ADirectionalLight>() || Actor->IsA<ASkyLight>() ||
            Actor->IsA<ASkyAtmosphere>() || Actor->IsA<AExponentialHeightFog>() || Actor->IsA<APostProcessVolume>();
        const auto* Mesh=Cast<UStaticMeshComponent>(Root);
        if(!bLight && !(Actor->IsA<AStaticMeshActor>() && Mesh && Mesh->GetStaticMesh() &&
            CloseToImpact(Mesh->GetStaticMesh()->GetBoundingBox().TransformBy(Root->GetComponentTransform()))))continue;
        if(!bLight)
        {
            const FString MeshName=Mesh->GetStaticMesh()->GetName();
            if(!MeshName.StartsWith(TEXT("SM_Valley_")) && !MeshName.StartsWith(TEXT("SM_Lane_")) &&
                !MeshName.StartsWith(TEXT("SM_Drift_")) && MeshName!=TEXT("SM_County"))continue;
        }
        FActorSpawnParameters Spawn;
        Spawn.Template=Actor;
        Spawn.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        if(auto* Copy=Target.SpawnActorAbsolute(Actor->GetClass(),Actor->GetActorTransform(),Spawn))
        {
            Copy->SetActorLabel(Actor->GetActorLabel());
            Copy->SetFolderPath(bLight?TEXT("Snowford lighting"):TEXT("Snowford scenery"));
            ++Count;
        }
    }
    return Count;
}
}

USnowfordExplosionPreviewCommandlet::USnowfordExplosionPreviewCommandlet()
{
    IsClient=false;
    IsServer=false;
    IsEditor=true;
    LogToConsole=true;
    ShowErrorCount=true;
}

int32 USnowfordExplosionPreviewCommandlet::Main(const FString& Params)
{
    const FString MapFile=FPackageName::LongPackageNameToFilename(MapPath,FPackageName::GetMapPackageExtension());
    const FString LoopBlueprintFile=FPackageName::LongPackageNameToFilename(LoopBlueprintPath,FPackageName::GetAssetPackageExtension());
    const FString LoopBlueprintName=FPackageName::GetShortName(LoopBlueprintPath);
    UBlueprint* LoopBlueprint=nullptr;
    if(IFileManager::Get().FileExists(*LoopBlueprintFile))
        LoopBlueprint=LoadObject<UBlueprint>(nullptr,*FString::Printf(TEXT("%s.%s"),LoopBlueprintPath,*LoopBlueprintName));
    else
        LoopBlueprint=FKismetEditorUtilities::CreateBlueprint(ACombatExplosion::StaticClass(),CreatePackage(LoopBlueprintPath),
            *LoopBlueprintName,BPTYPE_Normal,UBlueprint::StaticClass(),UBlueprintGeneratedClass::StaticClass());
    if(!LoopBlueprint || LoopBlueprint->Status==BS_Error || !LoopBlueprint->GeneratedClass ||
        !LoopBlueprint->GeneratedClass->IsChildOf(ACombatExplosion::StaticClass()))return 1;
    auto* LoopClass=CastChecked<UBlueprintGeneratedClass>(LoopBlueprint->GeneratedClass);
    auto* LoopDefaults=LoopClass->GetDefaultObject<ACombatExplosion>();
    LoopDefaults->bAutoPlay=true;
    LoopDefaults->bLoopPlayback=true;
    LoopDefaults->bVaryPlayback=true;
    LoopDefaults->VariationSeed=0;
    LoopDefaults->bPlaySound=false;
    LoopDefaults->AutoPlayDelay=.35f;
    LoopDefaults->SmokeWidthScale=1.f;
    LoopDefaults->SmokeRiseScale=.78f;
    LoopDefaults->SmokeDensityScale=1.36f;
    // A freshly compiled class cached its native defaults before the edits.
    // Refresh the copy list before spawning into this same process's world.
    LoopClass->UpdateCustomPropertyListForPostConstruction();
    LoopBlueprint->MarkPackageDirty();
    if(!SaveNewAsset(LoopBlueprint,LoopBlueprintFile))return 1;
    if(IFileManager::Get().FileExists(*MapFile) && !FParse::Param(*Params,TEXT("RebuildPreview")))
    {
        UE_LOG(LogBuildExplosionPreview,Display,TEXT("Keeping the existing %s"),MapPath);
        return 0;
    }

    auto* Source=LoadObject<UWorld>(nullptr,TEXT("/Game/Maps/Snowford/L_Snowford.L_Snowford"));
    if(!Source || !Source->PersistentLevel)return 1;
    const FString Name=FPackageName::GetShortName(MapPath);
    // Rebuild the entire generated package in memory. Keep the old map on disk
    // until SavePackage succeeds. Never merge a partial world into this one.
    if(FindPackage(nullptr,MapPath))
    {
        UE_LOG(LogBuildExplosionPreview,Error,TEXT("Preview package is already loaded"));
        return 1;
    }
    auto* PreviewPackage=CreatePackage(MapPath);
    PreviewPackage->MarkAsFullyLoaded();
    auto* World=UWorld::CreateWorld(EWorldType::Editor,false,*Name,PreviewPackage);
    World->SetFlags(RF_Public|RF_Standalone);
    World->GetWorldSettings()->DefaultGameMode=ASnowfordExplosionPreviewMode::StaticClass();
    World->GetWorldSettings()->bForceNoPrecomputedLighting=true;
    const int32 Scenery=CopyScenery(*World,*Source);
    const FVector Eye=Impact+FVector(-356.,-2630.,2140.);
    const FVector Target=Impact+FVector(66.,-28.,568.);
    const FRotator Angle=FRotationMatrix::MakeFromX(Target-Eye).Rotator();
    auto* Camera=World->SpawnActor<ACameraActor>(Eye,Angle);
    Camera->GetCameraComponent()->SetFieldOfView(27.2f);
    Camera->GetCameraComponent()->SetAspectRatio(1.f);
    Camera->GetCameraComponent()->bOverrideAspectRatioAxisConstraint=true;
    Camera->GetCameraComponent()->SetAspectRatioAxisConstraint(AspectRatio_MaintainYFOV);
    Camera->GetCameraComponent()->bConstrainAspectRatio=false;
    Camera->Tags.Add(TEXT("ExplosionPreviewCamera"));
    Camera->SetActorLabel(TEXT("Explosion review camera"));
    World->EditorViews[LVT_Perspective]=FLevelViewportInfo(Eye,Angle,DEFAULT_ORTHOZOOM);
    auto* Explosion=World->SpawnActor<ACombatExplosion>(LoopBlueprint->GeneratedClass,Impact,FRotator::ZeroRotator);
    if(!Explosion || !Explosion->bAutoPlay || !Explosion->bLoopPlayback || Explosion->bPlaySound ||
        Explosion->SmokeWidthScale!=LoopDefaults->SmokeWidthScale || Explosion->SmokeRiseScale!=LoopDefaults->SmokeRiseScale ||
        Explosion->SmokeDensityScale!=LoopDefaults->SmokeDensityScale)
    {
        UE_LOG(LogBuildExplosionPreview,Error,TEXT("Preview did not inherit the loop Blueprint defaults"));
        World->DestroyWorld(false);
        return 1;
    }
    Explosion->GroundColour=LoadObject<UTexture2D>(nullptr,TEXT("/Game/Maps/Snowford/Surfaces/T_AtlasVillage.T_AtlasVillage"));
    Explosion->Tags.Add(TEXT("ExplosionPreviewSubject"));
    Explosion->SetActorLabel(TEXT("Snowford explosion (Space to replay)"));

    FAssetCompilingManager::Get().FinishAllCompilation();
    const bool bSaved=Scenery>0 && Explosion->GroundColour && SaveNewAsset(World,MapFile);
    UE_LOG(LogBuildExplosionPreview,Display,TEXT("Preview contains %d scenery and lighting actors"),Scenery);
    World->DestroyWorld(false);
    return bSaved?0:1;
}
