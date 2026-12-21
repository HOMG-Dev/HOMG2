#include "Combat/CombatAcoustics.h"
#include "Sound/SoundAttenuation.h"

void CombatAcoustics::Configure(USoundAttenuation& Asset,EReport Type)
{
    // True listener-to-source distance, including the height difference. Keep
    // the blast's low end audible farther out, but absorb its crack sooner.
    struct FKey
    {
        float Metres, GunGain, BlastGain, GunHz, BlastHz;
    };
    static constexpr FKey Keys[]={
        {   0, 1.00f, 1.00f, 19000, 18000},
        {  10,  .95f,  .96f, 16800, 15000},
        {  25,  .84f,  .86f, 10300,  8500},
        {  45,  .74f,  .76f,  6400,  4600},
        {  70,  .64f,  .67f,  4100,  2650},
        { 140,  .48f,  .51f,  2200,  1350},
        { 260,  .33f,  .36f,  1180,   760},
        { 500,  .19f,  .22f,   740,   480},
        { 900, .095f,  .13f,   510,   360},
        {1600, .035f, .055f,   380,   290},
        {2400,   0.f,   0.f,   300,   250}
    };
    const bool Contact=Type==EReport::Contact;
    const float Range=Contact?80.f:Keys[UE_ARRAY_COUNT(Keys)-1].Metres;
    constexpr float FloorHz=200.f, CeilingHz=20000.f;
    const bool Blast=Type==EReport::Blast;
    auto& Mix=Asset.Attenuation;
    Mix.bSpatialize=true;
    Mix.bAttenuate=true;
    Mix.AttenuationShape=EAttenuationShape::Sphere;
    Mix.AttenuationShapeExtents=FVector::ZeroVector;
    Mix.DistanceAlgorithm=EAttenuationDistanceModel::Custom;
    Mix.FalloffDistance=Range*100.f;
    Mix.bAttenuateWithLPF=true;
    Mix.AbsorptionMethod=EAirAbsorptionMethod::CustomCurve;
    Mix.bEnableLogFrequencyScaling=false;
    Mix.LPFRadiusMin=0.f;
    Mix.LPFRadiusMax=Mix.FalloffDistance;
    Mix.LPFFrequencyAtMin=CeilingHz;
    Mix.LPFFrequencyAtMax=FloorHz;
    Mix.HPFFrequencyAtMin=Mix.HPFFrequencyAtMax=20.f;

    // UE evaluates both curves for the living voice, including during a zoom.
    // In custom mode Y=0 is the lower frequency, regardless of endpoint order.
    auto* Gain=Mix.CustomAttenuationCurve.GetRichCurve();
    auto* Cutoff=Mix.CustomLowpassAirAbsorptionCurve.GetRichCurve();
    Gain->Reset();
    Cutoff->Reset();
    for(const auto& Key:Keys)
    {
        if(Key.Metres>Range)break;
        const float X=Key.Metres/Range;
        const float Hz=Blast?Key.BlastHz:Key.GunHz;
        const float Level=Contact?FMath::Clamp((80.f-Key.Metres)/35.f,0.f,1.f)/(1.f+.062f*Key.Metres)
                                 :(Blast?Key.BlastGain:Key.GunGain);
        Gain->AddKey(X,Level);
        Cutoff->AddKey(X,(Hz-FloorHz)/(CeilingHz-FloorHz));
    }
    if(Contact)
    {
        Gain->AddKey(1.f,0.f);
        Cutoff->AddKey(1.f,(3000.f-FloorHz)/(CeilingHz-FloorHz));
    }
}
