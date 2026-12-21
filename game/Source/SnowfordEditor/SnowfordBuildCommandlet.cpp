#include "SnowfordBuildCommandlet.h"

#include "Snowford/SnowfordMode.h"
#include "Combat/CombatGround.h"
#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/BookMark.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Level.h"
#include "Engine/RectLight.h"
#include "Components/RectLightComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GameFramework/PlayerStart.h"
#include "Json.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Misc/PackageName.h"
#include "MeshDescription.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshAttributes.h"
#include "UObject/SavePackage.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, SnowfordEditor)
DEFINE_LOG_CATEGORY_STATIC(LogSnowford, Log, All);

namespace Snowford
{
using FJson = TSharedPtr<FJsonObject>;
using FList = TArray<TSharedPtr<FJsonValue>>;
static const FString Root = TEXT("/Game/Maps/Snowford/");
static const FString Map = TEXT("L_Snowford");

static FVector Vec(const FList& V, int32 I = 0)
{
    return FVector(V[I]->AsNumber(), V[I+1]->AsNumber(), V[I+2]->AsNumber());
}

static UPackage* Package(const FString& Path)
{
    UPackage* Pkg = CreatePackage(*(Root+Path));
    Pkg->MarkAsFullyLoaded();
    return Pkg;
}

static void Save(UObject* Asset, bool bMap = false, bool bExisting = false)
{
    UPackage* Pkg = Asset->GetOutermost();
    const FString Path = FPackageName::LongPackageNameToFilename(Pkg->GetName(), bMap
        ? FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension());
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    Args.SaveFlags = SAVE_NoError;
    if (!bExisting) FAssetRegistryModule::AssetCreated(Asset);
    if (!UPackage::SavePackage(Pkg, Asset, *Path, Args))
        UE_LOG(LogSnowford, Fatal, TEXT("Could not save %s"), *Path);
}

template<class T>
T* Node(UMaterial* M, int32 X, int32 Y)
{
    T* E = NewObject<T>(M);
    M->GetExpressionCollection().AddExpression(E);
    E->MaterialExpressionEditorX = X;
    E->MaterialExpressionEditorY = Y;
    return E;
}

// Capture only authored outdoor substrates, never roofs, doorsteps, walls or
// vehicles. A regenerated atlas is self-contained in a single cooked asset.
static int32 BakeGeometry(bool Fracture)
{
    const FString Name=Fracture?TEXT("DA_Fracture"):TEXT("DA_ImpactGround");
    const FString AssetPath=TEXT("Geometry/")+Name;
    auto* Data=LoadObject<UCombatGroundData>(nullptr,*(Root+AssetPath+TEXT(".")+Name),nullptr,LOAD_NoWarn);
    const bool Existing=Data!=nullptr;
    if(!Data)Data=NewObject<UCombatGroundData>(Package(AssetPath),*Name,RF_Public|RF_Standalone);
    Data->Sources.Reset();
    TArray<FString> Files;
    const FString Dir=FPaths::ProjectContentDir()/TEXT("Maps/Snowford/Geometry");
    IFileManager::Get().FindFilesRecursive(Files,*Dir,TEXT("SM_*.uasset"),true,false);
    Files.Sort();
    int64 Bytes=0;
    int32 Cells=0;
    for(const auto& File:Files)
    {
        const FString Key=FPaths::GetBaseFilename(File);
        EImpactGround Ground=EImpactGround::None;
        if(Key==TEXT("SM_County") || Key.StartsWith(TEXT("SM_Lane_")) || Key==TEXT("SM_Square") ||
            Key==TEXT("SM_Curbs"))Ground=EImpactGround::Pavement;
        if(Key.StartsWith(TEXT("SM_Valley_")) || Key.StartsWith(TEXT("SM_Track_")) ||
            Key.StartsWith(TEXT("SM_Access")))Ground=EImpactGround::Soil;
        if(Key.StartsWith(TEXT("SM_Drift_")) || Key==TEXT("SM_Trampled") ||
            Key==TEXT("SM_Bootprints") || Key==TEXT("SM_Footings"))Ground=EImpactGround::Dressing;
        if(Fracture)
        {
            // Every attached mesh uses the same source atlas. Soil and road
            // surfaces are already streamed through the separate crater atlas.
            if(Ground!=EImpactGround::None || Key==TEXT("SM_Horizon") || Key==TEXT("SM_RimeCreek"))
                continue;
            Ground=EImpactGround::None;
        }
        else if(Ground==EImpactGround::None)continue;
        FString PackageName;
        if(!FPackageName::TryConvertFilenameToLongPackageName(File,PackageName))return 1;
        auto* Mesh=LoadObject<UStaticMesh>(nullptr,*(PackageName+TEXT(".")+Key));
        FAssetCompilingManager::Get().FinishAllCompilation();
        if(!Data->Bake(Mesh,Ground))
        {
            UE_LOG(LogSnowford,Error,TEXT("Unable to bake ground from %s"),*Key);
            return 1;
        }
        for(const auto& Cell:Data->Sources.FindChecked(Mesh->GetFName()).Cells)
        {
            ++Cells;
            Bytes+=Cell.Packed.Num();
        }
    }
    if(Fracture)
    {
        if(!Data->Sources.Contains(FName(TEXT("SM_CountyHall_L1"))) ||
           !Data->Sources.Contains(FName(TEXT("SM_House_00_L1"))))return 1;
    }
    else if(!Data->Sources.Contains(FName(TEXT("SM_County"))) || !Data->Sources.Contains(FName(TEXT("SM_Valley_33"))))return 1;
    Data->MarkPackageDirty();
    Save(Data,false,Existing);
    UE_LOG(LogSnowford,Display,TEXT("GroundFX baked %d meshes %d cells %.1f MiB"),Data->Sources.Num(),Cells,Bytes/1048576.);
    return 0;
}

struct FBuild
{
    FString Dir = FPaths::ProjectSavedDir()/TEXT("Snowford");
    TMap<FString,UTexture2D*> Textures;
    TMap<FString,UMaterial*> Materials;
    TSet<FString> NaniteMaterials;
    TMap<FString,UStaticMesh*> Meshes;
    TMap<FString,FJson> MeshOptions;
    UWorld* World = nullptr;
    FString Only;
    bool Reuse(const FString& Part) const
    {
        return !Only.IsEmpty() && !Only.Contains(Part);
    }

    void Texture(const FJson& D,bool bRefresh=false)
    {
        const FString Key = D->GetStringField(TEXT("key"));
        const FString Name = TEXT("T_")+Key;
        const FString Path = TEXT("Surfaces/")+Name;
        if (Reuse(TEXT("textures")))
        {
            if (auto* T = LoadObject<UTexture2D>(nullptr,*(Root+Path+TEXT(".")+Name)))
            {
                Textures.Add(Key,T);
                return;
            }
        }
        UTexture2D* T = bRefresh ? LoadObject<UTexture2D>(nullptr,*(Root+Path+TEXT(".")+Name))
            : NewObject<UTexture2D>(Package(Path), *Name, RF_Public|RF_Standalone);
        if(!T)UE_LOG(LogSnowford,Fatal,TEXT("Missing winter surface %s"),*Name);
        if(bRefresh)T->PreEditChange(nullptr);
        const int32 W = D->GetIntegerField(TEXT("w")), H = D->GetIntegerField(TEXT("h"));
        TArray<uint8> Raw;
        if (!FFileHelper::LoadFileToArray(Raw, *(Dir/(Key+TEXT(".bgra")))) || Raw.Num()!=W*H*4)
            UE_LOG(LogSnowford,Fatal,TEXT("Missing surface %s"),*Key);
        T->Source.Init(W,H,1,1,TSF_BGRA8,Raw.GetData());
        const bool bNormal = D->GetBoolField(TEXT("normal"));
        T->SRGB = !bNormal;
        T->CompressionSettings = bNormal ? TC_Normalmap : TC_Default;
        T->LODGroup = bNormal ? TEXTUREGROUP_WorldNormalMap : TEXTUREGROUP_World;
        T->MipGenSettings = bNormal ? TMGS_SimpleAverage : TMGS_Sharpen2;
        if (Key.StartsWith(TEXT("Atlas")))
        {
            T->AddressX = TA_Clamp;
            T->AddressY = TA_Clamp;
            T->NeverStream = true;
        }
        T->PostEditChange();
        Save(T,false,bRefresh);
        Textures.Add(Key,T);
    }

    void Material(const FJson& D)
    {
        const FString Key = D->GetStringField(TEXT("key"));
        const FString Name = TEXT("M_")+Key;
        const FString Path = TEXT("Materials/")+Name;
        if (Reuse(TEXT("materials")) && !(Only.Contains(TEXT("HarvestGrass")) && D->HasField(TEXT("wind"))))
        {
            if (auto* Mat = LoadObject<UMaterial>(nullptr,*(Root+Path+TEXT(".")+Name)))
            {
                Materials.Add(Key,Mat);
                return;
            }
        }
        UMaterial* M = NewObject<UMaterial>(Package(Path),*Name,RF_Public|RF_Standalone);
        M->PreEditChange(nullptr);
        M->TwoSided = D->GetBoolField(TEXT("two"));
        if (NaniteMaterials.Contains(Key)) M->SetUsageByFlag(MATUSAGE_Nanite,true);
        if (D->GetBoolField(TEXT("instanced"))) M->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes,true);
        auto* Data = M->GetEditorOnlyData();
        auto* Tint = Node<UMaterialExpressionVertexColor>(M,-1000,-440);
        UMaterialExpression* Base = Tint;
        auto Sample = [&](FString Field,int32 Y, bool bNormal = false)
        {
            UMaterialExpressionTextureSample* S = Node<UMaterialExpressionTextureSample>(M,-1040,Y);
            S->Texture = Textures.FindChecked(D->GetStringField(Field));
            S->SamplerType = bNormal ? SAMPLERTYPE_Normal : SAMPLERTYPE_Color;
            return S;
        };
        auto Times = [M](UMaterialExpression* A, UMaterialExpression* B, int32 X, int32 Y)
        {
            auto* Product = Node<UMaterialExpressionMultiply>(M,X,Y);
            Product->A.Connect(0,A);
            Product->B.Connect(0,B);
            return Product;
        };
        if (D->HasField(TEXT("color")))
        {
            auto* Color = Sample(TEXT("color"),-200);
            Base = Times(Tint,Color,-670,-280);
            if (D->GetBoolField(TEXT("mask")))
            {
                M->BlendMode = BLEND_Masked;
                M->OpacityMaskClipValue = 0.34f;
                Data->OpacityMask.Connect(4,Color);
            }
        }
        if (D->HasField(TEXT("macro")))
        {
            auto* Macro = Sample(TEXT("macro"),80);
            auto* UV = Node<UMaterialExpressionTextureCoordinate>(M,-1320,100);
            UV->CoordinateIndex=1;
            Macro->Coordinates.Connect(0,UV);
            Base = Times(Base,Macro,-440,-180);
        }
        if (D->HasField(TEXT("normal")))
            Data->Normal.Connect(0,Sample(TEXT("normal"),390,true));
        auto* Rough = Node<UMaterialExpressionConstant>(M,-340,160);
        Rough->R = D->GetNumberField(TEXT("rough"));
        Data->Roughness.Connect(0,Rough);
        if (D->HasField(TEXT("glow")))
        {
            auto* K = Node<UMaterialExpressionConstant>(M,-500,-510);
            K->R = D->GetNumberField(TEXT("glow"));
            Data->EmissiveColor.Connect(0,Times(Base,K,-250,-390));
        }
        if (D->HasField(TEXT("wind")))
        {
            // UV1 stores bending compliance (centimetres) and phase, shared by each cross section.
            // The world-space field transports gusts between clumps. Roots have zero weight.
            auto* UV = Node<UMaterialExpressionTextureCoordinate>(M,-1330,670);
            UV->CoordinateIndex=1;
            auto* P = Node<UMaterialExpressionWorldPosition>(M,-1330,850);
            P->WorldPositionShaderOffset=WPT_ExcludeAllShaderOffsets;
            auto* Time = Node<UMaterialExpressionTime>(M,-1330,1070);
            auto* Breeze = Node<UMaterialExpressionCustom>(M,-900,700);
            Breeze->Description = TEXT("Field wind - anchored stems");
            Breeze->OutputType = CMOT_Float3;
            Breeze->Inputs.SetNum(3);
            Breeze->Inputs[0].InputName=TEXT("Bend");
            Breeze->Inputs[0].Input.Connect(0,UV);
            Breeze->Inputs[1].InputName=TEXT("Coord");
            Breeze->Inputs[1].Input.Connect(0,P);
            Breeze->Inputs[2].InputName=TEXT("Seconds");
            Breeze->Inputs[2].Input.Connect(0,Time);
            Breeze->Code = TEXT(
                "float2 q = Coord.xy * 0.01;\n"
                "float drift = dot(q,float2(0.71,-0.32)) - 1.85*Seconds;\n"
                "float gust = 0.58+0.27*sin(drift)+0.15*sin(dot(q,float2(.28,.48))-1.03*Seconds);\n"
                "float flex = .24+.47*sin(drift*1.71+Bend.y*.24)+.16*sin(drift*3.93+Bend.y);\n"
                "float side = .16*sin(2.52*Seconds+q.y*.77+Bend.y*.23);\n"
                "return Bend.x*gust*float3(flex,side-.31*flex,-.047*flex*flex);");
            Data->WorldPositionOffset.Connect(0,Breeze);
            M->MaxWorldPositionOffsetDisplacement = 10.f;
            M->DitheredLODTransition = true;
        }
        Data->BaseColor.Connect(0,Base);
        M->PostEditChange();
        Save(M);
        Materials.Add(Key,M);
    }

    // All positions and UVs are authored in metres. Normals are supplied per corner.
    struct FCorner
    {
        FVector3f P, N;
        FVector2f UV, Macro;
        uint8 R,G,B,A;
    };
    static_assert(sizeof(FCorner)==44);

    static bool UsesNanite(const FJson& D)
    {
        // The small field clumps have authored LODs, wind weights and cull distances.
        // Keep the masked tree crowns on their existing render path as well.
        const FString Group=D->GetStringField(TEXT("group"));
        return D->GetBoolField(TEXT("nanite")) ||
            (D->GetBoolField(TEXT("shadow")) && !D->HasField(TEXT("lods")) &&
             Group!=TEXT("Groves") && Group!=TEXT("HarvestGrass"));
    }

    static void ConfigureNanite(UStaticMesh* S)
    {
        auto& N=S->GetNaniteSettings();
        N.bEnabled=true;
        N.bExplicitTangents=true;
        // The CPU collision representation is also the source for door clearances,
        // the visibility graph and cover discovery. Keep the original triangles.
        N.GenerateFallback=ENaniteGenerateFallback::Enabled;
        N.FallbackTarget=ENaniteFallbackTarget::PercentTriangles;
        N.FallbackPercentTriangles=1.f;
        N.FallbackRelativeError=0.f;
        // One shared sub-millimetre position grid at the road/terrain seams.
        N.PositionPrecision=4;
    }

    void CollectNaniteMaterials(const FJson& Data)
    {
        for(const auto& Entry:Data->GetArrayField(TEXT("meshes")))
        {
            const auto D=Entry->AsObject();
            if(UsesNanite(D))
                for(const auto& MaterialKey:D->GetArrayField(TEXT("materials")))
                    NaniteMaterials.Add(MaterialKey->AsString());
        }
    }

    // Upgrade the existing assets in place. Preserve all material graphs and actor transforms.
    int32 UpgradeShadows(const FJson& Data)
    {
        int32 ChangedMaterials=0;
        for(const FString& Key:NaniteMaterials)
        {
            const FString Name=TEXT("M_")+Key;
            const FString Path=Root+TEXT("Materials/")+Name;
            auto* M=LoadObject<UMaterial>(nullptr,*(Path+TEXT(".")+Name));
            if(!M)
            {
                UE_LOG(LogSnowford,Error,TEXT("Missing Nanite material %s"),*Path);
                return 1;
            }
            if(M->GetUsageByFlag(MATUSAGE_Nanite)) continue;
            M->PreEditChange(nullptr);
            M->SetUsageByFlag(MATUSAGE_Nanite,true);
            M->PostEditChange();
            Save(M,false,true);
            ++ChangedMaterials;
        }
        TArray<UStaticMesh*> Pending;
        int32 Eligible=0;
        for(const auto& Entry:Data->GetArrayField(TEXT("meshes")))
        {
            const auto D=Entry->AsObject();
            if(!UsesNanite(D)) continue;
            ++Eligible;
            const FString Name=TEXT("SM_")+D->GetStringField(TEXT("key"));
            const FString Path=Root+TEXT("Geometry/")+D->GetStringField(TEXT("group"))+TEXT("/")+Name;
            auto* S=LoadObject<UStaticMesh>(nullptr,*(Path+TEXT(".")+Name));
            if(!S || !S->IsMeshDescriptionValid(0))
            {
                UE_LOG(LogSnowford,Error,TEXT("Missing source mesh %s"),*Path);
                return 1;
            }
            if(S->GetNaniteSettings().bEnabled)continue;
            Pending.Add(S);
        }
        FAssetCompilingManager::Get().FinishAllCompilation();
        for(UStaticMesh* S:Pending) ConfigureNanite(S);
        if(!Pending.IsEmpty()) UStaticMesh::BatchBuild(Pending,true);
        FAssetCompilingManager::Get().FinishAllCompilation();
        for(UStaticMesh* S:Pending)
        {
            if(!S->HasValidNaniteData())
            {
                UE_LOG(LogSnowford,Error,TEXT("Nanite build failed for %s"),*S->GetName());
                return 1;
            }
        }
        for(UStaticMesh* S:Pending) Save(S,false,true);
        UE_LOG(LogSnowford,Display,TEXT("Snowford Nanite upgraded %d of %d shadow assets, %d of %d materials"),
            Pending.Num(),Eligible,ChangedMaterials,NaniteMaterials.Num());
        return 0;
    }

    UStaticMesh* Mesh(const FJson& D)
    {
        const FString Key = D->GetStringField(TEXT("key"));
        const FString Name = TEXT("SM_")+Key;
        const FString Group = D->GetStringField(TEXT("group"));
        const FString Path = TEXT("Geometry/")+Group+TEXT("/")+Name;
        MeshOptions.Add(Key,D);
        if (Reuse(TEXT("meshes")) && Reuse(Group))
        {
            if (auto* Loaded = LoadObject<UStaticMesh>(nullptr,*(Root+Path+TEXT(".")+Name)))
            {
                Meshes.Add(Key,Loaded);
                return nullptr;
            }
        }
        auto* S = NewObject<UStaticMesh>(Package(Path), *Name, RF_Public|RF_Standalone);
        S->InitResources();
        S->SetLightingGuid();
        if(UsesNanite(D)) ConfigureNanite(S);
        S->bSupportRayTracing = D->GetBoolField(TEXT("rt"));
        ImportLod(S,D,D,0);
        if (D->HasField(TEXT("lods")))
        {
            S->SetAutoComputeLODScreenSize(false);
            int32 Level = 1;
            for (const auto& Lod : D->GetArrayField(TEXT("lods"))) ImportLod(S,D,Lod->AsObject(),Level++);
        }
        S->CreateBodySetup();
        S->GetBodySetup()->CollisionTraceFlag = D->GetBoolField(TEXT("collision")) ? CTF_UseComplexAsSimple : CTF_UseSimpleAsComplex;
        S->GetBodySetup()->bDoubleSidedGeometry = true;
        Meshes.Add(Key,S);
        return S;
    }

    void ImportLod(UStaticMesh* S,const FJson& D,const FJson& Part,int32 Level)
    {
        const FString Key = Part->GetStringField(TEXT("key"));
        TArray<uint8> Bytes;
        const int32 NV = Part->GetIntegerField(TEXT("nv")), NT = Part->GetIntegerField(TEXT("nt"));
        if (!FFileHelper::LoadFileToArray(Bytes, *(Dir/(Key+TEXT(".mesh")))) || Bytes.Num()!=NV*44+NT*16)
            UE_LOG(LogSnowford,Fatal,TEXT("Invalid geometry %s"),*Key);
        const FCorner* V = reinterpret_cast<const FCorner*>(Bytes.GetData());
        const uint32* F = reinterpret_cast<const uint32*>(Bytes.GetData()+44*NV);
        FStaticMeshSourceModel& Src = S->AddSourceModel();
        if (D->HasField(TEXT("lods")))
        {
            Src.ScreenSize.Default = Level == 0 ? 1.f : float(Part->GetNumberField(TEXT("screen")));
            Src.ReductionSettings.BaseLODModel = Level;
            Src.ReductionSettings.PercentTriangles = 1.f;
            Src.ReductionSettings.PercentVertices = 1.f;
        }
        auto& Build = Src.BuildSettings;
        Build.bGenerateLightmapUVs = false;
        Build.bUseFullPrecisionUVs = true;
        Build.bRecomputeNormals = false;
        Build.bRecomputeTangents = true;
        Build.bUseMikkTSpace = true;
        Build.bRemoveDegenerates = true;
        Build.DistanceFieldResolutionScale = D->GetNumberField(TEXT("df"));

        FMeshDescription Desc;
        FStaticMeshAttributes Attr(Desc);
        Attr.Register();
        auto P = Attr.GetVertexPositions();
        auto N = Attr.GetVertexInstanceNormals();
        auto C = Attr.GetVertexInstanceColors();
        auto UV = Attr.GetVertexInstanceUVs();
        const bool bAtlas = D->GetBoolField(TEXT("atlas"));
        UV.SetNumChannels(bAtlas?2:1);
        auto Names = Attr.GetPolygonGroupMaterialSlotNames();
        TArray<FPolygonGroupID> Slots;
        for (auto& Mat : D->GetArrayField(TEXT("materials")))
        {
            FString K = Mat->AsString();
            const FName Slot(*K);
            if (Level == 0) S->GetStaticMaterials().Add(FStaticMaterial(Materials.FindChecked(K),Slot,Slot));
            FPolygonGroupID ID = Desc.CreatePolygonGroup();
            Names[ID]=Slot;
            Slots.Add(ID);
        }
        Desc.ReserveNewVertices(NV);
        Desc.ReserveNewVertexInstances(NT*3);
        Desc.ReserveNewTriangles(NT);
        Desc.ReserveNewPolygons(NT);
        Desc.ReserveNewEdges(NT*2);
        for (int32 I=0; I<NV; ++I) P[Desc.CreateVertex()] = V[I].P * 100.f;
        for (int32 I=0; I<NT; ++I)
        {
            FVertexInstanceID Corners[3];
            for (int32 J=0; J<3; ++J)
            {
                const int32 Index = F[I*4+(J==0?0:3-J)];
                const FCorner& X = V[Index];
                const FVertexInstanceID ID=Desc.CreateVertexInstance(FVertexID(Index));
                Corners[J]=ID;
                N[ID]=X.N;
                C[ID]=FVector4f(FLinearColor::FromSRGBColor(FColor(X.R,X.G,X.B,X.A)));
                UV.Set(ID,0,X.UV);
                if (bAtlas) UV.Set(ID,1,X.Macro);
            }
            Desc.CreateTriangle(Slots[F[I*4+3]],Corners);
        }
        S->CreateMeshDescription(Level, MoveTemp(Desc));
        S->CommitMeshDescription(Level);
    }

    void Label(AActor* Actor, const FString& Folder, const FString& Name)
    {
        Actor->SetActorLabel(Name,false);
        Actor->SetFolderPath(*Folder);
    }

    void Place(const FJson& D)
    {
        const FString Key = D->GetStringField(TEXT("mesh"));
        UStaticMesh* Shape = Meshes.FindChecked(Key);
        const FJson& Options = MeshOptions.FindChecked(Key);
        const auto& Transforms = D->GetArrayField(TEXT("transforms"));
        auto ReadTransform = [](const FList& V) {
            return FTransform(FRotator(V[7]->AsNumber(),V[3]->AsNumber(),V[8]->AsNumber()),
                Vec(V)*100., Vec(V,4));
        };
        AActor* Actor;
        UStaticMeshComponent* Comp;
        if (D->GetBoolField(TEXT("instance")))
        {
            Actor=World->SpawnActor<AActor>();
            auto* ISM = NewObject<UInstancedStaticMeshComponent>(Actor,TEXT("Stand"),RF_Transactional);
            Actor->AddInstanceComponent(ISM);
            Actor->SetRootComponent(ISM);
            ISM->SetMobility(EComponentMobility::Static);
            ISM->SetStaticMesh(Shape);
            ISM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            const float Cull = D->GetNumberField(TEXT("cull")) * 100.;
            if (Cull>0) ISM->SetCullDistances(int32(Cull*.88f),int32(Cull));
            TArray<FTransform> TS;
            TS.Reserve(Transforms.Num());
            for (const auto& V : Transforms) TS.Add(ReadTransform(V->AsArray()));
            ISM->AddInstances(TS, false, false, false);
            ISM->RegisterComponent();
            Comp = ISM;
        }
        else
        {
            auto* SMA = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),ReadTransform(Transforms[0]->AsArray()));
            Actor=SMA;
            Comp=SMA->GetStaticMeshComponent();
            Comp->SetStaticMesh(Shape);
            Comp->SetCullDistance(D->GetNumberField(TEXT("cull"))*100.);
        }
        Label(Actor,D->GetStringField(TEXT("folder")),D->GetStringField(TEXT("label")));
        if (D->HasField(TEXT("tag"))) Actor->Tags.Add(*D->GetStringField(TEXT("tag")));
        Comp->SetCastShadow(Options->GetBoolField(TEXT("shadow")));
        if (Options->HasField(TEXT("lods"))) Comp->SetWorldPositionOffsetDisableDistance(5400);
        if (Options->GetBoolField(TEXT("collision")))
            Comp->SetCollisionProfileName(TEXT("BlockAll"));
        else
            Comp->SetCollisionProfileName(TEXT("NoCollision"));
        if (!Options->GetBoolField(TEXT("rt"))) Comp->SetVisibleInRayTracing(false);
        if (Options->GetNumberField(TEXT("df"))<=0.) Comp->SetAffectDistanceFieldLighting(false);
    }

    void Light(const FJson& L)
    {
        const FString Lighting(TEXT("01 Winter light"));
        auto* Sun = World->SpawnActor<ADirectionalLight>(FVector(-4000.,3000.,11800.),
            FRotator(-L->GetNumberField(TEXT("elevation")),L->GetNumberField(TEXT("bearing")),0));
        Label(Sun,Lighting,TEXT("Low winter sun"));
        auto* Air = World->SpawnActor<ASkyAtmosphere>(FVector(-4100.,3000.,11800.),FRotator::ZeroRotator);
        Label(Air,Lighting,TEXT("Cold clear sky"));
        auto* Sky = World->SpawnActor<ASkyLight>(FVector(-4200.,3000.,11800.),FRotator::ZeroRotator);
        Label(Sky,Lighting,TEXT("Snow bounce and skylight"));
        auto* Mist = World->SpawnActor<AExponentialHeightFog>(FVector(-4300.,3000.,0.),FRotator::ZeroRotator);
        Label(Mist,Lighting,TEXT("Valley haze"));
        auto* Volume = World->SpawnActor<APostProcessVolume>(FVector(-4450.,3000.,11800.),FRotator::ZeroRotator);
        Label(Volume,Lighting,TEXT("Snow exposure"));
        WinterLight(L,Sun,Sky,Mist,Volume);
        HallBounce();
    }

    void HallBounce()
    {
        // Match the first-floor rooms and the narrow east-west corridor. A broad,
        // short-range emitter approximates ceiling bounce in the cutaway view.
        for(int Side:{-1,1})
        {
            for(int Bay:{0,1})
            {
                for(int Row:{-1,0,1})
                {
                    const bool Corridor=Row==0;
                    const FVector Location(300.+Side*(Bay?1190.:497.),-1800.+Row*361.,320.);
                    const FString Name=FString::Printf(TEXT("Hall bounce %s %d %d"),
                        Side<0?TEXT("west"):TEXT("east"),Bay+1,Row+2);
                    ARectLight* LightActor=nullptr;
                    for(AActor* Candidate:World->PersistentLevel->Actors)
                        if(Candidate && Candidate->GetActorLabel()==Name)
                        {
                            LightActor=Cast<ARectLight>(Candidate);
                            break;
                        }
                    if(!LightActor)
                    {
                        FActorSpawnParameters Spawn;
                        Spawn.OverrideLevel=World->PersistentLevel;
                        LightActor=World->SpawnActor<ARectLight>(Location,FRotator(-90.,90.,0.),Spawn);
                        if(!LightActor)continue;
                        Label(LightActor,TEXT("01 Winter light"),Name);
                    }
                    auto* Light=CastChecked<URectLightComponent>(LightActor->GetLightComponent());
                    Light->SetMobility(EComponentMobility::Movable);
                    Light->SetRelativeLocationAndRotation(Location,FRotator(-90.,90.,0.));
                    Light->SetIntensityUnits(ELightUnits::Lumens);
                    Light->SetIntensity(Corridor?79.f:68.f);
                    Light->SetLightColor(Corridor?FLinearColor(1.f,.92f,.82f):FLinearColor(1.f,.87f,.70f));
                    Light->SetCastShadows(false);
                    Light->SetSourceWidth(465.f);
                    Light->SetSourceHeight(Corridor?88.f:230.f);
                    Light->SetAttenuationRadius(545.f);
                    Light->SetSpecularScale(.12f);
                    Light->SetIndirectLightingIntensity(0.f);
                    Light->SetVolumetricScatteringIntensity(0.f);
                }
            }
        }
    }

    // Share one look between a fresh build and an in-place lighting pass.
    static void WinterLight(const FJson& L,ADirectionalLight* Sun,ASkyLight* Sky,
        AExponentialHeightFog* Mist,APostProcessVolume* Volume)
    {
        auto* Beam = CastChecked<UDirectionalLightComponent>(Sun->GetLightComponent());
        Beam->SetMobility(EComponentMobility::Movable);
        Sun->SetActorRotation(FRotator(-L->GetNumberField(TEXT("elevation")),L->GetNumberField(TEXT("bearing")),0));
        Beam->SetIntensity(L->GetNumberField(TEXT("sun")));
        Beam->SetLightColor(FLinearColor(1.f,.925f,.835f));
        Beam->SetLightSourceAngle(1.45f);
        Beam->SetAtmosphereSunLight(true);
        Beam->SetDynamicShadowDistanceMovableLight(48000.f);
        Beam->SetShadowBias(.36f);
        auto* SkyComp = Sky->GetLightComponent();
        SkyComp->SetMobility(EComponentMobility::Movable);
        SkyComp->SetIntensity(L->GetNumberField(TEXT("sky")));
        SkyComp->SetLightColor(FLinearColor(.87f,.925f,1.f));
        SkyComp->SetLowerHemisphereColor(FLinearColor(.16f,.19f,.24f));
        SkyComp->SetRealTimeCaptureEnabled(true);
        auto* Fog=Mist->GetComponent();
        Fog->SetFogDensity(L->GetNumberField(TEXT("fog")));
        Fog->SetFogHeightFalloff(.36f);
        Fog->SetStartDistance(16500.f);
        Fog->FogInscatteringLuminance=FLinearColor(.42f,.5f,.62f);
        Fog->FogMaxOpacity=.7f;
        Volume->bUnbound=true;
        FPostProcessSettings& S=Volume->Settings;
        S.bOverride_AutoExposureMinBrightness = S.bOverride_AutoExposureMaxBrightness = true;
        S.AutoExposureMinBrightness = S.AutoExposureMaxBrightness = L->GetNumberField(TEXT("ev"));
        S.bOverride_AutoExposureBias=true;
        S.AutoExposureBias=0.f;
        S.bOverride_MotionBlurAmount=true;
        S.MotionBlurAmount=0.f;
        S.bOverride_VignetteIntensity=true;
        S.VignetteIntensity=.19f;
        S.bOverride_BloomIntensity=true;
        S.BloomIntensity=.075f;
        S.bOverride_ColorSaturation=true;
        S.ColorSaturation=FVector4(1.,1.,1.,1.045);
        S.bOverride_ColorContrast=true;
        S.ColorContrast=FVector4(1.,1.,1.,1.04);
        S.bOverride_ColorGainShadows=true;
        S.ColorGainShadows=FVector4(1.025,1.,.975,1.05);
        S.bOverride_ColorGainMidtones=true;
        S.ColorGainMidtones=FVector4(.94,.987,1.055,1.);
        S.bOverride_ColorGainHighlights=true;
        S.ColorGainHighlights=FVector4(.98,1.,1.045,1.);
        S.bOverride_LocalExposureHighlightContrastScale=true;
        S.LocalExposureHighlightContrastScale=.81f;
        S.bOverride_LocalExposureShadowContrastScale=true;
        S.LocalExposureShadowContrastScale=.71f;
        S.bOverride_AmbientOcclusionIntensity=true;
        S.AmbientOcclusionIntensity=1.f;
        S.bOverride_LumenSceneDetail=true;
        S.LumenSceneDetail=1.5f;
    }

    int32 RefreshWinter(const FJson& Data,bool bLightOnly)
    {
        // Only touch Snowford lighting actors and selected surfaces.
        // Do not replace the level, meshes, gameplay actors or camera bookmarks.
        World=LoadObject<UWorld>(nullptr,*(Root+Map+TEXT(".")+Map));
        if(!World || !World->PersistentLevel)return 1;
        World->GetOutermost()->FullyLoad();
        ADirectionalLight* Sun=nullptr;
        ASkyLight* Sky=nullptr;
        AExponentialHeightFog* Mist=nullptr;
        APostProcessVolume* Volume=nullptr;
        for(AActor* A:World->PersistentLevel->Actors)
        {
            if(!A)continue;
            if(A->GetActorLabel()==TEXT("Low winter sun"))Sun=Cast<ADirectionalLight>(A);
            if(A->GetActorLabel()==TEXT("Snow bounce and skylight"))Sky=Cast<ASkyLight>(A);
            if(A->GetActorLabel()==TEXT("Valley haze"))Mist=Cast<AExponentialHeightFog>(A);
            if(A->GetActorLabel()==TEXT("Snow exposure"))Volume=Cast<APostProcessVolume>(A);
        }
        if(!Sun || !Sky || !Mist || !Volume)
        {
            UE_LOG(LogSnowford,Error,TEXT("Missing authored winter lighting actors"));
            return 1;
        }
        UE_LOG(LogSnowford,Display,TEXT("Existing winter sun %s, actors %d"),
            *Sun->GetRootComponent()->GetRelativeRotation().ToString(),World->PersistentLevel->Actors.Num());
        if(!bLightOnly)
            for(const auto& T:Data->GetArrayField(TEXT("textures")))Texture(T->AsObject(),true);
        WinterLight(Data->GetObjectField(TEXT("light")),Sun,Sky,Mist,Volume);
        HallBounce();
        FAssetCompilingManager::Get().FinishAllCompilation();
        Save(World,true,true);
        UE_LOG(LogSnowford,Display,TEXT("Saved winter sun %s, actors %d, surfaces %d"),
            *Sun->GetRootComponent()->GetRelativeRotation().ToString(),World->PersistentLevel->Actors.Num(),Textures.Num());
        return 0;
    }

    void Views(const FList& Cameras)
    {
        for (const auto& Value : Cameras)
        {
            const auto& D = Value->AsObject();
            const int32 I = D->GetIntegerField(TEXT("id"));
            const FVector Focus = Vec(D->GetArrayField(TEXT("focus"))) * 100.;
            const double Radius = D->GetNumberField(TEXT("radius"))*100.;
            const FRotator R(-D->GetNumberField(TEXT("angle")),D->GetNumberField(TEXT("yaw")),0.);
            const FVector P = Focus - R.Vector()*Radius;
            auto* Cam=World->SpawnActor<ACameraActor>(P,R);
            Label(Cam,TEXT("00 Camera bookmarks"),D->GetStringField(TEXT("name")));
            Cam->Tags = { TEXT("SnowfordView"), *FString::FromInt(I), *FString::SanitizeFloat(Radius),
                *FString::FromInt(D->GetIntegerField(TEXT("storey"))) };
            Cam->GetCameraComponent()->SetFieldOfView(D->GetNumberField(TEXT("fov")));
            Cam->GetCameraComponent()->bConstrainAspectRatio = false;
            const FVector EditorP=Focus - R.Vector()*D->GetNumberField(TEXT("editor"))*100.;
            if (I==1) World->EditorViews[LVT_Perspective] = FLevelViewportInfo(EditorP,R,DEFAULT_ORTHOZOOM);
            if (UBookMark* BM=Cast<UBookMark>(World->GetWorldSettings()->GetOrAddBookmark(I,true)))
            {
                BM->Location=EditorP;
                BM->Rotation=R;
            }
        }
    }

    void Generate(const FJson& Data)
    {
        for (auto& T : Data->GetArrayField(TEXT("textures"))) Texture(T->AsObject());
        for (auto& M : Data->GetArrayField(TEXT("materials"))) Material(M->AsObject());
        TArray<UStaticMesh*> Pending;
        auto Flush = [&] {
            if (Pending.IsEmpty()) return;
            UE_LOG(LogSnowford,Display,TEXT("Building %d meshes through %s"),Pending.Num(),*Pending.Last()->GetName());
            UStaticMesh::BatchBuild(Pending,true);
            FAssetCompilingManager::Get().FinishAllCompilation();
            for (UStaticMesh* SM : Pending) Save(SM);
            Pending.Reset();
        };
        for (auto& M : Data->GetArrayField(TEXT("meshes")))
        {
            if (auto* SM = Mesh(M->AsObject())) Pending.Add(SM);
            if (Pending.Num()>=12) Flush();
        }
        Flush();
        UPackage* PackageMap=Package(Map);
        World=UWorld::CreateWorld(EWorldType::Editor,false,*Map,PackageMap);
        World->SetFlags(RF_Public|RF_Standalone);
        auto* Settings = World->GetWorldSettings();
        Settings->DefaultGameMode = ASnowfordMode::StaticClass();
        Settings->bForceNoPrecomputedLighting=true;
        Light(Data->GetObjectField(TEXT("light")));
        Views(Data->GetArrayField(TEXT("views")));
        auto* Start=World->SpawnActor<APlayerStart>(FVector(0.,0.,320.),FRotator::ZeroRotator);
        Label(Start,TEXT("00 Camera bookmarks"),TEXT("Village spawn"));
        for (auto& A : Data->GetArrayField(TEXT("actors"))) Place(A->AsObject());
        FAssetCompilingManager::Get().FinishAllCompilation();
        Save(World,true);
        UE_LOG(LogSnowford,Display,TEXT("Saved Snowford: %d actors, %d meshes, %d materials, %d surfaces"),
            Data->GetArrayField(TEXT("actors")).Num(), Meshes.Num(), Materials.Num(), Textures.Num());
        World->DestroyWorld(false);
    }
};
}

USnowfordBuildCommandlet::USnowfordBuildCommandlet()
{
    IsClient=false;
    IsServer=false;
    IsEditor=true;
    LogToConsole=true;
    ShowErrorCount=true;
}

int32 USnowfordBuildCommandlet::Main(const FString& Params)
{
    if(FParse::Param(*Params,TEXT("BakeGround")))return Snowford::BakeGeometry(false);
    if(FParse::Param(*Params,TEXT("BakeFracture")))return Snowford::BakeGeometry(true);
    Snowford::FBuild Build;
    FParse::Value(*Params,TEXT("Only="),Build.Only);
    FString Text;
    Snowford::FJson Data;
    const bool bWinter=FParse::Param(*Params,TEXT("RefreshWinter"));
    if (!FFileHelper::LoadFileToString(Text,*(Build.Dir/(bWinter?TEXT("winter.json"):TEXT("level.json")))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Data)) return 1;
    if(bWinter)return Build.RefreshWinter(Data,FParse::Param(*Params,TEXT("LightOnly")));
    Build.CollectNaniteMaterials(Data);
    if(FParse::Param(*Params,TEXT("UpgradeShadows")))return Build.UpgradeShadows(Data);
    Build.Generate(Data);
    return 0;
}
