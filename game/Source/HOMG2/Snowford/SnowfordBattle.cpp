#include "Snowford/SnowfordBattle.h"
#include "Snowford/SnowfordInfantry.h"
#include "Snowford/SnowfordLighting.h"
#include "Snowford/SnowfordMode.h"
#include "CombatMapData.h"
#include "Combat/CombatGround.h"
#include "Combat/CombatEffectsComponent.h"
#include "Materials/MaterialInterface.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "UObject/ConstructorHelpers.h"

ASnowfordBattle::ASnowfordBattle()
{
    static ConstructorHelpers::FObjectFinder<UCombatMapData> Map(TEXT("/Game/Maps/Snowford/DA_CombatMap"));
    MapData=Map.Object;
}

ACombatInfantry* ASnowfordBattle::SpawnInfantry()
{
    return GetWorld()->SpawnActor<ASnowfordInfantry>();
}

void ASnowfordBattle::SetupMap()
{
    ImpactGround->Bind(MapData->GroundAtlas);
    if(auto* FX=FindComponentByClass<UCombatEffectsComponent>())
        FX->SetGroundColour(MapData->GroundColour,MapData->GroundSpanCm);
    int32 Count=0;
    for(const auto& Row:MapData->Placements)
    {
        const FRotator Rotation(0.,Row.Yaw,0.);
        const FVector Axis=Rotation.Vector()*Row.SpacingMeters;
        for(int32 I=0;I<Row.Sections;++I)
        {
            const double Offset=I+.5-Row.Sections*.5;
            FVector P((Row.CenterMeters.X+Offset*Axis.X)*100.,(Row.CenterMeters.Y+Offset*Axis.Y)*100.,0.);
            FHitResult Ground;
            if(GetWorld()->LineTraceSingleByChannel(Ground,P+FVector(0,0,70),P-FVector(0,0,170),ECC_Visibility,
                FCollisionQueryParams(SCENE_QUERY_STAT(SnowfordProps),true)))
                P.Z=Ground.ImpactPoint.Z;
            auto* Component=NewObject<UStaticMeshComponent>(this);
            Component->SetStaticMesh(Row.Mesh);
            Component->SetWorldTransform(FTransform(Rotation,P,FVector(Row.ScaleX,1.,1.)));
            Component->SetMobility(EComponentMobility::Static);
            Component->SetCollisionProfileName(TEXT("BlockAll"));
            Component->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Component->RegisterComponent();
            ++Count;
        }
    }
    Destruction->Bind(MapData->FractureAtlas,[this](const UStaticMesh& Mesh){return MapData->Profile(Mesh);},MapData->Finishes);
    UE_LOG(LogTemp,Display,TEXT("Combat map registered %d props, %d bindings"),Count,MapData->Structures.Num());
    if(FApp::CanEverRender() && !IsRunningCommandlet() && !IsRunningDedicatedServer())
    {
        RoomLighting=MakeShared<FSnowfordLighting>();
        if(!RoomLighting->Bind(*Destruction))RoomLighting.Reset();
        if(auto* PC=Cast<ASnowfordController>(GetWorld()->GetFirstPlayerController()))
            EnableRoomLighting(PC->UsesRoomLighting());
    }
}

void ASnowfordBattle::EnableRoomLighting(bool bEnable)
{
    if(RoomLighting)RoomLighting->Enable(bEnable);
}

void ASnowfordBattle::EndPlay(const EEndPlayReason::Type Reason)
{
    EnableRoomLighting(false);
    RoomLighting.Reset();
    Super::EndPlay(Reason);
}
