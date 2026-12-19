#pragma once
#include "CoreMinimal.h"

namespace SnowfordCamera
{
    constexpr double Minimum=285.;
    constexpr double Maximum=170000.;
    // Angle to the vertical. Smooth in log height so most of the change happens in town.
    inline double Tilt(double Z)
    {
        double T=FMath::Clamp(FMath::Loge(FMath::Max(Minimum,Z)/Minimum)/FMath::Loge(30000./Minimum),0.,1.);
        return FMath::Lerp(45.,30.,T*T*(3.-2.*T));
    }
    inline double Zoom(double Z,double Wheel)
    {
        return FMath::Clamp(Z*FMath::Pow(.856,Wheel),Minimum,Maximum);
    }
    inline double PanRate(double Z) {return 134.+Z*.78;}
    // Allow unrestricted vertical orbit, including continuous passage through
    // straight up and straight down. Normalize only to keep the value bounded.
    inline double MousePitch(double Pitch,double Pixels)
    {
        // Mouse Y is positive for an upward drag in the playable viewport.
        // Increase UE pitch so dragging upward raises the camera view.
        return FRotator::NormalizeAxis(Pitch+Pixels*.227);
    }
    inline double WrappedYaw(double Current,double Pixels)
    {
        return FRotator::NormalizeAxis(Current+Pixels*.227);
    }
}
