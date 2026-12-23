#include "SnowfordExplosionPreviewCommandlet.h"

#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Combat/CombatExplosion.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/Level.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "Snowford/SnowfordExplosionPreview.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogBuildExplosionPreview,Log,All);

namespace
{
const TCHAR* const BlueprintPath=TEXT("/Game/Combat/FX/BP_SnowfordExplosion");
const TCHAR* const MapPath=TEXT("/Game/Combat/FX/L_SnowfordExplosionPreview");
const FVector Impact(4200.,850.,6.2);
constexpr double StageRadius=9100.;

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

// The original foliage actors keep all their transforms on a single component.
// Copy only the instances visible from the review camera into the small map.
bool CopyFoliage(UWorld& Target,UInstancedStaticMeshComponent& Source,const AActor& SourceActor)
{
    TArray<FTransform> Transforms;
    for(int32 Index=0;Index<Source.GetInstanceCount();++Index)
    {
        FTransform Instance;
        if(Source.GetInstanceTransform(Index,Instance,true) &&
            FVector::DistSquared2D(Instance.GetLocation(),Impact)<FMath::Square(StageRadius))
            Transforms.Add(Instance);
    }
    if(Transforms.IsEmpty())return false;
    auto* Actor=Target.SpawnActor<AActor>();
    auto* Mesh=NewObject<UInstancedStaticMeshComponent>(Actor,TEXT("Stand"),RF_Transactional);
    Actor->AddInstanceComponent(Mesh);
    Actor->SetRootComponent(Mesh);
    Mesh->SetMobility(EComponentMobility::Static);
    Mesh->SetStaticMesh(Source.GetStaticMesh());
    Mesh->SetCollisionProfileName(Source.GetCollisionProfileName());
    Mesh->SetCastShadow(Source.CastShadow);
    Mesh->SetVisibleInRayTracing(Source.bVisibleInRayTracing);
    Mesh->SetAffectDistanceFieldLighting(Source.bAffectDistanceFieldLighting);
    Mesh->SetCullDistances(Source.InstanceStartCullDistance,Source.InstanceEndCullDistance);
    Mesh->SetWorldPositionOffsetDisableDistance(Source.WorldPositionOffsetDisableDistance);
    Mesh->AddInstances(Transforms,false,false,false);
    Mesh->RegisterComponent();
    Actor->SetActorLabel(SourceActor.GetActorLabel());
    Actor->SetFolderPath(TEXT("Snowford scenery"));
    return true;
}

int32 CopyScenery(UWorld& Target,UWorld& Source)
{
    int32 Count=0;
    for(AActor* Actor:Source.PersistentLevel->Actors)
    {
        if(!Actor || Actor->IsHidden() || !Actor->GetRootComponent())continue;
        auto* Root=Actor->GetRootComponent();
        Root->UpdateComponentToWorld();
        if(auto* Foliage=Cast<UInstancedStaticMeshComponent>(Root))
        {
            if(Foliage->GetStaticMesh() && CopyFoliage(Target,*Foliage,*Actor))++Count;
            continue;
        }
        const bool bLight=Actor->IsA<ADirectionalLight>() || Actor->IsA<ASkyLight>() ||
            Actor->IsA<ASkyAtmosphere>() || Actor->IsA<AExponentialHeightFog>() || Actor->IsA<APostProcessVolume>();
        const auto* Mesh=Cast<UStaticMeshComponent>(Root);
        if(!bLight && !(Actor->IsA<AStaticMeshActor>() && Mesh && Mesh->GetStaticMesh() &&
            CloseToImpact(Mesh->GetStaticMesh()->GetBoundingBox().TransformBy(Root->GetComponentTransform()))))continue;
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

int32 USnowfordExplosionPreviewCommandlet::Main(const FString&)
{
    const FString BlueprintFile=FPackageName::LongPackageNameToFilename(BlueprintPath,FPackageName::GetAssetPackageExtension());
    const FString MapFile=FPackageName::LongPackageNameToFilename(MapPath,FPackageName::GetMapPackageExtension());
    const FString BlueprintName=FPackageName::GetShortName(BlueprintPath);
    UBlueprint* Blueprint=nullptr;
    if(IFileManager::Get().FileExists(*BlueprintFile))
        Blueprint=LoadObject<UBlueprint>(nullptr,*FString::Printf(TEXT("%s.%s"),BlueprintPath,*BlueprintName));
    else
    {
        Blueprint=FKismetEditorUtilities::CreateBlueprint(ACombatExplosion::StaticClass(),CreatePackage(BlueprintPath),
            *BlueprintName,BPTYPE_Normal,UBlueprint::StaticClass(),UBlueprintGeneratedClass::StaticClass());
        if(!Blueprint || Blueprint->Status==BS_Error || !Blueprint->GeneratedClass)return 1;
        auto* Defaults=Blueprint->GeneratedClass->GetDefaultObject<ACombatExplosion>();
        Defaults->SmokeWidthScale=.70f;
        Defaults->SmokeRiseScale=.74f;
        Defaults->SmokeDensityScale=1.36f;
        if(!SaveNewAsset(Blueprint,BlueprintFile))return 1;
    }
    if(!Blueprint || !Blueprint->GeneratedClass || !Blueprint->GeneratedClass->IsChildOf(ACombatExplosion::StaticClass()))return 1;
    if(IFileManager::Get().FileExists(*MapFile))
    {
        UE_LOG(LogBuildExplosionPreview,Display,TEXT("Keeping the existing %s"),MapPath);
        return 0;
    }

    auto* Source=LoadObject<UWorld>(nullptr,TEXT("/Game/Maps/Snowford/L_Snowford.L_Snowford"));
    if(!Source || !Source->PersistentLevel)return 1;
    const FString Name=FPackageName::GetShortName(MapPath);
    auto* World=UWorld::CreateWorld(EWorldType::Editor,false,*Name,CreatePackage(MapPath));
    World->SetFlags(RF_Public|RF_Standalone);
    World->GetWorldSettings()->DefaultGameMode=ASnowfordExplosionPreviewMode::StaticClass();
    World->GetWorldSettings()->bForceNoPrecomputedLighting=true;
    const int32 Scenery=CopyScenery(*World,*Source);
    const FRotator Angle(-38.,70.,0.);
    const FVector Eye=Impact+FVector(170.,-120.,860.)-Angle.Vector()*4050.;
    auto* Camera=World->SpawnActor<ACameraActor>(Eye,Angle);
    Camera->GetCameraComponent()->SetFieldOfView(62.f);
    Camera->GetCameraComponent()->bConstrainAspectRatio=false;
    Camera->Tags.Add(TEXT("ExplosionPreviewCamera"));
    Camera->SetActorLabel(TEXT("Explosion review camera"));
    World->EditorViews[LVT_Perspective]=FLevelViewportInfo(Eye,Angle,DEFAULT_ORTHOZOOM);
    auto* Explosion=World->SpawnActor<ACombatExplosion>(Blueprint->GeneratedClass,Impact,FRotator::ZeroRotator);
    Explosion->Tags.Add(TEXT("ExplosionPreviewSubject"));
    Explosion->SetActorLabel(TEXT("Snowford explosion (Space to replay)"));
    Explosion->bAutoPlay=true;
    Explosion->GroundColour=LoadObject<UTexture2D>(nullptr,TEXT("/Game/Maps/Snowford/Surfaces/T_AtlasVillage.T_AtlasVillage"));
    FAssetCompilingManager::Get().FinishAllCompilation();
    const bool bSaved=Scenery>0 && Explosion->GroundColour && SaveNewAsset(World,MapFile);
    UE_LOG(LogBuildExplosionPreview,Display,TEXT("Preview contains %d scenery and lighting actors"),Scenery);
    World->DestroyWorld(false);
    return bSaved?0:1;
}
