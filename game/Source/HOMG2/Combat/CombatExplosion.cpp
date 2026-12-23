#include "Combat/CombatExplosion.h"

#include "Combat/CombatEffectsComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Texture2D.h"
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
    if(!GetWorld() || !GetWorld()->IsGameWorld() || !Effects->HasBegunPlay())return;
    StopExplosion();
    Blast.Origin=GetActorLocation();
    Blast.Normal=GetActorUpVector();
    Blast.Kind=bLargeBlast?ECombatPayload::RPG:ECombatPayload::Frag;
    // Use the original Snowford review seed at its impact point. Keeping it
    // fixed lets repeated playback at the same location show the same motion.
    Blast.Born=127.f/120.f;
    switch(Surface)
    {
        case ECombatExplosionSurface::Soil: Blast.Ground=EImpactGround::Soil; break;
        case ECombatExplosionSurface::Pavement: Blast.Ground=EImpactGround::Pavement; break;
        case ECombatExplosionSurface::SolidSurface: Blast.Ground=EImpactGround::Dressing; break;
        default: Blast.Ground=EImpactGround::None; break;
    }
    // This radius only controls the initial positions of cosmetic fragments.
    Blast.CraterRadius=(bLargeBlast?169.8f:64.f)*(Blast.Ground==EImpactGround::Pavement?.89f:1.f);
    BlastWind=Wind;
    Effects->SetGroundColour(GroundColour,GroundColourSpan);
    Effects->SetBlastSmokeAppearance(SmokeWidthScale,SmokeRiseScale,SmokeDensityScale);
    if(bPlaySound)Effects->Report(Blast.Kind,Blast.Origin,true);
    bPlaying=true;
    Effects->UpdateBlasts(MakeArrayView(&Blast,1),Blast.Born,BlastWind);
    SetActorTickEnabled(true);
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
    if(!bPlaying)return;
    Age+=DeltaSeconds;
    if(Age>=Blast.Lifetime())
    {
        StopExplosion();
        return;
    }
    Effects->UpdateBlasts(MakeArrayView(&Blast,1),Blast.Born+Age,BlastWind);
}
