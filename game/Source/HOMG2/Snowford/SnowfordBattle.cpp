#include "Snowford/SnowfordBattle.h"
#include "Snowford/SnowfordInfantry.h"
#include "Snowford/SnowfordLighting.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatGround.h"
#include "Combat/CombatEffectsComponent.h"
#include "Combat/CombatDestruction.h"
#include "Materials/MaterialInterface.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "UObject/ConstructorHelpers.h"

ASnowfordBattle::ASnowfordBattle()
{
    static ConstructorHelpers::FObjectFinder<UCombatGroundData> Atlas(TEXT("/Game/Maps/Snowford/Geometry/DA_ImpactGround"));
    GroundAtlas=Atlas.Object;
    static ConstructorHelpers::FObjectFinder<UTexture2D> Colour(TEXT("/Game/Maps/Snowford/Surfaces/T_AtlasVillage"));
    GroundColour=Colour.Object;
    static ConstructorHelpers::FObjectFinder<UCombatGroundData> Parts(TEXT("/Game/Maps/Snowford/Geometry/DA_Fracture"));
    FractureAtlas=Parts.Object;
    for(const TCHAR* Name:{TEXT("Stone"),TEXT("Timber"),TEXT("Iron"),TEXT("PlasterOld"),TEXT("Slate"),TEXT("Masonry")})
    {
        ConstructorHelpers::FObjectFinder<UMaterialInterface> M(*(FString(TEXT("/Game/Maps/Snowford/Materials/M_"))+Name));
        Finishes.Add(M.Object);
    }
    for(const TCHAR* Name : {TEXT("Fence0"),TEXT("Cord"),TEXT("Car1"),TEXT("Car3"),TEXT("Crates"),TEXT("Car2")})
    {
        ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(*(FString(TEXT("/Game/Maps/Snowford/Geometry/Props/SM_"))+Name));
        StreetProps.Add(Mesh.Object);
    }
}

ACombatInfantry* ASnowfordBattle::SpawnInfantry()
{
    return GetWorld()->SpawnActor<ASnowfordInfantry>();
}

void ASnowfordBattle::SetupMap()
{
    ImpactGround->Bind(GroundAtlas);
    // Matches the central 500 m macro UVs in valley.py.
    if(auto* FX=FindComponentByClass<UCombatEffectsComponent>())FX->SetGroundColour(GroundColour,50000.f);
    // Rural boundary walls, a few woodpiles and parked vehicles. These meshes
    // receive exactly the same physical survey as authored geometry. No slots
    // are attached to them. Leave both carriageways and entrances unobstructed.
    auto Place=[this](int Mesh,double X,double Y,double Yaw,double Scale=1.)
    {
        if(!StreetProps[Mesh]) return;
        FVector P(X*100.,Y*100.,0.);
        FHitResult Ground;
        if(GetWorld()->LineTraceSingleByChannel(Ground,P+FVector(0,0,70),P-FVector(0,0,170),ECC_Visibility,
             FCollisionQueryParams(SCENE_QUERY_STAT(SnowfordProps),true)))
            P.Z=Ground.ImpactPoint.Z;
        auto* Component=NewObject<UStaticMeshComponent>(this);
        Component->SetStaticMesh(StreetProps[Mesh]);
        Component->SetWorldTransform(FTransform(FRotator(0.,Yaw,0.),P,FVector(Scale,1.,1.)));
        Component->SetMobility(EComponentMobility::Static);
        Component->SetCollisionProfileName(TEXT("BlockAll"));
        Component->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Component->RegisterComponent();
    };
    auto Wall=[&Place](double X,double Y,double Angle,int Sections)
    {
        const FVector Axis=FRotator(0,Angle,0).Vector()*2.45;
        for(int I=0;I<Sections;++I)
            Place(0,X+(I+.5-Sections*.5)*Axis.X,Y+(I+.5-Sections*.5)*Axis.Y,Angle);
    };
    // West orchards and the east farmyard.
    Wall(-119.5,3.1,85,3); Wall(-125.6,-6.8,86,3);
    Wall(-121.62,-10.3,-4,3); Place(1,-122.,-9.46,-3.);
    Place(2,-111.6,1.25,-24.); Wall(-114.2,21.1,58,3);
    Wall(-103.6,-10.4,102,3);
    Wall(-85.2,-8.23,88,2);
    Wall(-134.8,48.3,61,3);
    Wall(-131.3,34.1,49,3); Place(4,-133.4,34.38,12.);
    Place(3,-123.7,32.1,-25.); Wall(-101.9,12.9,72,2);
    Wall(118.7,4.53,72,3); Wall(123.95,-16.6,80,3);
    Wall(127.05,-20.25,-10,3); Place(1,127.65,-19.35,-9.);
    Place(5,112.1,-10.62,-14.); Wall(128.65,15.,-76.,3);
    Place(4,129.55,15.63,-81.); Wall(112.3,33.2,76,3);
    // Split low walls along the green, with gaps at the paths and zebra crossings.
    for(int S : {-1,1})
    {
        Wall(1.6+S*7.45,12.45,90,2);
        Wall(1.6+S*7.45,24.5,90,2);
        Wall(1.6+S*17.68,9.83,87,2);
        Wall(1.6+S*17.68,24.,90,2);
        // Return the stone edge round the existing planters without covering the path.
        Wall(3.+S*7.02,-6.48,90,1);
        Wall(3.+S*13.68,-6.48,90,1);
    }

    Destruction->Bind(FractureAtlas,[](const UStaticMesh& Mesh)->FCombatStructureProfile
    {
        using K=ECombatStructure;
        const auto Path=Mesh.GetPathName();
        if(!Path.StartsWith(TEXT("/Game/Maps/Snowford/Geometry/")))return {};
        const FString Name=Mesh.GetName().RightChop(3);
        if(Name.StartsWith(TEXT("Birch")))
        {
            constexpr float Widths[]={35.8f,32.6f,18.9f,27.3f,21.3f};
            return {K::Tree,Widths[FMath::Clamp(FCString::Atoi(*Name.Right(1)),0,4)]};
        }
        if(Name.StartsWith(TEXT("Spruce")))return {K::Tree,24.4f};
        if(Path.Contains(TEXT("/Buildings/")) || Name==TEXT("HayBarn") || Name==TEXT("GrainStore"))
        {
            const bool Timber=Name.StartsWith(TEXT("Shed")) || Name==TEXT("HayBarn") ||
                Name.StartsWith(TEXT("House_03")) || Name.StartsWith(TEXT("House_06"));
            FCombatStructureProfile Profile{K::Building,Timber?.70f:1.f};
            for(int Slot=0;Slot<FMath::Min(64,Mesh.GetStaticMaterials().Num());++Slot)
            {
                const auto* Material=Mesh.GetMaterial(Slot);
                if(!Material)continue;
                const FName Finish=Material->GetFName();
                if(Finish==TEXT("M_Masonry") || Finish==TEXT("M_Plaster") || Finish==TEXT("M_PlasterOld") ||
                    Finish==TEXT("M_Cladding") || Finish==TEXT("M_Timber") || Finish==TEXT("M_Rooms") ||
                    Finish==TEXT("M_Ashlar"))
                    Profile.WallMaterials|=uint64(1)<<Slot;
            }
            return Profile;
        }
        if(Name==TEXT("Fence0"))return {K::Masonry};
        if(Name.StartsWith(TEXT("Fence")) || Name.StartsWith(TEXT("Gate")) || Name.StartsWith(TEXT("SplitRail")) ||
           Name==TEXT("Crates") || Name==TEXT("Cord") || Name==TEXT("Bench") || Name.StartsWith(TEXT("Hutch")) ||
           Name==TEXT("ProduceStall") || Name==TEXT("Rounds"))return {K::Timber};
        if(Name.StartsWith(TEXT("Boulder")))return {K::Stone};
        if(Name.StartsWith(TEXT("Overhead_")))return {K::Cable};
        if(Name==TEXT("Parapets") || Name==TEXT("CountyDeck") || Name==TEXT("Tubs") || Name==TEXT("Obelisk"))
            return {K::Panel};
        if(Name.StartsWith(TEXT("Car")))return {K::Vehicle};
        if(Name==TEXT("PowerPole"))return {K::Pole};
        if(Name==TEXT("RoadLight"))return {K::Fixture};
        if(Name==TEXT("BusShelter"))return {K::Metal};
        if(Name==TEXT("Lantern") || Name==TEXT("Bin") ||
           Name==TEXT("Delineator") || Name==TEXT("VillageSign"))return {K::Light};
        return {};
    },Finishes);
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
