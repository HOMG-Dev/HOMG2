#include "Combat/CombatEffectsComponent.h"

#include "Combat/CombatBattle.h"
#include "Combat/CombatGround.h"
#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

namespace CombatGunFX
{
// Numeric values are shared with SmallArms.ush. None never produces a strike.
enum class ESurface : uint8 { None, Ground, Paving, Stone, Wood, Metal, Earth };

struct FRound
{
    FVector Start, Aim, End, Normal;
    TWeakObjectPtr<UPrimitiveComponent> Receiver;
    float At, Flight, Seed, Size;
    ESurface Surface=ESurface::None;
    bool Heavy=false, First=true, Struck=false;
};

struct FPrint
{
    float Born;
    TWeakObjectPtr<UPrimitiveComponent> On;
    TWeakObjectPtr<UMaterialInstanceDynamic> Ink;
};

// Reuse two instance buffers across all shooters. Shrink a surplus to a
// point only once, instead of reallocating an ISM for every individual round.
struct FBatch
{
    TArray<FTransform> Poses;
    TArray<float> Values;
    int32 Last=0;
    void Add(const FQuat& R,const FVector& P,const FVector& Scale,float Value)
    {
        Poses.Emplace(R,P,Scale);
        Values.Add(Value);
    }
    void Streak(FVector A,FVector B,double Width,float Heat)
    {
        const double Length=FVector::Dist(A,B);
        if(Length<.1 || Heat<.04f)return;
        Add(FRotationMatrix::MakeFromZ(B-A).ToQuat(),(A+B)*.5,FVector(Width,Width,Length)*.01,Heat);
    }
    void Upload(UInstancedStaticMeshComponent* Mesh)
    {
        const int32 Count=Poses.Num();
        if(Count==0 && Last==0)return;
        if(Count>Mesh->GetInstanceCount())
        {
            TArray<FTransform> Extra;
            Extra.Init(FTransform(FQuat::Identity,Poses[0].GetLocation(),FVector(.00001)),Count-Mesh->GetInstanceCount());
            Mesh->AddInstances(Extra,false,true,false);
        }
        const FVector Parked=Count?Poses[0].GetLocation():FVector::ZeroVector;
        for(int32 I=Count;I<Last;++I)Add(FQuat::Identity,Parked,FVector(.00001),0.f);
        for(int32 I=0;I<Values.Num();++I)Mesh->SetCustomDataValue(I,0,Values[I],false);
        Mesh->BatchUpdateInstancesTransforms(0,Poses,true,true,true);
        Mesh->SetVisibility(Count!=0);
        Last=Count;
        Poses.Reset();
        Values.Reset();
    }
};

ESurface Surface(const FHitResult& Hit,const UCombatGroundComponent& Ground)
{
    const auto* Mesh=Hit.GetComponent();
    if(!Mesh || !Hit.IsValidBlockingHit())return ESurface::None;
    bool Excavated=false;
    switch(Ground.SurfaceAt(Hit,Excavated))
    {
    case EImpactGround::Pavement:return ESurface::Paving;
    case EImpactGround::Soil:return Excavated?ESurface::Earth:ESurface::Ground;
    case EImpactGround::Dressing:return ESurface::Ground;
    default:break;
    }
    if(Mesh->ComponentHasTag(TEXT("Combat.Timber")) || Mesh->ComponentHasTag(TEXT("Combat.Trunk")) ||
       Mesh->ComponentHasTag(TEXT("Combat.Log")))return ESurface::Wood;
    if(Mesh->ComponentHasTag(TEXT("Combat.Metal")))return ESurface::Metal;
    return ESurface::Stone;
}

FLinearColor Vec(const FVector& V){return FLinearColor(V.X,V.Y,V.Z,1.f);}
}

struct FCombatFireState
{
    TArray<CombatGunFX::FRound> Rounds;
    TArray<CombatGunFX::FPrint> Prints;
    CombatGunFX::FBatch Hot, Solid;
    int32 NextPrint=0;
    FVector ToSun=FVector(.85,.21,.48);
};

void UCombatEffectsComponent::LoadGunEffects()
{
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Gas(TEXT("/Game/Combat/Support/M_SmallArmsGas"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Grain(TEXT("/Game/Combat/Support/M_StrikeGrain"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Spark(TEXT("/Game/Combat/Support/M_ImpactSpark"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Mark(TEXT("/Game/Combat/Support/M_ImpactResidue"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Chip(TEXT("/Game/Combat/Support/SM_ImpactChip"));
    PowderMaterial=Gas.Object;
    FleckMaterial=Grain.Object;
    GlintMaterial=Spark.Object;
    StrikeMaterial=Mark.Object;
    FleckMesh=Chip.Object;
}

void UCombatEffectsComponent::SetGroundColour(UTexture2D* Map,float SpanCm)
{
    GroundColour=Map;
    GroundSpan=Map?SpanCm:0.f;
}

void UCombatEffectsComponent::PrimeGunEffects()
{
    if(!PowderMaterial || !FleckMaterial || !GlintMaterial || !FleckMesh || !Shell)return;
    GunFX=MakeShared<FCombatFireState>();
    for(TActorIterator<ADirectionalLight> It(GetWorld());It;++It)
    {
        if(It->IsHidden())continue;
        GunFX->ToSun=-It->GetActorForwardVector();
        break;
    }
    auto Batch=[this](UStaticMesh* Shape,UMaterialInterface* Surface)
    {
        auto* P=NewObject<UInstancedStaticMeshComponent>(GetOwner());
        P->SetMobility(EComponentMobility::Movable);
        P->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        P->SetCanEverAffectNavigation(false);
        P->SetGenerateOverlapEvents(false);
        P->SetVisibleInRayTracing(false);
        P->SetCastShadow(false);
        P->SetStaticMesh(Shape);
        P->SetMaterial(0,Surface);
        P->SetNumCustomDataFloats(1);
        P->SetVisibility(false);
        P->RegisterComponent();
        return P;
    };
    Glints=Batch(Shell,GlintMaterial);
    Flecks=Batch(FleckMesh,FleckMaterial);
}

void UCombatEffectsComponent::ResetGunEffects()
{
    if(!GunFX)return;
    GunFX->Rounds.Reset();
    GunFX->Prints.Reset();
    GunFX->NextPrint=0;
    GunFX->Hot.Upload(Glints);
    GunFX->Solid.Upload(Flecks);
    for(auto* Part:{Glints.Get(),Flecks.Get()})Part->SetVisibility(false);
    for(auto& Part:Powder)Part->SetVisibility(false);
    for(auto& Mark:Strikes)Mark->SetVisibility(false);
}

void UCombatEffectsComponent::Gunshot(const FCombatShot& Shot,FVector Muzzle,bool Heavy,bool BodyHit,
    const FHitResult& Block,const FCombatRouteProvider& Routes,const UCombatGroundComponent& Ground)
{
    using namespace CombatGunFX;
    if(!GunFX)return;
    FHitResult Contact=Block;
    const FVector Dir=(Shot.To-Shot.From).GetSafeNormal();
    if(Dir.IsNearlyZero())return;
    const double Range=FVector::Dist(Shot.From,Shot.To);
    // An unblocked miss ended at an aim sample in midair. Follow only
    // the unused part of the ray to the first actual scene contact. This
    // continuation is cosmetic and never goes back into the damage path.
    if(!BodyHit && !Contact.bBlockingHit)
    {
        FVector Tail=Shot.To;
        constexpr double Speed=80000.;
        for(double Beyond:{2000.,7000.,18000.,32000.})
        {
            const double Fall=.5*GetWorld()->GetGravityZ()*Beyond*(Range+Beyond)/(Speed*Speed);
            const FVector Next=Shot.To+Dir*Beyond+FVector(0.,0.,Fall);
            if(!Routes.Sees(Tail,Next,&Contact))break;
            Tail=Next;
        }
    }
    auto& R=GunFX->Rounds.AddDefaulted_GetRef();
    R.At=Shot.At;
    R.Heavy=Heavy;
    R.Start=Muzzle.IsNearlyZero()?Shot.From:Muzzle;
    R.Aim=Shot.To;
    R.Surface=BodyHit?ESurface::None:Surface(Contact,Ground);
    R.End=R.Surface==ESurface::None?Shot.To:Contact.ImpactPoint;
    R.Normal=Contact.ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
    R.Flight=FMath::Clamp(float(FVector::Dist(R.Start,R.End)/127000.),.016f,.285f);
    // Never take a random number from combat, even for a dry round.
    const uint32 Key=HashCombineFast(GetTypeHash(Shot.Id),GetTypeHash(Shot.At));
    FRandomStream Rand(int32(Key&0x7fffffff));
    R.Seed=Rand.FRandRange(.1f,126.f);
    R.Size=Rand.FRandRange(.83f,1.14f)*(Heavy?1.16f:1.f);
#if WITH_EDITOR
    static const bool Trace=FParse::Param(FCommandLine::Get(),TEXT("CombatFXTrace"));
    if(Trace)UE_LOG(LogCombat,Display,TEXT("gun_fx %.4f id=%d heavy=%d start=%.0f,%.0f,%.0f end=%.0f,%.0f,%.0f surface=%d hit=%d block=%d travel=%.3f"),
        R.At,Shot.Id,Heavy,R.Start.X,R.Start.Y,R.Start.Z,R.End.X,R.End.Y,R.End.Z,int32(R.Surface),BodyHit,Block.bBlockingHit,R.Flight);
#endif
    R.Receiver=Contact.GetComponent();
}

namespace CombatGunFX
{
void DrawRound(FCombatFireState& FX,const FRound& R,const FVector& Eye,float T)
{
    const FVector Axis=(R.Aim-R.Start).GetSafeNormal();
    if(T<.073f)
    {
        // A few hot grains peel off the expanding muzzle jet.
        FRandomStream Stream(FMath::RoundToInt(R.Seed*437.2f));
        const int Count=R.Heavy?6:3;
        for(int I=0;I<Count;++I)
        {
            const FVector D=(Axis+Stream.VRand()*Stream.FRandRange(.07f,.28f)).GetSafeNormal();
            const float Speed=Stream.FRandRange(950.f,2130.f);
            const float Time=Stream.FRandRange(.031f,.072f);
            if(T>=Time)continue;
            const float Power=.9f*(1.f-FMath::SmoothStep(.009f,Time,T));
            FX.Hot.Streak(R.Start+D*(7.+Speed*FMath::Max(.0f,T-.012f)),
                          R.Start+D*(7.+Speed*T),.55*R.Size,Power);
        }
    }
    if(T>R.Flight+.011f)return;
    // Short camera exposure in world space. Clip the head and the tail to
    // the same contact. Nothing is drawn over a foreground roof or soldier.
    const double Length=FVector::Dist(R.Start,R.End);
    const double Range=FVector::Dist(R.Start,R.Aim);
    const double Break=FMath::Min(1.,Range/FMath::Max(1.,Length));
    auto Point=[&](double Phase)
    {
        const double F=FMath::Clamp(Phase,0.,1.);
        if(F<=Break)return FMath::Lerp(R.Start,R.Aim,F/FMath::Max(Break,.00001));
        const double B=(F-Break)/FMath::Max(1.-Break,.00001);
        return FMath::Lerp(R.Aim,R.End,B);
    };
    const auto Tip=Point(T/R.Flight);
    const double CameraDistance=FVector::Dist(Eye,Tip);
    // World-space motion streak with a small projected width floor. A
    // subpixel streak otherwise disappears in temporal AA at town scale.
    const double Wide=FMath::SmoothStep(3200.,19500.,CameraDistance);
    const float Exposure=FMath::Min(.014f,float((475.+1190.*Wide)*R.Flight/FMath::Max(1.,Length)));
    const auto Tail=Point((T-Exposure)/R.Flight);
    const double Width=FMath::Clamp(CameraDistance*(.00146+.00092*Wide),1.05,92.);
    FX.Hot.Streak(Tail,Tip,Width*2.05,.21f+float(.115*Wide));
    FX.Hot.Streak(FMath::Lerp(Tail,Tip,.18),Tip,Width,(R.Heavy?.68f:.61f)+float(.15*Wide));
}

void DrawGrains(FCombatFireState& FX,const FRound& R,const FQuat& Frame,float T,float Scale,float Gravity)
{
    if(T>.55f)return;
    const bool Metal=R.Surface==ESurface::Metal;
    const bool Wood=R.Surface==ESurface::Wood;
    const bool Soil=R.Surface==ESurface::Earth || R.Surface==ESurface::Ground;
    const int Count=Soil?29:Metal?13:17;
    FRandomStream Random(FMath::RoundToInt(R.Seed*9241.f));
    for(int I=0;I<Count;++I)
    {
        const double A=I*2.39996+Random.FRandRange(-.46f,.46f);
        const float Speed=Random.FRandRange(163.f,739.f)*Scale;
        const float Lift=Random.FRandRange(.19f,1.86f);
        const float Radius=Random.FRandRange(.069f,.247f)*Scale;
        const float Life=Random.FRandRange(.21f,.54f);
        const bool Hot=Metal?I<9:!Soil && !Wood && I<3 && R.Seed<58.f;
        const auto Dir=Frame.RotateVector(FVector(.40+FMath::Cos(A),FMath::Sin(A),Lift).GetSafeNormal());
        const float L=Hot?.12f:Life;
        if(T>=L)continue;
        auto Position=[&](float Age)
        {
            const double Coeff=Hot?6.5:3.37;
            const double F=(1.-FMath::Exp(-Coeff*Age))/Coeff;
            return R.End+R.Normal*.55+Dir*(Speed*(Hot?2.8:1.)*F)+FVector(0,0,Gravity*(Age-F)/Coeff);
        };
        const FVector Tip=Position(T);
        if((Tip-R.End).Dot(R.Normal)<.1)continue;
        if(Hot)
        {
            FX.Hot.Streak(Position(FMath::Max(0.f,T-.018f)),Tip,.83+Scale*.38,.98f*(1.f-T/L));
            continue;
        }
        const float Size=Radius*(1.-FMath::SmoothStep(.52f*L,L,T));
        const float Albedo=Wood?-.21f:R.Surface==ESurface::Earth?-.062f:
            Soil && I%3==0?-.067f:Soil && I%2?.57f:.145f;
        const FQuat Spin=FQuat(R.Normal,T*(13.+I*1.48))*FQuat::FindBetweenNormals(FVector::ForwardVector,Dir);
        FX.Solid.Add(Spin,Tip,FVector(Wood?2.9:1.22,.78,1.14)*Size,Albedo);
    }
}
}

void UCombatEffectsComponent::RenderGunEffects(const ACombatBattleSimulation& Sim,float Now)
{
    using namespace CombatGunFX;
    if(!GunFX)return;
    auto& FX=*GunFX;
    FX.Rounds.RemoveAll([Now](const FRound& R){return Now>R.At+R.Flight+.87f;});
    for(int32 I=0;I<FX.Prints.Num();++I)
    {
        auto& Print=FX.Prints[I];
        if(!Strikes[I]->IsVisible())continue;
        const float T=Now-Print.Born;
        if(!Print.Ink.IsValid() || !Print.On.IsValid() || !Print.On->IsVisible() || T>=4.f)
            Strikes[I]->SetVisibility(false);
        else if(T>1.6f)Print.Ink->SetScalarParameterValue(TEXT("Strength"),1.f-FMath::SmoothStep(1.6f,4.f,T));
    }
    FVector Eye=FVector::ZeroVector;
    FRotator View;
    if(auto* PC=GetWorld()->GetFirstPlayerController())PC->GetPlayerViewPoint(Eye,View);
    int Used=0;
    auto Gas=[&](const FRound& R,ESurface Mode,FQuat Axes,FVector Base,FVector Mid,FVector Half,
                 float T,float Scale,float Power)
    {
        if(Power<.012f || FVector::DistSquared(Eye,Base)>FMath::Square(53000.))return;
        const bool New=Used>=Powder.Num();
        auto* Part=Acquire(Powder,Used++);
        if(New)
        {
            Part->SetStaticMesh(ImpactBox);
            auto* Instance=Part->CreateDynamicMaterialInstance(0,PowderMaterial);
            if(!Instance)return;
            Instance->SetTextureParameterValue(TEXT("Eddies"),ImpactEddies);
            Instance->SetScalarParameterValue(TEXT("EddyTexel"),1.f/ImpactEddies->SizeX);
            if(GroundColour)Instance->SetTextureParameterValue(TEXT("Terrain"),GroundColour);
        }
        auto* M=Cast<UMaterialInstanceDynamic>(Part->GetMaterial(0));
        if(!M)return;
        const auto Center=Base+Axes.RotateVector(Mid);
        Part->SetWorldTransform(FTransform(Axes,Center,Half*.02));
        M->SetVectorParameterValue(TEXT("BasisZ"),Vec(Axes.GetAxisZ()));
        M->SetVectorParameterValue(TEXT("BasisX"),Vec(Axes.GetAxisX()));
        M->SetVectorParameterValue(TEXT("Sun"),Vec(Axes.UnrotateVector(FX.ToSun)));
        M->SetVectorParameterValue(TEXT("Offset"),Vec(Mid));
        M->SetVectorParameterValue(TEXT("Extent"),Vec(Half));
        M->SetVectorParameterValue(TEXT("Shape"),FLinearColor(float(Mode),T,Scale));
        if(Mode==ESurface::Ground)
        {
            const bool Mapped=GroundSpan>0 && FMath::Max(FMath::Abs(R.End.X),FMath::Abs(R.End.Y))<.5*GroundSpan;
            M->SetVectorParameterValue(TEXT("GroundSample"),Mapped?
                FLinearColor(.5+R.End.X/GroundSpan,.5+R.End.Y/GroundSpan,1.f):FLinearColor(.5f,.5f,0.f));
        }
        M->SetScalarParameterValue(TEXT("Seed"),R.Seed);
        M->SetScalarParameterValue(TEXT("Power"),Power);
    };
    for(auto& R:FX.Rounds)
    {
        const float Elapsed=FMath::Max(0.f,Now-R.At);
        const float Age=FMath::Max(.007f,Elapsed);
        const float T=R.First && Age<.075f?FMath::Min(Age,.012f):Age;
        R.First=false;
        DrawRound(FX,R,Eye,T);
        if(T<.64f)
        {
            const FVector Axis=(R.Aim-R.Start).GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
            const auto Axes=FRotationMatrix::MakeFromZ(Axis).ToQuat();
            const float Drift=FMath::SmoothStep(.0f,.18f,T);
            const FVector P=R.Start+(Sim.View().Wind*.43+FVector(0.,0.,45.))*(T*Drift);
            const float Power=(R.Heavy?1.07f:1.19f)*FMath::Exp(-T*4.6f)*(1.f-FMath::SmoothStep(.27f,.64f,T));
            const float Growth=1.f-FMath::Exp(-19.f*T);
            const float Width=19.f+Growth*14.f+T*48.f;
            const FVector Half(Width,Width,49.+27.*Growth+24.*T);
            Gas(R,ESurface::None,Axes,P,FVector(0.,0.,33.+Growth*13.+18.*T)*R.Size,Half*R.Size,T,R.Size,Power);
        }
        if(R.Surface==ESurface::None || Elapsed<R.Flight)continue;
        const float HitAge=FMath::Max(.006f,Elapsed-R.Flight);
        const bool Loose=R.Surface==ESurface::Ground || R.Surface==ESurface::Earth;
        const bool Metal=R.Surface==ESurface::Metal;
        const float Scale=R.Size*(Loose?1.02f:Metal?.54f:R.Surface==ESurface::Paving?.73f:.76f);
        const float Life=Loose?.86f:Metal?.33f:.64f;
        const float Power=(Loose?1.67f:Metal?.51f:1.34f)*(1.f-FMath::SmoothStep(.08f,Life,HitAge))*FMath::Exp(-HitAge*2.35f);
        const FVector Direction=(R.End-R.Start).GetSafeNormal();
        const FVector Tangent=FVector::VectorPlaneProject(Direction,R.Normal);
        const FQuat Frame=FRotationMatrix::MakeFromZX(R.Normal,Tangent.IsNearlyZero()?
            (FMath::Abs(R.Normal.Z)<.93?FVector::UpVector:FVector::ForwardVector):Tangent).ToQuat();
        const float Drift=HitAge*FMath::SmoothStep(.032f,.33f,HitAge);
        const FVector P=R.End+(FVector::VectorPlaneProject(Sim.View().Wind,R.Normal)*.45+FVector(0.,0.,28.))*Drift;
        const float Fan=(Loose?94.f:73.f)*(1.f-FMath::Exp(-36.f*HitAge));
        const float Width=FMath::Max(30.f+64.f*HitAge,HitAge<.19f?Fan:54.f+36.f*HitAge);
        Gas(R,R.Surface,Frame,P,FVector(5.,0.,43.)*Scale,FVector(Width,Width,65.+28.*HitAge)*Scale,HitAge,Scale,Power);
        if(FVector::DistSquared(Eye,R.End)<FMath::Square(12500.))
            DrawGrains(FX,R,Frame,HitAge,Scale,GetWorld()->GetGravityZ());
        if(!R.Struck && R.Receiver.IsValid() && StrikeMaterial && FVector::DistSquared(Eye,R.End)<FMath::Square(9500.))
        {
            R.Struck=true;
            const int32 Slot=FX.NextPrint++%48;
            if(!Strikes.IsValidIndex(Slot))
            {
                auto* D=NewObject<UDecalComponent>(GetOwner());
                D->SetDecalMaterial(StrikeMaterial);
                D->SetFadeScreenSize(.001f);
                D->SetVisibility(false);
                D->RegisterComponent();
                D->CreateDynamicMaterialInstance();
                Strikes.Add(D);
            }
            auto* Mark=Strikes[Slot].Get();
            auto* M=Cast<UMaterialInstanceDynamic>(Mark->GetDecalMaterial());
            if(!M)continue;
            M->SetScalarParameterValue(TEXT("Seed"),R.Seed);
            M->SetScalarParameterValue(TEXT("Strength"),1.f);
            const float WidthCm=(Loose?18.f:8.f)*Scale;
            Mark->DecalSize=FVector(2.5,WidthCm,WidthCm*.87);
            Mark->SetWorldLocationAndRotation(R.End,(-R.Normal).Rotation());
            Mark->SetVisibility(true);
            Mark->MarkRenderStateDirty();
            if(!FX.Prints.IsValidIndex(Slot))FX.Prints.AddDefaulted();
            FX.Prints[Slot]={Now,R.Receiver,M};
        }
    }
    for(int I=Used;I<Powder.Num();++I)Powder[I]->SetVisibility(false);
    FX.Hot.Upload(Glints);
    FX.Solid.Upload(Flecks);
}
