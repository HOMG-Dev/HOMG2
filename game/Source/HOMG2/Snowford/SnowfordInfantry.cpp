#include "Snowford/SnowfordInfantry.h"

#include "Combat/CombatBattle.h"
#include "Materials/MaterialInterface.h"
#include "Sound/SoundBase.h"
#include "UObject/ConstructorHelpers.h"

ASnowfordInfantry::ASnowfordInfantry()
{
    TArray<USoundBase*> RifleReports;
    for(int32 BurstLength=3;BurstLength<=5;++BurstLength)
    {
        for(int32 Variant=0;Variant<3;++Variant)
        {
            const FString Path=FString::Printf(TEXT("/Game/Maps/Snowford/Audio/SW_Rifle%d_%d_%d"),
                ACombatBattleSimulation::RifleRPM,BurstLength,Variant);
            ConstructorHelpers::FObjectFinder<USoundBase> Sample(*Path);
            RifleReports.Add(Sample.Object);
        }
    }
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> FlashMaterial(
        TEXT("/Game/Maps/Snowford/Effects/M_RifleFlash"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> TracerMaterial(
        TEXT("/Game/Maps/Snowford/Effects/M_RifleTrace"));
    ConfigurePresentation(RifleReports,FlashMaterial.Object,TracerMaterial.Object);
}
