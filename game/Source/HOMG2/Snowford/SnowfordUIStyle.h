#pragma once

#include "CoreMinimal.h"
#include "Snowford/SnowfordUILayout.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Fonts/SlateFontInfo.h"

namespace SnowfordUI
{
inline FBox2D Bounds(const Box& R)
{
    return FBox2D(FVector2D(R.x,R.y),FVector2D(R.x+R.w,R.y+R.h));
}
inline FLinearColor Ink(int R,int G,int B,float A=1.f)
{
    FLinearColor C=FLinearColor::FromSRGBColor(FColor(R,G,B));
    C.A=A;
    return C;
}
inline FLinearColor Paper() {return Ink(237,242,238);}
inline FLinearColor Muted() {return Ink(194,208,210);}
inline FLinearColor Amber() {return Ink(232,181,116);}
inline FLinearColor Team(int Side) {return Side==0?Ink(97,217,238):Ink(255,137,126);}
inline FLinearColor Warning() {return Ink(255,174,123);}
inline FLinearColor Panel() {return Ink(16,27,34,.84f);}
inline FLinearColor Divider() {return Ink(151,188,197,.38f);}
inline FSlateFontInfo Font(float PointSize,bool Bold=false)
{
    FSlateFontInfo F(GEngine->GetLargeFont(),FMath::Max(8,FMath::RoundToInt(PointSize)),
        Bold?FName(TEXT("Bold")):FName(TEXT("Regular")));
    // A dark, one-pixel keyline travels with the glyph on snow, smoke and roofs;
    // no full-screen glass pass, glow, font file or new atlas is required.
    F.OutlineSettings.OutlineSize=1;
    F.OutlineSettings.OutlineColor=Ink(10,17,22,.96f);
    return F;
}
}
