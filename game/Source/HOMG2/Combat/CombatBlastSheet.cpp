#include "Combat/CombatBlastSheet.h"

#include "Algo/BinarySearch.h"
#include "Combat/CombatBattle.h"
#include "Combat/CombatEffectsComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/PackageName.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#endif
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
constexpr const TCHAR* SheetFolder=TEXT("/Game/Combat/FX/BlastSheets/");

template<typename T>
T* LoadLocalSheetAsset(const TCHAR* Name)
{
    const FString Path=FString(SheetFolder)+Name;
    return FPackageName::DoesPackageExist(Path)?LoadObject<T>(nullptr,*Path):nullptr;
}

bool LoadTakes(TArray<TObjectPtr<UCombatBlastSheet>>& Target,std::initializer_list<const TCHAR*> Names)
{
    TArray<TObjectPtr<UCombatBlastSheet>> Takes;
    for(const auto* Name:Names)
    {
        auto* Sheet=LoadLocalSheetAsset<UCombatBlastSheet>(Name);
        if(!Sheet || !Sheet->IsReady())
        {
            UE_LOG(LogCombat,Error,TEXT("Missing or outdated take %s. Import the prepared blast sheets."),Name);
            return false;
        }
        Takes.Add(Sheet);
    }
#if WITH_EDITOR
    // A first editor load may still be building BC7. Do this once for the
    // selected set, never advance a take while its texture is a placeholder.
    TArray<UTexture*> Pending;
    for(const auto& Sheet:Takes)
        for(auto* Texture:{Sheet->ColorAtlas.Get(),Sheet->LightAtlas.Get(),Sheet->MotionAtlas.Get(),Sheet->GroundAtlas.Get()})
            if(Texture->IsCompiling())Pending.Add(Texture);
    if(!Pending.IsEmpty())FTextureCompilingManager::Get().FinishCompilation(Pending);
#endif
    Target=MoveTemp(Takes);
    return true;
}

uint32 TakeSeed(const FVector& Origin,float Born)
{
    // Same identity after a pool reorder, replay or camera cut. No AI RNG.
    const FIntVector Cell(FMath::RoundToInt(Origin.X),FMath::RoundToInt(Origin.Y),FMath::RoundToInt(Origin.Z));
    return HashCombine(GetTypeHash(Cell),GetTypeHash(FMath::RoundToInt(Born*120.f)));
}
}

bool UCombatBlastSheet::IsReady() const
{
    if(!ColorAtlas || !LightAtlas || !MotionAtlas || !GroundAtlas || Columns<=0 || Rows<=0 ||
        FrameTimes.Num()<2 || FrameTimes.Num()>Columns*Rows || FrameTimes[0]!=0.f ||
        FrameTimes.Last()!=1.f || !(Duration>0.f) || !(AspectRatio>0.f) || !(ContentWidth>0.f) ||
        SpeedCurve.Num()!=5 || !(SpeedCurve[3]<=SpeedCurve[4]) ||
        (SpeedCurve[4]-SpeedCurve[3]<1.f && (SpeedCurve[0]!=SpeedCurve[1] || SpeedCurve[1]!=SpeedCurve[2])) ||
        !FMath::IsFinite(Duration) || !FMath::IsFinite(AspectRatio) || ContentWidth>1.f)return false;
    for(float Value:SpeedCurve)if(!FMath::IsFinite(Value) || Value<=0.f)return false;
    for(int32 I=1;I<FrameTimes.Num();++I)
        if(!(FrameTimes[I]>FrameTimes[I-1]))return false;
    return true;
}

void UCombatBlastSheet::Bind(UMaterialInstanceDynamic& Material) const
{
    Material.SetTextureParameterValue(TEXT("ColorAtlas"),ColorAtlas);
    Material.SetTextureParameterValue(TEXT("LightAtlas"),LightAtlas);
    Material.SetTextureParameterValue(TEXT("MotionAtlas"),MotionAtlas);
    Material.SetTextureParameterValue(TEXT("GroundAtlas"),GroundAtlas);
    Material.SetVectorParameterValue(TEXT("Layout"),FLinearColor(Columns,Rows,FrameTimes.Num()-1));
    Material.SetVectorParameterValue(TEXT("PivotUV"),FLinearColor(OriginUV.X,OriginUV.Y,AspectRatio));
    Material.SetVectorParameterValue(TEXT("MotionDepth"),FLinearColor(FlowScale,DepthRange.X,DepthRange.Y));
}

float UCombatBlastSheet::FrameAt(float Progress) const
{
    const int32 Last=FrameTimes.Num()-1;
    if(Progress<=0.f || Last<=0)return 0.f;
    if(Progress>=1.f)return float(Last);
    const int32 Next=Algo::UpperBound(FrameTimes,Progress);
    return float(Next-1)+(Progress-FrameTimes[Next-1])/(FrameTimes[Next]-FrameTimes[Next-1]);
}

float UCombatBlastSheet::OpacityAt(float Progress,float U,float V) const
{
    constexpr int32 Area=MaskSide*MaskSide;
    if(DirectorOpacity.IsEmpty() || DirectorOpacity.Num()!=FrameTimes.Num()*Area ||
        U<=0.f || U>=1.f || V<=0.f || V>=1.f)return 0.f;
    const float X=FMath::Clamp(U*MaskSide-.5f,0.f,float(MaskSide-1));
    const float Y=FMath::Clamp(V*MaskSide-.5f,0.f,float(MaskSide-1));
    const int32 I=FMath::Min(int32(X),MaskSide-2),J=FMath::Min(int32(Y),MaskSide-2);
    const auto Sample=[&](int32 Frame)
    {
        const auto* Row=DirectorOpacity.GetData()+Frame*Area+J*MaskSide+I;
        return FMath::Lerp(FMath::Lerp(float(Row[0]),float(Row[1]),X-I),
            FMath::Lerp(float(Row[MaskSide]),float(Row[MaskSide+1]),X-I),Y-J)/255.f;
    };
    const float At=FrameAt(Progress);
    const int32 First=int32(At);
    return FMath::Lerp(Sample(First),Sample(FMath::Min(First+1,FrameTimes.Num()-1)),At-First);
}

// Integral of a one-second smooth transition centered at Centre. The
// supplied two transitions never overlap, so the elapsed trajectory is
// analytic and stays stable under pause, frame drops and slot recycling.
static float RateRamp(float Age,float Centre)
{
    const float U=Age-Centre+.5f;
    if(U<=0.f)return 0.f;
    if(U>=1.f)return U-.5f;
    return U*U*U*(1.f-.5f*U);
}

FCombatBurstTiming FCombatBurstTiming::For(const UCombatBlastSheet& Take,ECombatExplosionStyle Style,bool Rocket)
{
    FCombatBurstTiming P;
    P.Rate=FVector3f(Take.SpeedCurve[0],Take.SpeedCurve[1],Take.SpeedCurve[2]);
    P.Transition=FVector2f(Take.SpeedCurve[3],Take.SpeedCurve[4]);
    if(Style==ECombatExplosionStyle::Vehicle)
    {
        P.Size=1.f;
        P.Reach=8.f/1.3f;
        P.Dome=9.2f;
        P.Span=11.f;
        P.Duration=Take.Duration/.85f;
        P.Tail=.82f;
    }
    else if(Style==ECombatExplosionStyle::HeavyArtillery || Style==ECombatExplosionStyle::AirBomb)
    {
        const bool Air=Style==ECombatExplosionStyle::AirBomb;
        P.bHeavy=true;
        P.Size=Air?2.85f:2.35f;
        P.Reach=Air?30.f:7.4f*P.Size;
        P.Dome=Air?31.1f:18.4f;
        P.Span=Take.ColumnSpan;
        P.Duration=Take.Duration*(Air?FMath::Sqrt(1.2f):1.f);
        P.Tail=.92f;
    }
    else
    {
        P.Size=Rocket?1.4f:1.15f;
        P.Reach=P.Size*(Rocket?3.f:2.4f);
        P.Span=8.6f*P.Size;
        P.Duration=Take.Duration/(Rocket?1.12f:1.55f);
    }
    // The reference normalises by 16 midpoint samples. Its constant
    // tier multiplier cancels out between numerator and denominator.
    float Sum=0.f;
    for(int I=0;I<16;++I)
    {
        const float T=(I+.5f)*P.Duration/16.f;
        const float A=FMath::SmoothStep(P.Transition.X-.5f,P.Transition.X+.5f,T);
        const float B=FMath::SmoothStep(P.Transition.Y-.5f,P.Transition.Y+.5f,T);
        Sum+=FMath::Lerp(FMath::Lerp(P.Rate.X,P.Rate.Y,A),P.Rate.Z,B);
    }
    P.Normalization=Sum*P.Duration/16.f;
    P.SmokeSpan=P.bHeavy?12.6f*P.Size*.89f*.94f:P.Span*.62f;
    const float Stretch=FMath::Pow(FMath::Clamp(P.SmokeSpan/6.f,.35f,4.f),1.f/3.f);
    P.Hold=1.4f*Stretch*(P.bHeavy?2.2f:1.f);
    P.SmokeLife=.2f+P.Hold+9.f*Stretch;
    // Allow the last of 34 delayed puffs to finish. The larger columns
    // have their own long-lived residual emitter.
    P.Life=FMath::Max(P.Duration,P.bHeavy?28.f:FCombatBlast::MaximumLifetime);
    return P;
}

float FCombatBurstTiming::Progress(float Age) const
{
    if(Age<=0.f)return 0.f;
    if(Age>=Duration)return 1.f;
    return FMath::Clamp((Age*Rate.X+(Rate.Y-Rate.X)*RateRamp(Age,Transition.X)+
        (Rate.Z-Rate.Y)*RateRamp(Age,Transition.Y))/Normalization,0.f,1.f);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlastSheetClockTest,"HOMG2.FX.BlastSheetClock",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FBlastSheetClockTest::RunTest(const FString&)
{
    auto* Take=NewObject<UCombatBlastSheet>();
    TestFalse(TEXT("Missing textures and frame clock invalidate the take"),Take->IsReady());
    Take->FrameTimes={0.f,.125f,.25f,1.f};
    TestEqual(TEXT("Clamp before the first frame"),Take->FrameAt(-.1f),0.f);
    TestEqual(TEXT("An exact key is not rounded up"),Take->FrameAt(.25f),2.f);
    TestEqual(TEXT("Dense early frames"),Take->FrameAt(.0625f),.5f);
    TestEqual(TEXT("Sparse late frames"),Take->FrameAt(.625f),2.5f);
    TestEqual(TEXT("Never enter unused tail cells"),Take->FrameAt(1.1f),3.f);
    Take->Duration=6.9980833f;
    Take->SpeedCurve={2.45f,.58f,.21f,1.4f,3.8f};
    const auto Rocket=FCombatBurstTiming::For(*Take,ECombatExplosionStyle::Standard,true);
    const auto Frag=FCombatBurstTiming::For(*Take,ECombatExplosionStyle::Standard,false);
    TestTrue(TEXT("Tier speed sets duration, including the tail"),
        FMath::IsNearlyEqual(Rocket.Duration,6.24829f,.001f) && FMath::IsNearlyEqual(Frag.Duration,4.51489f,.001f));
    TestTrue(TEXT("Cinder is in the fireball at 200 ms and the embers at 500 ms"),
        FMath::IsNearlyEqual(Rocket.Progress(.2f)*83.f,7.61694f,.001f) &&
        FMath::IsNearlyEqual(Rocket.Progress(.5f)*83.f,19.04234f,.001f));
    TestTrue(TEXT("The two-second plume is still before the dissolve"),
        FMath::IsNearlyEqual(Rocket.Progress(2.f),.70757f,.001f) && Rocket.Progress(2.f)<Rocket.Tail);
    TestTrue(TEXT("Residual smoke outlives the last frame"),Rocket.Life>Rocket.Duration &&
        Rocket.Progress(-1.f)==0.f && Rocket.Progress(Rocket.Duration)==1.f);
    Take->SpeedCurve={1.85f,.62f,.22f,2.f,4.f};
    const auto Snap=FCombatBurstTiming::For(*Take,ECombatExplosionStyle::Standard,true);
    TestTrue(TEXT("Snap has its own leading rate"),FMath::IsNearlyEqual(Snap.Progress(.2f)*83.f,5.65224f,.001f));
    for(int32 I=1;I<=600;++I)
        if(Rocket.Progress(I/90.f)<Rocket.Progress((I-1)/90.f) || Snap.Progress(I/90.f)<Snap.Progress((I-1)/90.f))
        {
            AddError(TEXT("Source clock ran backwards during a speed transition"));
            break;
        }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatBurstContentTest,"HOMG2.FX.BlastSheetContent",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FCombatBurstContentTest::RunTest(const FString&)
{
    using EStyle=ECombatExplosionStyle;
    struct FExpected {const TCHAR* Name; EStyle Style; float Width,Seconds;};
    const FExpected Cases[]={
        {TEXT("Snap"),EStyle::Standard,12.04f,6.25f},
        {TEXT("Cinder"),EStyle::Standard,12.04f,6.248f},
        {TEXT("Smoulder"),EStyle::Vehicle,11.f,8.942f},
        {TEXT("Ember"),EStyle::Vehicle,11.f,8.937f},
        {TEXT("Shell58"),EStyle::HeavyArtillery,41.6f,10.05f},
        {TEXT("Shell63"),EStyle::HeavyArtillery,54.2f,10.05f},
        {TEXT("Bomb25"),EStyle::AirBomb,53.8f,12.05f},
        {TEXT("Bomb61"),EStyle::AirBomb,64.2f,11.009f},
        {TEXT("Screen1"),EStyle::SmokeScreen,0.f,25.f},
        {TEXT("Screen3"),EStyle::SmokeScreen,0.f,25.f},
        {TEXT("Screen4"),EStyle::SmokeScreen,0.f,25.f}
    };
    int32 Count=0;
    for(const auto& C:Cases)
    {
        auto* Take=LoadLocalSheetAsset<UCombatBlastSheet>(*(FString(TEXT("DA_Blast_"))+C.Name));
        if(!TestTrue(FString::Printf(TEXT("Ready take %s"),C.Name),Take && Take->IsReady()))continue;
        Count+=Take->FrameTimes.Num();
        const FString Prefix=FString(TEXT("T_Blast_"))+C.Name;
        TestTrue(FString::Printf(TEXT("All passes belong to %s"),C.Name),
            Take->ColorAtlas->GetName()==Prefix+TEXT("_Color") && Take->LightAtlas->GetName()==Prefix+TEXT("_Light") &&
            Take->MotionAtlas->GetName()==Prefix+TEXT("_Flow") && Take->GroundAtlas->GetName()==Prefix+TEXT("_Ground"));
        if(C.Style==EStyle::SmokeScreen)
        {
            TestTrue(TEXT("Tactical source duration"),FMath::IsNearlyEqual(Take->Duration,C.Seconds,.01f));
            continue;
        }
        const auto Profile=FCombatBurstTiming::For(*Take,C.Style,true);
        TestTrue(FString::Printf(TEXT("Dimensions and playback rate for %s"),C.Name),
            FMath::IsNearlyEqual(Profile.Span,C.Width,.01f) && FMath::IsNearlyEqual(Profile.Duration,C.Seconds,.01f));
        TestTrue(FString::Printf(TEXT("Last cell for %s"),C.Name),
            Take->FrameAt(Profile.Progress(Profile.Duration))==Take->FrameTimes.Num()-1);
        if(C.Style==EStyle::Standard)
        {
            TestTrue(TEXT("Director can read the early fireball and the clear edge of each take"),
                Take->OpacityAt(Profile.Progress(.32f),.5f,.76f)>.55f &&
                Take->OpacityAt(Profile.Progress(.32f),.01f,.76f)<.05f &&
                Take->OpacityAt(1.f,.5f,.98f)<.05f);
            const auto Grenade=FCombatBurstTiming::For(*Take,C.Style,false);
            TestTrue(TEXT("Grenade playback is independent of RPG size and speed"),
                FMath::IsNearlyEqual(Grenade.Span,9.89f,.01f) && FMath::IsNearlyEqual(Grenade.Duration,4.515f,.01f));
        }
    }
    TestEqual(TEXT("All supplied clip frames"),Count,1016);
    return true;
}
#endif

void UCombatEffectsComponent::PrepareBlastSheets()
{
    ScreenMaterial=LoadLocalSheetAsset<UMaterialInterface>(TEXT("M_ScreenSheet"));
    SheetMaterial=LoadLocalSheetAsset<UMaterialInterface>(TEXT("M_BlastSheet"));
    PuffMaterial=LoadLocalSheetAsset<UMaterialInterface>(TEXT("M_BlastPuff"));
    ChunkMaterial=LoadLocalSheetAsset<UMaterialInterface>(TEXT("M_BlastChunk"));
    EmberMaterial=LoadLocalSheetAsset<UMaterialInterface>(TEXT("M_BlastEmber"));
    if(GetOwner()->IsA<ACombatBattleSimulation>())PrepareScreens();
    if(!SheetMaterial || !PuffMaterial || !ChunkMaterial || !EmberMaterial || !PuffPlane)
    {
        UE_LOG(LogCombat,Error,TEXT("Missing blast materials. Run import_blast_sheets.py before playing."));
        SheetMaterial=nullptr;
        return;
    }
    SetExplosionStyle(ECombatExplosionStyle::Standard);
#if WITH_EDITOR
    for(auto* M:{SheetMaterial.Get(),ScreenMaterial.Get(),PuffMaterial.Get(),ChunkMaterial.Get(),EmberMaterial.Get()})
        if(M && !M->IsComplete())M->CacheShaders(EMaterialShaderPrecompileMode::Background);
#endif
    UE_LOG(LogCombat,Display,TEXT("Blast sheets loaded: impacts=%d screens=%d"),BlastSheets.Num(),ScreenSheets.Num());
}

void UCombatEffectsComponent::PrepareScreens()
{
    if(bScreensPrepared || !ScreenMaterial)return;
    bScreensPrepared=true;
    if(!FParse::Param(FCommandLine::Get(),TEXT("HOMG2ProceduralSmoke")))
        LoadTakes(ScreenSheets,{TEXT("DA_Blast_Screen1"),TEXT("DA_Blast_Screen3"),TEXT("DA_Blast_Screen4")});
}

void UCombatEffectsComponent::SetExplosionStyle(ECombatExplosionStyle Style)
{
    if(Style==ECombatExplosionStyle::SmokeScreen || Style==ECombatExplosionStyle::SmokePuffs)
    {
        PrepareScreens();
        return;
    }
    if(!SheetMaterial || (ExplosionStyle==Style && UsesBlastSheets()))return;
    // Extra cinematic sets are loaded only by an actor that opts in.
    bool Loaded=false;
    switch(Style)
    {
    case ECombatExplosionStyle::Vehicle:
        Loaded=LoadTakes(BlastSheets,{TEXT("DA_Blast_Smoulder"),TEXT("DA_Blast_Ember")});
        break;
    case ECombatExplosionStyle::HeavyArtillery:
        Loaded=LoadTakes(BlastSheets,{TEXT("DA_Blast_Shell58"),TEXT("DA_Blast_Shell63")});
        break;
    case ECombatExplosionStyle::AirBomb:
        Loaded=LoadTakes(BlastSheets,{TEXT("DA_Blast_Bomb25"),TEXT("DA_Blast_Bomb61")});
        break;
    default:
        Loaded=LoadTakes(BlastSheets,{TEXT("DA_Blast_Snap"),TEXT("DA_Blast_Cinder")});
        break;
    }
    if(Loaded && (Style==ECombatExplosionStyle::HeavyArtillery || Style==ECombatExplosionStyle::AirBomb))
    {
        for(const auto& Sheet:BlastSheets)
            if(!(Sheet->ColumnSpan>0.f) || !FMath::IsFinite(Sheet->ColumnSpan))Loaded=false;
        if(!Loaded)UE_LOG(LogCombat,Error,TEXT("Large take is missing its capture span"));
    }
    ExplosionStyle=Style;
    if(!Loaded)BlastSheets.Reset();
}

uint32 UCombatEffectsComponent::BurstSeed(const FCombatBlast& Blast) const
{
    return GetOwner()->IsA<ACombatBattleSimulation>()?TakeSeed(Blast.Origin,Blast.Born):BlastVariation;
}

UCombatBlastSheet* UCombatEffectsComponent::SelectBlastSheet(const FCombatBlast& Blast) const
{
    if(!UsesBlastSheets())return nullptr;
    uint32 Index=BurstSeed(Blast);
#if WITH_EDITOR
    static const int32 Override=[]()
    {
        int32 Value=-1;
        FParse::Value(FCommandLine::Get(),TEXT("BlastTake="),Value);
        return Value;
    }();
    if(Override==0 || Override==1)Index=Override;
#endif
    return BlastSheets[Index%2].Get();
}

float UCombatEffectsComponent::BlastDuration(const FCombatBlast& Blast) const
{
    const auto* Take=SelectBlastSheet(Blast);
    return Take?FCombatBurstTiming::For(*Take,ExplosionStyle,Blast.Kind==ECombatPayload::RPG).Life:0.f;
}

void UCombatEffectsComponent::UpdateScreen(const FCombatSmoke& Cloud,float Now,const FVector& Wind,bool bPuffs)
{
    if(Now<Cloud.Born || Now-Cloud.Born>=Cloud.Lifetime)
    {
        Reset();
        return;
    }
    if(ScreenMaterial && ImpactEddies)RenderScreen(0,Cloud,Now,Wind,bPuffs || ScreenSheets.IsEmpty());
    else Volume(0,Cloud.Center(Now),Cloud.Extent(Now),Now-Cloud.Born,Cloud.Density(Now),false);
}

void UCombatEffectsComponent::RenderScreen(int32 Index,const FCombatSmoke& Cloud,float Now,const FVector& Wind,bool bPuffs)
{
    const uint32 Seed=TakeSeed(Cloud.Origin,Cloud.Born);
    const uint32 Take=GetOwner()->IsA<ACombatBattleSimulation>()?Seed:BlastVariation;
    const auto* Sheet=bPuffs?nullptr:ScreenSheets[Take%ScreenSheets.Num()].Get();
    const bool NewSlot=!Screens.IsValidIndex(Index);
    auto* Mesh=Acquire(Screens,Index);
    if(NewSlot)
    {
        Mesh->SetStaticMesh(ImpactBox);
        Mesh->CreateDynamicMaterialInstance(0,ScreenMaterial);
    }
    auto* Mat=Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
    if(!Mat)return;
    const float Age=Now-Cloud.Born;
    const float Radius=Cloud.Radius(Now)*.01f;
    const float Height=Radius*.26f;
    const float Phase=Age/FCombatSmoke::Lifetime;
    // Use the active, rolling section as soon as the canister starts venting.
    // Position, growth and final fade follow the tactical screen exactly.
    const float Progress=FMath::Lerp(.086f,.925f,Phase);
    Mesh->SetWorldLocation(Cloud.Origin+FVector(0.,0.,Height*100.));
    Mesh->SetWorldScale3D(FVector(Radius*3.25f));
    if(NewSlot)
    {
        Mat->SetTextureParameterValue(TEXT("Eddies"),ImpactEddies);
        Mat->SetVectorParameterValue(TEXT("Sun"),FLinearColor(ScreenSun));
    }
    if(Sheet && Mat->K2_GetTextureParameterValue(TEXT("ColorAtlas"))!=Sheet->ColorAtlas)
        Sheet->Bind(*Mat);
    if(Sheet && UE_LOG_ACTIVE(LogCombat,Verbose))
    {
        bool bLogged=false;
        LoggedScreens.Add(TPair<int32,float>(Cloud.Owner,Cloud.Born),&bLogged);
        if(!bLogged)UE_LOG(LogCombat,Verbose,TEXT("Smoke sheet %s at %s owner=%d born=%.3f"),
            *Sheet->GetName(),*Cloud.Origin.ToString(),Cloud.Owner,Cloud.Born);
    }
    Mat->SetScalarParameterValue(TEXT("ScreenMode"),bPuffs?2.f:1.f);
    Mat->SetScalarParameterValue(TEXT("Seed"),float(Seed%65521)*.0137f);
    Mat->SetScalarParameterValue(TEXT("Age"),Age);
    Mat->SetScalarParameterValue(TEXT("FramePos"),Sheet?Sheet->FrameAt(Progress):0.f);
    Mat->SetScalarParameterValue(TEXT("Strength"),Cloud.Density(Now));
    Mat->SetScalarParameterValue(TEXT("SizeFactor"),Radius);
    Mat->SetScalarParameterValue(TEXT("Span"),Radius*2.01f);
    Mat->SetVectorParameterValue(TEXT("Source"),FLinearColor(0,0,-Height));
    Mat->SetVectorParameterValue(TEXT("Drift"),FLinearColor(Wind*.01));
}
