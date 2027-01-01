#include "Combat/CombatExplosion.h"

#include "Combat/CombatEffectsComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"

ACombatExplosion::ACombatExplosion()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("ImpactOrigin")));
    Effects=CreateDefaultSubobject<UCombatEffectsComponent>(TEXT("ExplosionEffects"));
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.bStartWithTickEnabled=false;
}

void ACombatExplosion::BeginPlay()
{
    Super::BeginPlay();
    if(!bAutoPlay)return;
    if(AutoPlayDelay>0.f)
        GetWorldTimerManager().SetTimer(AutoPlayTimer,this,&ACombatExplosion::PlayExplosion,AutoPlayDelay);
    else
        PlayExplosion();
}

void ACombatExplosion::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    StopExplosion();
    Super::EndPlay(EndPlayReason);
}

void ACombatExplosion::PlayExplosion()
{
    StartPlayback(0.);
}

void ACombatExplosion::StartPlayback(double InitialAge)
{
    if(!GetWorld() || !GetWorld()->IsGameWorld() || !Effects->HasBegunPlay())return;
    StopExplosion();
    Blast.Origin=GetActorLocation();
    Blast.Normal=GetActorUpVector();
    bPuffs=ExplosionStyle==ECombatExplosionStyle::SmokePuffs;
    const bool Screen=bPuffs || ExplosionStyle==ECombatExplosionStyle::SmokeScreen;
    Blast.Kind=Screen?ECombatPayload::Smoke:(bLargeBlast?ECombatPayload::RPG:ECombatPayload::Frag);
    // The clock and the cosmetic random stream are independent. The first
    // take uses the authored seed so a new camera can reproduce it exactly.
    Blast.Born=127.f/120.f;
    const uint32 Variation=uint32(VariationSeed)+(bVaryPlayback?PlaybackNumber++:0u);
    Effects->SetBlastVariation(Variation);
    Effects->SetExplosionStyle(ExplosionStyle);
    switch(Surface)
    {
        case ECombatExplosionSurface::Soil: Blast.Ground=EImpactGround::Soil; break;
        case ECombatExplosionSurface::Pavement: Blast.Ground=EImpactGround::Pavement; break;
        case ECombatExplosionSurface::SolidSurface: Blast.Ground=EImpactGround::Dressing; break;
        default: Blast.Ground=EImpactGround::None; break;
    }
    PlaybackDuration=Screen?FCombatSmoke::Lifetime:Effects->BlastDuration(Blast);
    if(PlaybackDuration<=0.f)return;
    BlastWind=Wind;
    Age=InitialAge;
    StartFrame=GFrameCounter;
    if(bPlaySound)Effects->Report(Blast.Kind,Blast.Origin,true);
    bPlaying=true;
    DrawPlayback();
    SetActorTickEnabled(true);
}

void ACombatExplosion::DrawPlayback()
{
    const float Now=Blast.Born+float(Age);
    if(Blast.Kind==ECombatPayload::Smoke)
        Effects->UpdateScreen({Blast.Origin,Blast.Born},Now,BlastWind,bPuffs);
    else
        Effects->UpdateBlasts(MakeArrayView(&Blast,1),Now,BlastWind);
}

void ACombatExplosion::StopExplosion()
{
    if(!GetWorld() || !GetWorld()->IsGameWorld())return;
    GetWorldTimerManager().ClearTimer(AutoPlayTimer);
    // A game world owns the component's transient lights, meshes and audio.
    if(bPlaying)Effects->Reset();
    bPlaying=false;
    Age=0.f;
    SetActorTickEnabled(false);
}

void ACombatExplosion::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if(!bPlaying || StartFrame==GFrameCounter)return;
    Age+=DeltaSeconds;
    const double Duration=PlaybackDuration;
    if(Age>=Duration)
    {
        if(!bLoopPlayback)
        {
            StopExplosion();
            return;
        }
        StartPlayback(FMath::Fmod(Age,Duration));
        return;
    }
    DrawPlayback();
}
