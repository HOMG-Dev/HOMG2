#include "Snowford/SnowfordMode.h"

#if WITH_EDITOR
#include "Combat/CombatBattle.h"
#include "Combat/CombatEffectsComponent.h"
#include "Combat/CombatInfantry.h"
#include "AudioDevice.h"
#include "Camera/CameraActor.h"
#include "Engine/World.h"

// Opt-in editor acceptance capture. Real-time output comes from the UE master
// submix. The production playback paths run with a fixed muzzle and moving camera.
void ASnowfordController::CheckCombatMix(ACombatBattleSimulation& Battle)
{
    constexpr int32 Hz=60, Block=9*Hz, MixPreroll=42;
    constexpr double Heights[]={12.,70.,260.,12.,12.,12.};
    const int32 Total=FParse::Param(FCommandLine::Get(),TEXT("MixQuick"))?Block:UE_ARRAY_COUNT(Heights)*Block;
    if(RecordIndex<0)return;
    auto* Device=GetWorld()->GetAudioDeviceRaw();
    auto* FX=Battle.FindComponentByClass<UCombatEffectsComponent>();
    if(!Device || Device->IsNonRealtime() || !FX || Battle.Figures.Num()!=FCombatRoster::Total || !Battle.View().Units[3].Kit.IsHeavy())
    {
        UE_LOG(LogTemp,Error,TEXT("MixCheck requires real-time -AudioMixer and the standard Snowford encounter"));
        RecordIndex=-1;
        FPlatformMisc::RequestExitWithStatus(false,1);
        return;
    }
    ACombatInfantry* Rifle=Battle.Figures[0];
    ACombatInfantry* LMG=Battle.Figures[3];
    if(RecordIndex==0)
    {
        Battle.SetActorTickEnabled(false);
        FrameCount=Total/2;
        bDrawStatus=bDrawBattleStatus=false;
    }
    const int32 Frame=RecordIndex-MixPreroll;
    if(Frame==Total)
    {
        RecordOutput(false);
        RecordIndex=-1;
        UE_LOG(LogTemp,Display,TEXT("MixCheck complete"));
        FPlatformMisc::RequestExit(false);
        return;
    }
    const int32 Part=FMath::Max(0,Frame)/Block, K=FMath::Max(0,Frame)%Block;
    double H=Heights[Part];
    if(Part==4)
        H+=248.*(FMath::SmoothStep(5.72,6.28,double(K)/Hz)-FMath::SmoothStep(6.4,6.95,double(K)/Hz));
    const FVector Source=Rifle->Muzzle();
    if(Frame==-20)LMG->AddActorWorldOffset(Source-LMG->Muzzle());
    const FVector Eye=Source+FVector(0.,Part==3?26000.:500.,H*100.);
    Rig->SetActorLocationAndRotation(Eye,(Source-Eye).Rotation());
    if(Frame==0)RecordOutput(true);
    if(Frame>=0)
    {
        if(K==0)
        {
            FX->Reset(); // Identical sound variants for the distance comparison.
            UE_LOG(LogTemp,Display,TEXT("MixCheck block=%d height=%.0f distance=%.2f"),Part,H,FVector::Distance(Eye,Source)*.01);
        }
        if(Part==5)
        {
            // Deliberately coincident reports exercise the battle submix's headroom.
            if(K==24)
            {
                for(int32 I=0;I<FCombatRoster::Total;++I)Rifle->Discharge(Source+FVector(1500.,0.,0.),I%3,4);
                for(int32 I=0;I<4;++I)FX->Report(ECombatPayload::RPG,Source,true);
            }
            if(K==240)
                for(int32 I=0;I<4;++I)FX->Report(ECombatPayload::Frag,Source,true);
        }
        else
        {
            if(K==24)Rifle->Discharge(Source+FVector(1500.,0.,0.),1,4);
            if(K==108)LMG->Discharge(Source+FVector(1500.,0.,0.),0,7);
            if(K==192)FX->Report(ECombatPayload::Frag,Source,true);
            if(K==336)FX->Report(ECombatPayload::RPG,Source,true);
        }
    }
    ++RecordIndex;
}
#endif
