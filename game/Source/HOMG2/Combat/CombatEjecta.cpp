#include "Combat/CombatBlastVolume.h"

#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "ImpactVolume.h"
#include "Materials/MaterialInstanceDynamic.h"

// Cosmetic debris does not block sight, consume the combat RNG or cause damage.
void UCombatBlastVolume::Scatter(const FCombatBlast& Blast)
{
    const float Scale=Scene->Scale;
    const FVector N=Blast.Normal.GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
    const FVector Start=Origin+N*3.;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ImpactResidue),true);
    FHitResult Contact;
    if(Blast.Ground==EImpactGround::None && Residue && Stain && GetWorld()->LineTraceSingleByChannel(Contact,Start,Start-N*36.,ECC_Visibility,Query))
    {
        Stain->SetScalarParameterValue(TEXT("Seed"),Scene->Seed);
        Stain->SetScalarParameterValue(TEXT("Strength"),0.f);
        Residue->DecalSize=FVector(15.,235.*Scale,216.*Scale);
        Residue->SetWorldLocationAndRotation(Contact.ImpactPoint,(-Contact.ImpactNormal).Rotation());
        Residue->SetVisibility(true);
        Residue->MarkRenderStateDirty();
    }
    if(!ChipModel || !ChipSurface)return;
    if(!Grit)
    {
        Grit=NewObject<UInstancedStaticMeshComponent>(GetOwner());
        Grit->SetMobility(EComponentMobility::Movable);
        Grit->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Grit->SetCanEverAffectNavigation(false);
        Grit->SetGenerateOverlapEvents(false);
        Grit->SetCastShadow(false);
        Grit->SetVisibleInRayTracing(false);
        Grit->SetStaticMesh(ChipModel);
        Grit->SetMaterial(0,ChipSurface);
        Grit->RegisterComponent();
    }
    const bool Soil=Blast.Ground==EImpactGround::Soil;
    const bool Paving=Blast.Ground==EImpactGround::Pavement;
    Grit->SetMaterial(0,Soil?DirtSurface.Get():Paving?PavingSurface.Get():ChipSurface.Get());
    Grit->ClearInstances();
    Grit->SetVisibility(true);
    GritTime=0.f;
    FRandomStream Stream(FMath::RoundToInt(Scene->Seed*5173.f));
    const int32 Count=Blast.Kind==ECombatPayload::RPG?224:91;
    const FQuat Orient=FQuat::FindBetweenNormals(FVector::UpVector,N);
    Chips.Reset(Count);
    TArray<FTransform> Poses;
    Poses.Reserve(Count);
    for(int I=0;I<Count;++I)
    {
        const double Angle=I*2.399963+Stream.FRandRange(-.42f,.42f);
        const FVector Out=Orient.RotateVector(FVector(FMath::Cos(Angle),FMath::Sin(Angle),0.));
        auto& Chip=Chips.AddDefaulted_GetRef();
        const float Radius=.185f+1.02f*FMath::Pow(Stream.FRand(),2.8f);
        Chip.P=Start+Out*(Stream.FRandRange(2.f,56.f)*Scale);
        Chip.V=(Out*Stream.FRandRange(220.f,1780.f)+N*Stream.FRandRange(180.f,I%5==0?1530.f:1060.f))*
            (FMath::Sqrt(Scale)*(1.19-.41*Radius));
        if(Soil || Paving)
        {
            // Short, heavy fragments skip near the broken pavement. A looser
            // fan of earth travels farther, with finer grains outrunning clods.
            const float Projection=FMath::Clamp(Blast.CraterRadius/160.f,.45f,1.2f);
            const float Weight=FMath::Clamp(1.16f-.32f*Radius,.68f,1.12f);
            const float Reach=Stream.FRandRange(Soil?240.f:125.f,Soil?780.f:435.f);
            const float Lift=Stream.FRandRange(Soil?195.f:170.f,Soil?620.f:455.f);
            Chip.P=Start+Out*(Blast.CraterRadius*Stream.FRandRange(.09f,.65f))+N*5.;
            Chip.V=(Out*Reach+N*Lift)*(FMath::Sqrt(Projection)*Weight);
        }
        Chip.Axis=Stream.VRand();
        Chip.Spin=Stream.FRandRange(4.f,26.f);
        Chip.Rotation=FQuat(Chip.Axis,Angle);
        Chip.Size=FVector(1.,Stream.FRandRange(.54f,1.05f),Stream.FRandRange(.56f,1.22f))*Radius;
        if(Paving)Chip.Size*=FVector(1.67,1.48,.92);
        if(Soil)Chip.Size*=FVector(1.08,1.04,1.15);
        Poses.Emplace(Chip.Rotation,Chip.P,Chip.Size);
    }
    Grit->AddInstances(Poses,false,true,false);
}

void UCombatBlastVolume::UpdateChips(float Age)
{
    if(Stain && Residue->IsVisible())
    {
        const float Mark=FMath::SmoothStep(.10f,.34f,Age)*(1.f-FMath::SmoothStep(Lifetime*.86f,Lifetime,Age));
        Stain->SetScalarParameterValue(TEXT("Strength"),Mark);
    }
    if(!Grit || Chips.IsEmpty())return;
    if(Age>=6.f)
    {
        Grit->SetVisibility(false);
        Chips.Reset();
        return;
    }
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ImpactChip),true);
    const FVector Gravity(0,0,GetWorld()->GetGravityZ());
    const float Dt=1.f/60.f;
    bool Changed=false;
    while(GritTime+Dt<=Age+.0001f)
    {
        GritTime+=Dt;
        for(auto& Chip:Chips)
        {
            if(Chip.Resting)continue;
            Changed=true;
            const FVector Next=Chip.P+Chip.V*Dt+Gravity*(.5f*Dt*Dt);
            Chip.V=(Chip.V+Gravity*Dt)*(1.-Dt*(.51-.26*Chip.Size.X));
            Chip.Rotation=(FQuat(Chip.Axis,Chip.Spin*Dt)*Chip.Rotation).GetNormalized();
            FHitResult Hit;
            if(!GetWorld()->LineTraceSingleByChannel(Hit,Chip.P,Next,ECC_Visibility,Query))
            {
                Chip.P=Next;
                continue;
            }
            const FVector Normal=Hit.ImpactNormal;
            Chip.P=Hit.ImpactPoint+Normal*(.32+Chip.Size.Z*1.48);
            const double In=Chip.V.Dot(Normal);
            Chip.V=(Chip.V-Normal*In)*.42-Normal*(In*.23);
            Chip.Spin*=.42f;
            Chip.Resting=++Chip.Bounces>=3 || Chip.V.SizeSquared()<FMath::Square(51.);
        }
    }
    if(Changed || Age>3.5f)
    {
        TArray<FTransform> Poses;
        Poses.Reserve(Chips.Num());
        for(const auto& Chip:Chips)
        {
            const float Settle=1.f-FMath::SmoothStep(3.5f+float(Chip.Size.X),6.f,Age);
            Poses.Emplace(Chip.Rotation,Chip.P,Chip.Size*double(Settle));
        }
        Grit->BatchUpdateInstancesTransforms(0,Poses,true,true,false);
    }
}

// Render each incandescent fragment as the short stretch it traced during
// the shutter interval. All positions and collisions are in world space.
static FVector SparkPoint(const FImpactSpark& S,float T,double Gravity)
{
    const double Flight=(1.-FMath::Exp(-S.Drag*T))/S.Drag;
    return S.Start+S.Velocity*Flight+FVector(0.,0.,Gravity*(T-Flight)/S.Drag);
}

void UCombatBlastVolume::PrimeSparks()
{
    if(Sparks || !SparkModel || !SparkSurface)return;
    Sparks=NewObject<UInstancedStaticMeshComponent>(GetOwner());
    Sparks->SetMobility(EComponentMobility::Movable);
    Sparks->SetCanEverAffectNavigation(false);
    Sparks->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Sparks->SetGenerateOverlapEvents(false);
    Sparks->SetCastShadow(false);
    Sparks->SetVisibleInRayTracing(false);
    Sparks->SetStaticMesh(SparkModel);
    Sparks->SetMaterial(0,SparkSurface);
    Sparks->SetNumCustomDataFloats(1);
    Sparks->SetVisibility(false);
    Sparks->RegisterComponent();
}

void UCombatBlastVolume::Ignite(const FCombatBlast& Blast)
{
    if(!Sparks)return;
    const bool Large=Blast.Kind==ECombatPayload::RPG;
    const FVector N=Blast.Normal.GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
    const FQuat Orient=FQuat::FindBetweenNormals(FVector::UpVector,N);
    const float Scale=Large?1.f:.66f;
    FRandomStream Rng(FMath::RoundToInt(Scene->Seed*8431.f)+139);
    const int32 Count=Large?164:86;
    Embers.Reset(Count);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ImpactSparks),true);
    // Group neighbouring grains into irregular jets, with loose flecks between.
    FVector Jet=N;
    for(int32 I=0;I<Count;++I)
    {
        if(I%6==0)
        {
            const double Angle=I/6*2.399963+Rng.FRandRange(-.34f,.34f);
            Jet=Orient.RotateVector(FVector(FMath::Cos(Angle),FMath::Sin(Angle),
                Rng.FRandRange(.18f,1.82f)).GetSafeNormal());
        }
        auto& S=Embers.AddDefaulted_GetRef();
        const bool Streak=I%6==0 || I%6==1;
        const FVector Axis=(Jet+Rng.VRand()*Rng.FRandRange(.05f,Streak?.16f:.45f)).GetSafeNormal();
        S.Start=Origin+N*8.+Axis*Rng.FRandRange(1.f,18.f);
        S.Delay=Rng.FRandRange(.006f,Streak?.042f:.108f);
        S.Life=Rng.FRandRange(.12f,Streak?.265f:.455f);
        S.Velocity=Axis*(Scale*Rng.FRandRange(Streak?2130.f:950.f,Streak?4380.f:3100.f));
        S.Drag=Rng.FRandRange(4.6f,8.4f);
        S.Width=Scale*Rng.FRandRange(Streak?3.6f:1.65f,Streak?6.15f:3.75f);
        S.Shutter=Rng.FRandRange(Streak?.042f:.004f,Streak?.091f:.034f);
        S.EndTime=S.Life;
        // Sweep the analytic arc in short chords once, then stop the streak
        // exactly on the first solid surface, even on a low frame-rate view.
        const double Gravity=GetWorld()->GetGravityZ();
        FVector Previous=S.Start;
        for(int K=1;K<=5;++K)
        {
            const FVector End=SparkPoint(S,S.Life*K/5.f,Gravity);
            FHitResult Hit;
            if(GetWorld()->LineTraceSingleByChannel(Hit,Previous,End,ECC_Visibility,Query))
            {
                S.EndTime=S.Life*(K-1+Hit.Time)/5.f;
                break;
            }
            Previous=End;
        }
    }
    Sparks->ClearInstances();
    Sparks->SetVisibility(true);
}

void UCombatBlastVolume::UpdateSparks(float Age)
{
    if(!Sparks || Embers.IsEmpty())return;
    const float SparkAge=Age/HotPhaseDurationScale;
    if(SparkAge>.60f)
    {
        Sparks->SetVisibility(false);
        Embers.Reset();
        return;
    }
    const double Gravity=GetWorld()->GetGravityZ();
    TArray<FTransform> Poses;
    TArray<float,TInlineAllocator<128>> Energy;
    Poses.Reserve(Embers.Num());
    for(const auto& S:Embers)
    {
        const float T=SparkAge-S.Delay;
        const float Life=FMath::Max(.0001f,S.EndTime);
        const float Warm=FMath::SmoothStep(.0f,.018f,T)*(1.f-FMath::SmoothStep(.24f,1.f,T/Life));
        Energy.Add(Warm);
        if(T<=0.f || T>=Life)
        {
            Poses.Emplace(FQuat::Identity,S.Start,FVector(.00001));
            continue;
        }
        const FVector Tip=SparkPoint(S,T,Gravity);
        const FVector Tail=SparkPoint(S,FMath::Max(0.f,T-S.Shutter),Gravity);
        const double Width=S.Width*(.64+.36*Warm);
        const double Length=FMath::Max(Width,FVector::Dist(Tip,Tail));
        Poses.Emplace(FRotationMatrix::MakeFromZ(Tip-Tail).ToQuat(),(Tip+Tail)*.5,
            FVector(Width,Width,Length)*.01);
    }
    if(Sparks->GetInstanceCount()!=Poses.Num())Sparks->AddInstances(Poses,false,true,false);
    for(int32 I=0;I<Energy.Num();I++)Sparks->SetCustomDataValue(I,0,Energy[I],false);
    Sparks->BatchUpdateInstancesTransforms(0,Poses,true,true,true);
}
