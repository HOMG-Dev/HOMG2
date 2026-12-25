#include "Snowford/SnowfordLighting.h"

#include "Combat/CombatDestruction.h"
#include "Components/RectLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/RectLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/FileHelper.h"
#include "Serialization/MemoryReader.h"

namespace
{
constexpr int32 HallKit=12;
constexpr double FloorStart=41.; // buildings.F in authored centimetres
FIntPoint LotCell(const FVector& P)
{
    return FIntPoint(FMath::FloorToInt(P.X/FSnowfordOcclusion::CellSize),FMath::FloorToInt(P.Y/FSnowfordOcclusion::CellSize));
}
}

bool FSnowfordLighting::ReadKits()
{
    TArray<uint8> Bytes;
    if(!FFileHelper::LoadFileToArray(Bytes,*(FPaths::ProjectContentDir()/TEXT("Maps/Snowford/Lighting/Rooms.bin"))) ||
       Bytes.Num()<8 || FMemory::Memcmp(Bytes.GetData(),"SFO1",4)!=0)return false;
    FMemoryReader Reader(Bytes);
    Reader.Seek(4);
    int32 Count=0;
    Reader<<Count;
    if(Count!=HallKit+1)return false;
    for(int32 I=0;I<Count;++I)
    {
        if(Reader.TotalSize()-Reader.Tell()<24)return false;
        auto& K=Kits.AddDefaulted_GetRef();
        Reader<<K.Width<<K.Depth<<K.Height<<K.Columns<<K.Rows<<K.Levels;
        if(K.Width<=0 || K.Depth<=0 || K.Height<=0 || K.Columns<2 || K.Rows<2 ||
           K.Columns>512 || K.Rows>512 || K.Levels<1 || K.Levels>3)return false;
        const int32 N=K.Columns*K.Rows*K.Levels;
        if(Reader.TotalSize()-Reader.Tell()<N*4)return false;
        K.Offset=Data->Samples.AddUninitialized(N);
        Reader.Serialize(Data->Samples.GetData()+K.Offset,N*4);
    }
    return !Reader.IsError() && Reader.AtEnd();
}

bool FSnowfordLighting::Bind(UCombatDestructionComponent& Structures)
{
    World=Structures.GetWorld();
    bTrace=FParse::Param(FCommandLine::Get(),TEXT("CombatTrace"));
    if(!ReadKits())
    {
        UE_LOG(LogTemp,Warning,TEXT("Snowford lighting: missing or invalid Rooms.bin, using direct light."));
        return false;
    }

    FBox Bounds(ForceInit);
    for(TActorIterator<AStaticMeshActor> It(World.Get());It;++It)
    {
        const auto* Mesh=It->GetStaticMeshComponent();
        if(!Mesh || !Mesh->GetStaticMesh())continue;
        const auto Name=Mesh->GetStaticMesh()->GetName();
        int32 Kit=INDEX_NONE;
        if(Name==TEXT("SM_CountyHall_L1"))Kit=HallKit;
        else if(Name.StartsWith(TEXT("SM_House_")) && Name.EndsWith(TEXT("_L1")))
        {
            const FString Number=Name.Mid(9,Name.Len()-12);
            if(Number.IsNumeric())Kit=FCString::Atoi(*Number);
            if(Kit>=HallKit)continue;
        }
        if(!Kits.IsValidIndex(Kit))continue;
        const FKit& K=Kits[Kit];
        auto& B=Buildings.AddDefaulted_GetRef();
        B.Kit=Kit;
        B.Pose=Mesh->GetComponentTransform();
        const FVector Size(K.Width*.5,K.Depth*.5,0);
        Bounds+=FBox(-Size,Size).TransformBy(B.Pose);
    }
    if(!Bounds.IsValid)return false;
    Data->MinCell=LotCell(Bounds.Min);
    Data->Extent=LotCell(Bounds.Max)-Data->MinCell+FIntPoint(1,1);
    if(Data->Extent.X>2048 || Data->Extent.Y>2048)return false;
    Data->Lots.SetNumZeroed(Data->Extent.X*Data->Extent.Y);
    for(int32 Index=0;Index<Buildings.Num();++Index)
    {
        const auto& B=Buildings[Index];
        const FKit& K=Kits[B.Kit];
        const FVector Size(K.Width*.5,K.Depth*.5,0);
        const FBox Box=FBox(-Size,Size).TransformBy(B.Pose);
        const auto Min=LotCell(Box.Min),Max=LotCell(Box.Max);
        // A grid cell overlaps at most one footprint in the authored village.
        constexpr double Step=FSnowfordOcclusion::CellSize;
        for(int32 Y=Min.Y;Y<=Max.Y;++Y)
            for(int32 X=Min.X;X<=Max.X;++X)
            {
                const auto P=B.Pose.InverseTransformPosition(FVector((X+.5)*Step,(Y+.5)*Step,0));
                if(FMath::Abs(P.X)>Size.X+.71*Step || FMath::Abs(P.Y)>Size.Y+.71*Step)continue;
                const int32 GridIndex=(Y-Data->MinCell.Y)*Data->Extent.X+X-Data->MinCell.X;
                Data->Lots[GridIndex]=Index+1;
            }

        if(B.Kit!=HallKit)continue;
        // The existing twelve ceiling lights are independent actors in the authored level.
        for(TActorIterator<ARectLight> It(World.Get());It;++It)
        {
            auto* Light=Cast<URectLightComponent>(It->GetLightComponent());
            const auto P=B.Pose.InverseTransformPosition(It->GetActorLocation());
            if(Light && Light->IsVisible() && !Light->CastShadows && FMath::Abs(P.X)<Size.X &&
               FMath::Abs(P.Y)<Size.Y && FMath::Abs(P.Z-320)<55)HallLights.Add(Light);
        }
    }
    Structures.OnStructureChanged.AddSP(AsShared(),&FSnowfordLighting::OnChange);
    Structures.OnStructuresRestored.AddSP(AsShared(),&FSnowfordLighting::Restore);
    if(bTrace)UE_LOG(LogTemp,Display,TEXT("SnowLight bind buildings=%d lights=%d samples=%d grid=%dx%d"),
        Buildings.Num(),HallLights.Num(),Data->Samples.Num(),Data->Extent.X,Data->Extent.Y);
    return true;
}

void FSnowfordLighting::HideHallLights(bool bHide)
{
    if(bLightsHidden==bHide)return;
    bLightsHidden=bHide;
    for(auto& Weak:HallLights)if(auto* Light=Weak.Get())Light->SetVisibility(!bHide);
}

void FSnowfordLighting::Enable(bool bEnable)
{
    if(bEnable==View.IsValid())return;
    if(bEnable && World.IsValid())
    {
        View=ISnowfordIndirect::Create(World.Get(),Data);
        Publish();
    }
    else
    {
        // A view family can still own a reference while rendering the previous frame.
        // Stop submitting light before releasing our reference.
        if(View)View->Update({});
        View.Reset();
        HideHallLights(false);
    }
}

void FSnowfordLighting::OnChange(const FCombatGeometryChange& Change)
{
    bool bDirty=false;
    for(auto& B:Buildings)
    {
        if(B.bDown)continue;
        const auto Origin=B.Pose.GetLocation();
        if(Change.Collapsed.ContainsByPredicate([&](const FBox& Box){return Box.IsInsideOrOnXY(Origin);}))
        {
            B.bDown=true;
            B.Openings.Reset();
            bDirty=true;
            if(bTrace)UE_LOG(LogTemp,Display,TEXT("SnowLight collapse kit=%d"),B.Kit);
            continue;
        }
        const FKit& K=Kits[B.Kit];
        for(const auto& Hole:Change.Openings)
        {
            if(!Hole.BuildingOrigin.Equals(Origin,1.))continue;
            FVector P=B.Pose.InverseTransformPosition(Hole.Position);
            P.Z-=FloorStart;
            const bool Roof=P.Z>=K.Levels*K.Height-10 && P.Z<K.Levels*K.Height+520;
            if(Roof)P.Z=K.Levels*K.Height-20;
            const int32 Level=FMath::FloorToInt(P.Z/K.Height);
            if(Level<0 || Level>=K.Levels)continue;
            const auto Normal=B.Pose.InverseTransformVectorNoScale(Hole.Normal);
            const auto Zone=[&](const FVector& Point)
            {
                const int X=FMath::Clamp(FMath::FloorToInt((Point.X/K.Width+.5)*K.Columns),0,K.Columns-1);
                const int Y=FMath::Clamp(FMath::FloorToInt((Point.Y/K.Depth+.5)*K.Rows),0,K.Rows-1);
                return Data->Samples[K.Offset+(Level*K.Rows+Y)*K.Columns+X]>>24;
            };
            const bool Outer=Roof || FMath::Abs(P.X)>K.Width*.5-42 || FMath::Abs(P.Y)>K.Depth*.5-42;
            const float Energy=(Roof?.31f:(Outer?.16f:.04f))*FMath::Clamp(Hole.RemovedCells/23.f,.35f,1.25f);
            B.Openings.Emplace(P.X,P.Y,P.Z,World->GetTimeSeconds());
            // Negative gain encodes a roof opening with a taller vertical falloff.
            B.Openings.Emplace(Zone(P+Normal*50.),Zone(P-Normal*50.),Level,Roof?-Energy:Energy);
            bDirty=true;
            if(bTrace)UE_LOG(LogTemp,Display,TEXT("SnowLight breach kit=%d level=%d exterior=%d gain=%.3f"),
                B.Kit,Level+1,int(Outer),Energy);
        }
    }
    if(bDirty)Publish();
}

void FSnowfordLighting::Restore()
{
    for(auto& B:Buildings){B.bDown=false;B.Openings.Reset();}
    HideHallLights(false);
    Publish();
}

void FSnowfordLighting::Publish()
{
    if(!View)return;
    TArray<FVector4f> Rows;
    Rows.SetNumUninitialized(4*Buildings.Num());
    int32 Down=0;
    for(int32 I=0;I<Buildings.Num();++I)
    {
        const auto& B=Buildings[I];
        const FKit& K=Kits[B.Kit];
        const auto P=B.Pose.GetLocation(), X=B.Pose.GetRotation().GetAxisX();
        Rows[4*I]=FVector4f(P.X,P.Y,X.X,X.Y);
        Rows[4*I+1]=FVector4f(K.Width,K.Depth,K.Height,P.Z+FloorStart);
        Rows[4*I+2]=FVector4f(K.Offset,K.Columns,K.Rows,B.bDown?0:K.Levels);
        // Plaster and pale tile return more light than the timber interiors.
        const bool Hall=B.Kit==HallKit;
        Rows[4*I+3]=FVector4f(Hall?.86f:.22f,Hall?1.f:0.f,Rows.Num(),B.Openings.Num()/2);
        Rows.Append(B.Openings);
        if(B.bDown)++Down;
        if(B.Kit==HallKit)HideHallLights(B.bDown);
    }
    if(bTrace)
    {
        int32 Visible=0;
        for(auto& Weak:HallLights)if(Weak.IsValid() && Weak->IsVisible())++Visible;
        UE_LOG(LogTemp,Display,TEXT("SnowLight submit openings=%d down=%d hallVisible=%d"),
            (Rows.Num()-4*Buildings.Num())/2,Down,Visible);
    }
    View->Update(MoveTemp(Rows));
}
