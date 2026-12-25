#include "Combat/CombatBlastVolume.h"

#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "ImpactVolume.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
// Follow only a few clods. The fine grains travel with the main column.
constexpr int32 WakeStride=4;
int32 WakeCount(int32 SprayCount) { return FMath::DivideAndRoundUp(SprayCount,WakeStride); }

// Before its first hit the clod still has a rapidly decaying launch
// component. The velocity stored on the chip excludes this displacement.
// Include it when sampling the recent path, especially near the apex.
FVector PriorPosition(const FImpactChip& Chip,float Now,float At,float Gravity)
{
    const float T=FMath::Max(0.f,Now-Chip.Delay);
    const float Dt=FMath::Clamp(Now-At,0.f,T);
    const float Kick=FMath::Exp(-Chip.Resistance*(T-Dt))-FMath::Exp(-Chip.Resistance*T);
    return Chip.P-Chip.Kick*Kick-Chip.V*Dt+FVector(0.,0.,.5*Gravity*Dt*Dt);
}
}

// Each fan of soil has a short, rapidly damped launch and a free-flight
// component. The coarse chips and the volume use the same directions.
// Keep the launch independent of the pressure projection in the gas solver.
void UCombatBlastVolume::LaunchSprays(const FCombatBlast& Blast)
{
    const FVector N=Blast.Normal.GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
    const bool Large=Blast.Kind==ECombatPayload::RPG;
    const bool Ground=Blast.Ground==EImpactGround::Soil || Blast.Ground==EImpactGround::Pavement;
    const float Scale=Scene->Scale;
    const float Reach=Ground?(Blast.Ground==EImpactGround::Soil?1.f:.91f):.8f;
    FRandomStream Rng(FMath::RoundToInt(Scene->Seed*4567.f)+271);
    const FQuat Basis=FQuat::FindBetweenNormals(FVector::UpVector,N);
    const double Offset=Rng.FRandRange(-PI,PI);
    const FVector Lean=Basis.RotateVector(FVector(FMath::Cos(Offset),FMath::Sin(Offset),0.));
    const FVector Up=FVector::UpVector;
    const FVector SurfaceNormal=Ground?N:(N*.83+Up*.63).GetSafeNormal(UE_SMALL_NUMBER,N);
    const FVector Start=Origin+N*6.;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ImpactFan),true);
    Sprays.Reset(42);
    // Most of the ejecta tears through a common rising core. Only a few
    // lower throws escape the flanks before the dense part falls back.
    const int32 Tops=Large?10:7;
    const int32 Shoulders=Large?7:5;
    const int32 Count=Tops+Shoulders+(Large?5:3);
    for(int32 I=0;I<Count;++I)
    {
        const bool High=I<Tops;
        const bool Low=I>=Tops+Shoulders;
        const double Angle=Offset+I*2.399963+Rng.FRandRange(-.43f,.43f);
        const FVector Out=Basis.RotateVector(FVector(FMath::Cos(Angle),FMath::Sin(Angle),0.));
        const float Height=High?(I==0?8.43f:Rng.FRandRange(5.67f,8.21f)):
            Low?Rng.FRandRange(1.38f,2.73f):Rng.FRandRange(3.48f,5.15f);
        const float Radius=High?Rng.FRandRange(.9f,2.69f):Low?Rng.FRandRange(3.53f,5.1f):Rng.FRandRange(2.78f,4.54f);
        const int32 Forks=(I%3==0 || I==1)?2:1;
        for(int32 K=0;K<Forks;++K)
        {
            FImpactSpray& J=Sprays.AddDefaulted_GetRef();
            const FVector Fork=K?Rng.VRand()*Rng.FRandRange(.48f,1.19f):FVector::ZeroVector;
            const FVector Axis=Out*Radius+SurfaceNormal*Height+Lean*(.065*Height)+Fork;
            J.Kick=Axis*(Scale*Reach*(K?Rng.FRandRange(.7f,1.05f):1.f));
            if(!Ground)
            {
                // Keep an oblique blast on the struck side of the facade.
                J.Kick+=N*FMath::Max(0.,.48-J.Kick.Dot(N));
                J.Kick=J.Kick.GetClampedToMaxSize(6.63*Scale);
            }
            J.Coasting=(Out*Rng.FRandRange(.24f,High?1.14f:.92f)+
                J.Kick.GetSafeNormal()*Rng.FRandRange(.94f,High?3.31f:1.86f))*FMath::Sqrt(Scale);
            J.Width=Scale*Rng.FRandRange(.45f,.8f)*(K?.52f:Low?.66f:1.f);
            J.Strength=Rng.FRandRange(.76f,1.36f)*(K?.81f:Low?.8f:1.f);
            J.Phase=Rng.FRandRange(0.f,2.f*PI);
            J.Resistance=Rng.FRandRange(11.1f,18.6f);
            J.Delay=Rng.FRandRange(.001f,K?.042f:.025f);
            if(bParticleBlast)
            {
                J.Resistance*=.77f;
                J.Kick.Z*=.87;
                J.Width*=1.07f;
            }
            J.Obstruction=1.e4f;
            FHitResult Hit;
            if(GetWorld()->LineTraceSingleByChannel(Hit,Start,Start+(J.Kick+J.Coasting*.54)*100.,ECC_Visibility,Query))
                J.Obstruction=Hit.Distance*.01f;
        }
    }
    // Flecks shed from the outer ridges break up the silhouette, with the
    // largest separation at the leading end. Keep their launch correlated.
    const int32 MainCount=Sprays.Num();
    for(int32 I=0;I<MainCount;I+=3)
    {
        FImpactSpray Tip=Sprays[I];
        if(Tip.Obstruction<1.e4f)continue;
        Tip.Kick=(Tip.Kick+Basis.RotateVector(FVector(Rng.FRandRange(-.93f,.93f),
            Rng.FRandRange(-.93f,.93f),0.))*Scale)*Rng.FRandRange(.86f,1.13f);
        Tip.Kick=Tip.Kick.GetClampedToMaxSize(9.81*Scale);
        Tip.Width*=.44f;
        Tip.Strength*=1.12f;
        Tip.Phase+=2.17f;
        Tip.Delay*=.69f;
        Tip.Resistance*=1.14f;
        FHitResult Hit;
        if(GetWorld()->LineTraceSingleByChannel(Hit,Start,Start+(Tip.Kick+Tip.Coasting*.54)*100.,ECC_Visibility,Query))
            Tip.Obstruction=Hit.Distance*.01f;
        Sprays.Add(Tip);
    }
}

void UCombatBlastVolume::SampleSprays(FImpactStep& Step) const
{
    const float Gravity=GetWorld()->GetGravityZ()*.01f;
    const float Scale=Scene->Scale;
    const FVector Normal(Scene->Normal);
    const int32 Leaders=FMath::Min(WakeCount(Sprays.Num()),Chips.Num());
    Step.Spray.Reserve(3*(Sprays.Num()+Leaders));
    for(const FImpactSpray& J:Sprays)
    {
        const float T=Step.Age-J.Delay;
        if(T<=0.f || J.Obstruction<.22f)continue;
        constexpr float Drag=.42f;
        const float Flight=(1.f-FMath::Exp(-Drag*T))/Drag;
        const float Drop=Gravity*(T-Flight)/Drag;
        const float Expansion=1.f-FMath::Exp(-T*J.Resistance);
        const FVector Launch=J.Kick*Expansion+J.Coasting*Flight;
        const float Distance=Launch.Size();
        const float Clip=FMath::Min(1.f,J.Obstruction/FMath::Max(.01f,Distance));
        const float Base=.08f+.25f*FMath::SmoothStep(.26f,.94f,T);
        const FVector Root=Normal*.065+FVector(0.,0.,Drop)+Launch*Base;
        const FVector Axis=Launch*(Clip-Base);
        if(Axis.SizeSquared()<.04 || Clip<.35f || (Root+Axis).Z<-1.1)continue;
        const float Density=J.Strength*FMath::SmoothStep(.001f,.042f,T)*
            (1.f-FMath::SmoothStep(.21f,1.37f*FMath::Sqrt(Scale),T))*Clip;
        if(Density<.002f)continue;
        const float Width=J.Width*(.54f+.46f*Expansion);
        Step.Spray.Emplace(FVector3f(Root),Width);
        Step.Spray.Emplace(FVector3f(Axis),1.f/Axis.SizeSquared());
        Step.Spray.Emplace(Density,J.Phase,T,Expansion);
    }
    // Pull a thin, dusty wake along a few actual fragments. It runs from
    // the moving chip back up its arc. On contact the last puff spreads
    // along the struck surface. Neither wake is a new source of smoke.
    const float Age=Step.Age;
    const float Visibility=.67f*FMath::SmoothStep(.12f,.29f,Age)*(1.f-FMath::SmoothStep(1.71f,2.08f,Age));
    if(Visibility<=0.f)return;
    for(int32 I=0;I<Leaders;++I)
    {
        const FImpactChip& C=Chips[I];
        const bool Landed=C.FirstContact>=0.f;
        const float Rest=Age-C.FirstContact;
        const float Width=Scale*FMath::Clamp(float(C.Size.X)*.132f,.113f,.222f);
        FVector Root,Axis;
        float Density=Visibility;
        if(Landed)
        {
            if(Rest<0.f || Rest>.29f)continue;
            Root=(C.Contact-Origin)*.01;
            Axis=C.ContactNormal*(Scale*(.19+1.32*Rest));
            Density*=.59f*(1.f-FMath::SmoothStep(.02f,.29f,Rest));
        }
        else
        {
            const float Tail=.161f+.038f*FMath::Sin(1.7f*I);
            const FVector Tip=PriorPosition(C,GritTime,Age,Gravity*100.f);
            const FVector Back=PriorPosition(C,GritTime,Age-Tail,Gravity*100.f);
            Root=(Tip-Origin)*.01;
            Axis=((Back-Tip)*.01).GetClampedToMaxSize(2.27*Scale);
            if(Axis.SizeSquared()<.026)continue;
            Density*=FMath::SmoothStep(.13f,.73f,float(Axis.Size())/Scale);
        }
        Step.Spray.Emplace(FVector3f(Root),Width);
        Step.Spray.Emplace(FVector3f(Axis),1.f/Axis.SizeSquared());
        Step.Spray.Emplace(Density,I*1.733f,Landed?Rest:Age,Landed?-2.f:-1.f);
    }
}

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
    const int32 Count=bParticleBlast?(Grid.X>=80?186:Grid.X>=56?85:38):
        (Blast.Kind==ECombatPayload::RPG?284:121);
    const int32 Leaders=WakeCount(Sprays.Num());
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
        const bool Leader=I<Leaders;
        const bool Launched=Leader || (I%5<3 && !Sprays.IsEmpty());
        if(Launched)
        {
            const auto& J=Sprays[Leader?WakeStride*I:(I/5*3+I%5)%Sprays.Num()];
            const float Speed=Leader?Stream.FRandRange(.97f,1.17f):Stream.FRandRange(.73f,1.45f);
            Chip.P=Start+N*4.+Stream.VRand()*5.;
            Chip.Kick=(J.Kick+Stream.VRand()*Stream.FRandRange(.11f,Leader?.55f:1.61f)*Scale)*Speed*100.;
            Chip.Resistance=J.Resistance*Stream.FRandRange(.88f,1.3f);
            Chip.Delay=J.Delay*Stream.FRandRange(.4f,1.5f);
            Chip.V=(J.Coasting+Stream.VRand()*Stream.FRandRange(.4f,Leader?1.31f:2.5f))*100.;
            // Let the first clod separate from the hot column as it crests.
            if(Leader)Chip.V+=FVector::VectorPlaneProject(J.Kick,N).GetSafeNormal()*(67.*Scale);
        }
        Chip.Axis=Stream.VRand();
        Chip.Spin=Stream.FRandRange(4.f,26.f);
        Chip.Rotation=FQuat(Chip.Axis,Angle);
        Chip.Size=FVector(1.,Stream.FRandRange(.54f,1.05f),Stream.FRandRange(.56f,1.22f))*Radius;
        if(Paving)Chip.Size*=FVector(1.67,1.48,.92);
        if(Soil)Chip.Size*=FVector(1.08,1.04,1.15);
        if(Launched)Chip.Size*=Stream.FRandRange(1.24f,2.15f);
        if(Leader)Chip.Size*=FMath::Clamp(Scale*(1.19+.76*Radius),.75,2.18)/Chip.Size.X;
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
    if(Age>=(bParticleBlast?3.95f:6.f))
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
            const float T=GritTime-Chip.Delay;
            if(T<=0.f)continue;
            const float Delta=FMath::Min(T,Dt);
            FVector Impulse=FVector::ZeroVector;
            if(Chip.Resistance>0.f)
            {
                Impulse=Chip.Kick*(FMath::Exp(-Chip.Resistance*(T-Delta))-FMath::Exp(-Chip.Resistance*T));
            }
            const FVector Next=Chip.P+Impulse+Chip.V*Delta+Gravity*(.5f*Delta*Delta);
            Chip.V=(Chip.V+Gravity*Delta)*(1.-Delta*FMath::Max(.15,.51-.26*Chip.Size.X));
            Chip.Rotation=(FQuat(Chip.Axis,Chip.Spin*Delta)*Chip.Rotation).GetNormalized();
            FHitResult Hit;
            if(!GetWorld()->LineTraceSingleByChannel(Hit,Chip.P,Next,ECC_Visibility,Query))
            {
                Chip.P=Next;
                continue;
            }
            const FVector Normal=Hit.ImpactNormal;
            if(Chip.Bounces==0)
            {
                Chip.FirstContact=GritTime-Delta*(1.f-Hit.Time);
                Chip.Contact=Hit.ImpactPoint;
                Chip.ContactNormal=Normal;
            }
            Chip.P=Hit.ImpactPoint+Normal*(.32+Chip.Size.Z*1.48);
            Chip.V+=(Impulse/Delta).GetClampedToMaxSize(1250.);
            Chip.Resistance=0.f;
            const double In=Chip.V.Dot(Normal);
            Chip.V=(Chip.V-Normal*In)*.42-Normal*(In*.23);
            Chip.Spin*=.42f;
            Chip.Resting=++Chip.Bounces>=3 || Chip.V.SizeSquared()<FMath::Square(51.);
        }
    }
    if(Changed || Age>(bParticleBlast?3.f:3.5f))
    {
        TArray<FTransform> Poses;
        Poses.Reserve(Chips.Num());
        for(const auto& Chip:Chips)
        {
            const float Settle=bParticleBlast?1.f-FMath::SmoothStep(3.f,3.95f,Age):
                1.f-FMath::SmoothStep(3.5f+FMath::Min(1.8f,float(Chip.Size.X)),6.f,Age);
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
    const int32 Count=bParticleBlast?(Grid.X>=80?112:Grid.X>=56?54:24):(Large?192:98);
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
        // Only the leading grain of some fans leaves a long hot streak.
        // A short shutter on the rest separates the blast from a firework.
        const bool Streak=I%6==0 || I%18==1;
        const FVector Axis=(Jet+Rng.VRand()*Rng.FRandRange(.05f,Streak?.16f:.45f)).GetSafeNormal();
        S.Start=Origin+N*8.+Axis*Rng.FRandRange(1.f,18.f);
        S.Delay=Rng.FRandRange(.004f,Streak?.036f:.125f);
        S.Life=Rng.FRandRange(.12f,Streak?.27f:.455f);
        S.Velocity=Axis*(Scale*Rng.FRandRange(Streak?2370.f:1160.f,Streak?4270.f:3760.f));
        S.Drag=Rng.FRandRange(4.5f,8.45f);
        S.Width=Scale*Rng.FRandRange(Streak?3.2f:1.8f,Streak?5.68f:4.16f);
        S.Shutter=Rng.FRandRange(Streak?.029f:.003f,Streak?.063f:.025f);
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
