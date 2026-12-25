#include "Combat/CombatGround.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Compression.h"
#include "ProceduralMeshComponent.h"
#include "UObject/ConstructorHelpers.h"
#if WITH_EDITOR
#include "StaticMeshResources.h"
#endif

namespace
{
struct FGroundVertex
{
    FVector3f P;
    FVector2f UV,Macro;
    FColor Color;
    int8 Basis[8];
};
static_assert(sizeof(FGroundVertex)==40);

FProcMeshVertex ReadVertex(const FGroundVertex& In)
{
    FProcMeshVertex V;
    V.Position=FVector(In.P);
    V.UV0=FVector2D(In.UV);
    V.UV1=FVector2D(In.Macro);
    V.Color=In.Color;
    V.Normal=FVector(In.Basis[0],In.Basis[1],In.Basis[2]).GetSafeNormal();
    V.Tangent=FProcMeshTangent(FVector(In.Basis[4],In.Basis[5],In.Basis[6]).GetSafeNormal(),In.Basis[3]<0);
    return V;
}

bool Unpack(const FCombatGroundCell& Cell,FProcMeshSection& Out)
{
    const int32 Bytes=Cell.VertexCount*sizeof(FGroundVertex)+Cell.IndexCount*sizeof(uint16);
    if(Bytes==0 || Cell.Packed.IsEmpty())return false;
    TArray<uint8> Raw;
    Raw.SetNumUninitialized(Bytes);
    if(!FCompression::UncompressMemory(NAME_Zlib,Raw.GetData(),Bytes,Cell.Packed.GetData(),Cell.Packed.Num()))return false;
    const FGroundVertex* Vertices=reinterpret_cast<const FGroundVertex*>(Raw.GetData());
    const uint16* Indices=reinterpret_cast<const uint16*>(Vertices+Cell.VertexCount);
    Out.ProcVertexBuffer.Reserve(Cell.VertexCount);
    for(int32 I=0;I<Cell.VertexCount;++I)
        Out.ProcVertexBuffer.Add(ReadVertex(Vertices[I]));
    Out.ProcIndexBuffer.Reserve(Cell.IndexCount);
    for(int32 I=0;I<Cell.IndexCount;++I)Out.ProcIndexBuffer.Add(Indices[I]);
    Out.SectionLocalBox=Cell.Bounds;
    return true;
}
}

bool UCombatGroundData::Decode(const FCombatGroundCell& Cell,FProcMeshSection& Out)
{
    return Unpack(Cell,Out);
}

#if WITH_EDITOR
bool UCombatGroundData::Bake(UStaticMesh* Mesh,EImpactGround Surface)
{
    if(!Mesh || !Mesh->GetRenderData() || Mesh->GetRenderData()->LODResources.IsEmpty())return false;
    const auto& LOD=Mesh->GetRenderData()->LODResources[0];
    const auto& VB=LOD.VertexBuffers;
    const auto Indices=LOD.IndexBuffer.GetArrayView();
    if(Indices.Num()==0)return false;
    auto& Source=Sources.Add(Mesh->GetFName());
    Source.Surface=uint8(Surface);
    // Triangle boundaries shared between cells are retained exactly. Refinement
    // at run time follows the same rule on either side of each shared edge.
    for(const auto& Section:LOD.Sections)
    {
        TMap<FIntPoint,TArray<uint32>> Groups;
        for(uint32 I=Section.FirstIndex;I<Section.FirstIndex+Section.NumTriangles*3;I+=3)
        {
            const auto Centre=(VB.PositionVertexBuffer.VertexPosition(Indices[I])+
                VB.PositionVertexBuffer.VertexPosition(Indices[I+1])+
                VB.PositionVertexBuffer.VertexPosition(Indices[I+2]))/3.f;
            auto& Group=Groups.FindOrAdd(FIntPoint(FMath::FloorToInt(Centre.X/4200.f),FMath::FloorToInt(Centre.Y/4200.f)));
            for(int J=0;J<3;++J)Group.Add(Indices[I+J]);
        }
        for(const auto& Pair:Groups)
        {
            FCombatGroundCell& Cell=Source.Cells.AddDefaulted_GetRef();
            Cell.Material=Section.MaterialIndex;
            TMap<uint32,uint16> Remap;
            TArray<FGroundVertex> Verts;
            TArray<uint16> Faces;
            for(uint32 Old:Pair.Value)
            {
                if(const uint16* Id=Remap.Find(Old)){Faces.Add(*Id);continue;}
                if(Verts.Num()>=MAX_uint16)return false;
                const uint16 Id=uint16(Verts.Num());
                Remap.Add(Old,Id);
                Faces.Add(Id);
                FGroundVertex& V=Verts.AddDefaulted_GetRef();
                V.P=VB.PositionVertexBuffer.VertexPosition(Old);
                Cell.Bounds+=FVector(V.P);
                const auto& Attr=VB.StaticMeshVertexBuffer;
                V.UV=Attr.GetVertexUV(Old,0);
                V.Macro=Attr.GetNumTexCoords()>1?Attr.GetVertexUV(Old,1):FVector2f::ZeroVector;
                V.Color=VB.ColorVertexBuffer.GetNumVertices()?VB.ColorVertexBuffer.VertexColor(Old):FColor::White;
                const FVector4f Z=Attr.VertexTangentZ(Old),X=Attr.VertexTangentX(Old);
                for(int K=0;K<4;++K)
                {
                    V.Basis[K]=int8(FMath::RoundToInt(Z[K]*127.f));
                    V.Basis[4+K]=int8(FMath::RoundToInt(X[K]*127.f));
                }
            }
            Cell.VertexCount=Verts.Num();
            Cell.IndexCount=Faces.Num();
            TArray<uint8> Raw;
            Raw.Append(reinterpret_cast<const uint8*>(Verts.GetData()),Verts.Num()*sizeof(FGroundVertex));
            Raw.Append(reinterpret_cast<const uint8*>(Faces.GetData()),Faces.Num()*sizeof(uint16));
            int32 Bytes=FCompression::CompressMemoryBound(NAME_Zlib,Raw.Num());
            Cell.Packed.SetNumUninitialized(Bytes);
            if(!FCompression::CompressMemory(NAME_Zlib,Cell.Packed.GetData(),Bytes,Raw.GetData(),Raw.Num()))return false;
            Cell.Packed.SetNum(Bytes);
        }
    }
    return !Source.Cells.IsEmpty();
}
#endif

FCombatCrater FCombatCrater::Make(FVector Centre,EImpactGround Type,FCombatBlastProfile Profile,int32 Seed)
{
    FRandomStream Rng(Seed);
    FCombatCrater Stamp;
    Stamp.Centre=Centre;
    Stamp.Surface=Type;
    const bool Hard=Type==EImpactGround::Pavement;
    Stamp.Radius=Profile.ExcavationRadius()*Rng.FRandRange(.70f,1.30f)*(Hard?.89f:1.f);
    Stamp.Depth=Stamp.Radius*(Hard?.255f:.325f)*Rng.FRandRange(.90f,1.12f);
    Stamp.Lip=Stamp.Radius*(Hard?.069f:.107f);
    Stamp.Phase=Rng.FRandRange(-PI,PI);
    return Stamp;
}

double FCombatCrater::Distance(FVector Point) const
{
    const FVector Q=Point-Centre;
    const double A=FMath::Atan2(Q.Y,Q.X);
    // Offset lobes and finer chips break up the planform without a UV seam.
    const double Outline=1.+.097*FMath::Sin(2.*A+Phase)+.070*FMath::Cos(3.*A-Phase*2.8)
        +.055*FMath::Sin(7.*A+Phase*4.4)+.032*FMath::Sin(13.*A-Phase*3.2)+.018*FMath::Cos(23.*A+Phase*7.);
    return Q.Size2D()/FMath::Max(.1,Radius*Outline);
}

double FCombatCrater::Height(double D,FVector Point) const
{
    if(D>=1.52)return 0.;
    const bool Hard=Surface==EImpactGround::Pavement;
    const FVector2D P=FVector2D(Point-Centre)/FMath::Max(1.f,Radius);
    const double S=Phase;
    const double Rough=FMath::PerlinNoise2D(P*6.1+FVector2D(S,3.*S))+
                       .53*FMath::PerlinNoise2D(P*17.+FVector2D(S*8.,S));
    const double Bowl=1.-FMath::SmoothStep(Hard?.21:.08,Hard?.93:1.01,D);
    const double Rim=FMath::SmoothStep(.74,1.02,D)*(1.-FMath::SmoothStep(1.02,1.49,D));
    return -Depth*Bowl*(1.+Rough*.155)+Lip*Rim*FMath::Clamp(1.+Rough*1.64,.19,1.89);
}

bool FCombatCrater::Disturbs(FVector Point) const
{
    return FVector::DistSquared2D(Centre,Point)<FMath::Square(double(Radius)*2.);
}

FName UCombatGroundComponent::PavedTag(){return TEXT("Combat.Paved");}
FName UCombatGroundComponent::SurfaceTag(){return TEXT("Combat.Ground");}

UCombatGroundComponent::UCombatGroundComponent()
{
    PrimaryComponentTick.bCanEverTick=false;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Bed(TEXT("/Game/Combat/Support/M_CraterBed"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Rock(TEXT("/Game/Combat/Support/M_PavingChip"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Soil(TEXT("/Game/Combat/Support/M_DirtClod"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(TEXT("/Game/Combat/Support/SM_ImpactChip"));
    BedMaterial=Bed.Object;
    ChipMaterial=Rock.Object;
    ClodMaterial=Soil.Object;
    RubbleMesh=Mesh.Object;
}

void UCombatGroundComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if(Runtime)ShutdownGround();
    Super::EndPlay(Reason);
}
#include "CombatGroundDeform.inl"

struct FCombatGroundRuntime
{
    TArray<FGroundLayer> Layers;
    TArray<FCombatCrater> Stamps;
    TWeakObjectPtr<UInstancedStaticMeshComponent> Rubble[2];
    struct FStone { FVector2D Point; FQuat Rotation; FVector Scale; };
    TArray<FStone> Stones[2];
    struct FHerb
    {
        TWeakObjectPtr<UInstancedStaticMeshComponent> Layer;
        int32 Index=INDEX_NONE;
        FTransform Pose;
        bool Hidden=false;
    };
    TMap<FIntPoint,TArray<FHerb>> Plants;
    static FIntPoint Grid(const FVector& P)
    {
        return FIntPoint(FMath::FloorToInt(P.X*.0025),FMath::FloorToInt(P.Y*.0025));
    }
    void ClearPlants(const FCombatCrater& C)
    {
        const auto Min=Grid(C.Centre-FVector(C.Radius*1.9));
        const auto Max=Grid(C.Centre+FVector(C.Radius*1.9));
        TSet<UInstancedStaticMeshComponent*> Dirty;
        for(int X=Min.X;X<=Max.X;++X)for(int Y=Min.Y;Y<=Max.Y;++Y)
        {
            auto* Herbs=Plants.Find(FIntPoint(X,Y));
            if(!Herbs)continue;
            for(auto& Herb:*Herbs)
            {
                auto* Layer=Herb.Layer.Get();
                if(!Layer || Herb.Hidden || FMath::Abs(Herb.Pose.GetLocation().Z-C.Centre.Z)>C.Radius*1.42 ||
                   C.Distance(Herb.Pose.GetLocation())>1.32)continue;
                auto Gone=Herb.Pose;
                Gone.AddToTranslation(FVector(0,0,-400.));
                Gone.SetScale3D(FVector(.001));
                Layer->UpdateInstanceTransform(Herb.Index,Gone,true,false,true);
                Dirty.Add(Layer);
                Herb.Hidden=true;
                PlantsChanged=true;
            }
        }
        for(auto* Layer:Dirty)Layer->MarkRenderStateDirty();
    }
    bool PlantsChanged=false;
    bool Trace=false;
};

void UCombatGroundComponent::Bind(UCombatGroundData* Source)
{
    ShutdownGround();
    Data=Source;
    Runtime=MakeShared<FCombatGroundRuntime>();
    if(!Data)return;
    Runtime->Trace=FParse::Param(FCommandLine::Get(),TEXT("CombatTrace"));
    for(TActorIterator<AStaticMeshActor> It(GetWorld());It;++It)
    {
        auto* SM=It->GetStaticMeshComponent();
        if(!SM || !SM->GetStaticMesh() || !SM->IsVisible())continue;
        const auto* Found=Data->Sources.Find(SM->GetStaticMesh()->GetFName());
        if(!Found)continue;
        auto& Layer=Runtime->Layers.AddDefaulted_GetRef();
        Layer.Source=Found;
        Layer.Original=SM;
        Layer.Transform=SM->GetComponentTransform();
        Layer.Collision=SM->GetCollisionEnabled();
        Layer.Visible=SM->IsVisible();
        for(const auto& Cell:Found->Cells)Layer.Bounds.Add(Cell.Bounds.TransformBy(Layer.Transform));
    }
    // Prepare the central engagement surfaces once while opening the map.
    // Replaying a round only needs to restore cells that were actually hit.
    const double ReadyStart=FPlatformTime::Seconds();
    const FBox Area(FVector(-16500.,-7200.,-140.),FVector(16500.,7200.,180.));
    for(auto& Layer:Runtime->Layers)
    {
        if(!Layer.Bounds.ContainsByPredicate([&](const FBox& Cell){return Cell.Intersect(Area);}))continue;
        if(Layer.Refresh(Runtime->Stamps,BedMaterial))Layer.Prepared=true;
        else Layer.Restore();
    }
    if(Runtime->Trace)UE_LOG(LogTemp,Display,TEXT("GroundFX prepared in %.1f ms"),(FPlatformTime::Seconds()-ReadyStart)*1000.);
    if(FApp::CanEverRender())
    {
        for(TActorIterator<AActor> It(GetWorld());It;++It)
        {
            auto* Layer=Cast<UInstancedStaticMeshComponent>(It->GetRootComponent());
            if(!Layer || !Layer->GetStaticMesh())continue;
            const auto& Name=Layer->GetStaticMesh()->GetPathName();
            if(!Name.Contains(TEXT("/HarvestGrass/")))continue;
            // Older Snowford maps stored these stands as shadow casters.
            // They still receive light and shadows and react to craters.
            Layer->SetCastShadow(false);
            for(int32 I=0;I<Layer->GetInstanceCount();++I)
            {
                FTransform Pose;
                if(Layer->GetInstanceTransform(I,Pose,true))
                    Runtime->Plants.FindOrAdd(FCombatGroundRuntime::Grid(Pose.GetLocation())).Add({Layer,I,Pose,false});
            }
        }
    }
    if(Runtime->Trace)UE_LOG(LogTemp,Display,TEXT("GroundFX bound %d outdoor surfaces"),Runtime->Layers.Num());
}

void UCombatGroundComponent::ShutdownGround()
{
    if(!Runtime)return;
    for(auto& Layer:Runtime->Layers)Layer.Restore();
    ResetGround();
    Runtime.Reset();
}

void UCombatGroundComponent::ResetGround()
{
    if(!Runtime)return;
    for(auto& Layer:Runtime->Layers)
    {
        if(!Layer.Prepared){Layer.Restore();continue;}
        if(!Layer.Touched.IsEmpty())Layer.Refresh({},BedMaterial,true);
    }
    if(Runtime->PlantsChanged)
    {
        TSet<UInstancedStaticMeshComponent*> Dirty;
        for(auto& Cell:Runtime->Plants)for(auto& Herb:Cell.Value)
        {
            auto* Layer=Herb.Layer.Get();
            if(!Herb.Hidden || !Layer)continue;
            Layer->UpdateInstanceTransform(Herb.Index,Herb.Pose,true,false,true);
            Herb.Hidden=false;
            Dirty.Add(Layer);
        }
        for(auto* Layer:Dirty)Layer->MarkRenderStateDirty();
    }
    Runtime->PlantsChanged=false;
    Runtime->Stamps.Reset();
    for(int I=0;I<2;++I)
    {
        if(auto* Mesh=Runtime->Rubble[I].Get())Mesh->DestroyComponent();
        Runtime->Rubble[I].Reset();
        Runtime->Stones[I].Reset();
    }
}

int32 UCombatGroundComponent::Count() const
{
    return Runtime?Runtime->Stamps.Num():0;
}

EImpactGround UCombatGroundComponent::SurfaceAt(const FHitResult& Contact,bool& bExcavated) const
{
    bExcavated=false;
    const auto* Mesh=Contact.GetComponent();
    if(!Runtime || !Mesh)return EImpactGround::None;
    // The ground may already have been replaced by a cut collision section.
    // A road edge, a wall cap and a patch of snow can all have the same normal.
    const auto* Layer=Runtime->Layers.FindByPredicate([Mesh](const FGroundLayer& L){return L.Contains(Mesh);});
    if(!Layer)return EImpactGround::None;
    const auto Kind=EImpactGround(Layer->Source->Surface);
    for(const auto& C:Runtime->Stamps)
        if(C.Surface==Kind && C.Disturbs(Contact.ImpactPoint) && C.Distance(Contact.ImpactPoint)<1.06)
        {
            bExcavated=true;
            break;
        }
    return Kind;
}

bool UCombatGroundComponent::Excavate(FCombatBlast& Blast,int32 RoundSeed)
{
    if(!Data || !Runtime || Blast.Kind==ECombatPayload::Smoke)return false;
    // A wall or trunk strike can flatten herbs without opening a ground crater.
    if(!Runtime->Plants.IsEmpty())
    {
        auto Brush=FCombatCrater::Make(Blast.Origin,EImpactGround::Soil,FCombatBlastProfile::For(Blast.Kind),RoundSeed);
        Brush.Radius=Blast.Kind==ECombatPayload::RPG?253.f:151.f;
        Runtime->ClearPlants(Brush);
    }
    if(Blast.Normal.Z<.47)return false;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(CombatCrater),true);
    FHitResult Hit;
    const FVector Up=FVector::UpVector;
    if(!GetWorld()->LineTraceSingleByChannel(Hit,Blast.Origin+Up*6.,Blast.Origin-Up*18.,ECC_Visibility,Query)
        || Hit.ImpactNormal.Z<.47)return false;
    const FGroundLayer* Top=Runtime->Layers.FindByPredicate([&](const FGroundLayer& L){return L.Contains(Hit.GetComponent());});
    if(!Top || EImpactGround(Top->Source->Surface)==EImpactGround::Dressing)return false;
    const double Started=FPlatformTime::Seconds();
    const auto Type=EImpactGround(Top->Source->Surface);
    const int32 Seed=int32(HashCombineFast(GetTypeHash(RoundSeed),HashCombineFast(GetTypeHash(Runtime->Stamps.Num()),
        GetTypeHash(FIntPoint(FMath::RoundToInt(Blast.Origin.X),FMath::RoundToInt(Blast.Origin.Y))))));
    auto& C=Runtime->Stamps.Add_GetRef(FCombatCrater::Make(Hit.ImpactPoint,Type,FCombatBlastProfile::For(Blast.Kind),Seed));
    if(C.Radius<=0){Runtime->Stamps.Pop();return false;}
    Blast.Ground=Type;
    Blast.CraterRadius=C.Radius;
    int32 Updated=0;
    for(auto& Layer:Runtime->Layers)
    {
        const double Begin=FPlatformTime::Seconds();
        const bool First=Layer.Parts.IsEmpty();
        if(!Layer.MayNeedUpdate(C))continue;
        if(!Layer.Refresh(Runtime->Stamps,BedMaterial))
        {
            UE_LOG(LogTemp,Error,TEXT("GroundFX could not rebuild a ground layer"));
            Layer.Restore();
            continue;
        }
        if(Runtime->Trace)UE_LOG(LogTemp,Display,TEXT("GroundFX surface %s initial=%d parts=%d ms=%.2f"),
            *Layer.Original->GetStaticMesh()->GetName(),First,Layer.Parts.Num(),(FPlatformTime::Seconds()-Begin)*1000.);
        ++Updated;
    }

    // Leave larger broken teeth and scattered clods after the airborne grit
    // settles. Re-seat old stones hit again instead of leaving floating rubble.
    Runtime->ClearPlants(C);
    const bool Hard=Type==EImpactGround::Pavement;
    FRandomStream Stream(int32(uint32(Seed)+31u));
    if(RubbleMesh && FApp::CanEverRender() && !IsRunningCommandlet())
    {
        auto& NewStones=Runtime->Stones[Hard?1:0];
        const int32 N=FMath::Clamp(FMath::RoundToInt(C.Radius*(Hard?.55:.47)),15,170);
        for(int32 I=0;I<N;++I)
        {
            const double A=Stream.FRandRange(-PI,PI);
            const FVector Dir(FMath::Cos(A),FMath::Sin(A),0.);
            const double Edge=1./C.Distance(C.Centre+Dir);
            const double D=I%5==0?Stream.FRandRange(.26f,1.62f):Stream.FRandRange(.79f,1.25f);
            const double R=FMath::Lerp(.25,Hard?2.3:1.45,FMath::Square(double(Stream.FRand())))*
                FMath::Clamp(C.Radius/135.f,.52f,1.25f);
            const FVector Size=FVector(1.,Stream.FRandRange(.52f,1.1f),Stream.FRandRange(.43f,1.07f))*R;
            NewStones.Add({FVector2D(C.Centre+Dir*(D*Edge)),FRotator(Stream.FRandRange(-42.f,42.f),
                FMath::RadiansToDegrees(A)+Stream.FRandRange(-80.f,80.f),Stream.FRandRange(-36.f,36.f)).Quaternion(),Size});
        }
        // Small deposits land in irregular fans beyond the lip. Soil spreads
        // farther and forms tight, broken clusters against the surrounding snow.
        const int32 Fans=FMath::Clamp(FMath::RoundToInt(C.Radius*(Hard?.072f:.135f)),5,38);
        for(int32 I=0;I<Fans;++I)
        {
            const double A=Stream.FRandRange(-PI,PI);
            const FVector Dir(FMath::Cos(A),FMath::Sin(A),0.);
            const FVector Side(-Dir.Y,Dir.X,0.);
            const double Edge=1./C.Distance(C.Centre+Dir);
            const double Trail=Stream.FRandRange(.02f,Hard?.48f:1.15f);
            const double BaseScale=FMath::Clamp(C.Radius/154.f,.52f,1.24f);
            const int32 Count=Stream.RandRange(3,Hard?6:11);
            for(int32 J=0;J<Count;++J)
            {
                const double D=1.09+Trail+Stream.FRandRange(-.082f,.18f);
                const FVector P=C.Centre+Dir*(Edge*D)+Side*Stream.FRandRange(-12.f,12.f)*BaseScale;
                const double Size=BaseScale*Stream.FRandRange(.24f,1.13f)/(1.+Trail+.19*J);
                const FVector S=FVector(1.5,Stream.FRandRange(.61f,1.3f),Stream.FRandRange(.30f,.72f))*Size;
                NewStones.Add({FVector2D(P),FRotator(Stream.FRandRange(-18.f,18.f),
                    FMath::RadiansToDegrees(A)+Stream.FRandRange(-46.f,46.f),Stream.FRandRange(-27.f,27.f)).Quaternion(),S});
            }
        }
        for(int32 K=0;K<2;K++)
        {
            const auto& Stones=Runtime->Stones[K];
            if(Stones.IsEmpty())continue;
            auto* Mesh=Runtime->Rubble[K].Get();
            if(!Mesh)
            {
                Mesh=NewObject<UInstancedStaticMeshComponent>(GetOwner(),NAME_None,RF_Transient);
                Mesh->SetMobility(EComponentMobility::Movable);
                Mesh->SetCanEverAffectNavigation(false);
                Mesh->SetGenerateOverlapEvents(false);
                Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Mesh->SetVisibleInRayTracing(false);
                Mesh->SetStaticMesh(RubbleMesh);
                Mesh->SetMaterial(0,K?ChipMaterial:ClodMaterial);
                Mesh->SetCullDistances(3600,9000);
                Mesh->RegisterComponent();
                Runtime->Rubble[K]=Mesh;
            }
            const int32 Existing=Mesh->GetInstanceCount();
            TArray<FTransform> Additions;
            for(int32 I=0;I<Stones.Num();++I)
            {
                const auto& Stone=Stones[I];
                const FVector P(Stone.Point,C.Centre.Z);
                if(I<Existing && !C.Disturbs(P))continue;
                FHitResult Rest;
                const bool Landed=GetWorld()->LineTraceSingleByChannel(Rest,P+Up*68.,P-Up*(C.Depth+180.),ECC_Visibility,Query) &&
                    (Rest.GetComponent()->ComponentHasTag(SurfaceTag()));
                const FTransform Pose(Stone.Rotation,Landed?Rest.ImpactPoint+Up*(.8*Stone.Scale.Z):P,
                    Landed?Stone.Scale:FVector(.001));
                if(I<Existing)Mesh->UpdateInstanceTransform(I,Pose,true,false,true);
                else Additions.Add(Pose);
            }
            if(!Additions.IsEmpty())Mesh->AddInstances(Additions,false,true,false);
            Mesh->MarkRenderStateDirty();
        }
    }
    if(Runtime->Trace)
    {
        FHitResult Bottom;
        const bool Checked=GetWorld()->LineTraceSingleByChannel(Bottom,C.Centre+Up*18.,C.Centre-Up*(C.Depth+180.),ECC_Visibility,Query);
        UE_LOG(LogTemp,Display,TEXT("GroundFX crater %.3f %s %s x=%.1f y=%.1f radius=%.1f depth=%.1f actual=%.1f lip=%.1f layers=%d ms=%.2f"),
            Blast.Born,Blast.Kind==ECombatPayload::RPG?TEXT("rpg"):TEXT("frag"),Hard?TEXT("paving"):TEXT("soil"),
            C.Centre.X,C.Centre.Y,C.Radius,C.Depth,Checked?C.Centre.Z-Bottom.ImpactPoint.Z:-1.,C.Lip,Updated,
            (FPlatformTime::Seconds()-Started)*1000.);
    }
    return Updated>0;
}
