#include "Snowford/SnowfordInfantry.h"

#include "Combat/CombatBattle.h"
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
                ACombatBattleSimulation::RecordedRPM,BurstLength,Variant);
            ConstructorHelpers::FObjectFinder<USoundBase> Sample(*Path);
            RifleReports.Add(Sample.Object);
        }
    }
    ConfigureReports(RifleReports);
}
