#pragma once

// Physical pixel rectangles. This header intentionally has no engine dependency:
// the same dimensions can be exercised on a machine without Unreal installed.
namespace SnowfordUI
{
struct Box { float x,y,w,h; };
inline constexpr float Smaller(float a,float b) {return a<b?a:b;}
inline constexpr float Larger(float a,float b) {return a>b?a:b;}
inline constexpr float Edge=18.f, Gap=6.f;
inline constexpr float Scale(float w,float h)
{
    return Smaller(w/548.f,Smaller(2.5f,Larger(.83f,Smaller(w/1536.f,h/864.f))));
}
inline constexpr Box ScoreBox(float w,float /*h*/,float s)
{
    return {(w-256*s)*.5f,Edge*s,256*s,32*s};
}
inline constexpr Box PhaseBox(float /*w*/,float /*h*/,float s)
{
    return {Edge*s,Edge*s,112*s,28*s};
}
inline constexpr Box HintBox(float w,float h,float s)
{
    return {(w-446*s)*.5f,h-50*s,446*s,30*s};
}
inline constexpr Box ResultBox(float w,float h,float s)
{
    s=Smaller(s,Smaller(w/420.f,h/176.f));
    return {(w-384*s)*.5f,h-140*s,384*s,120*s};
}
struct Dock { Box identity,actions,tip; };
inline constexpr Dock OrderDock(float w,float h,float s,bool extended)
{
    const float span=extended?514.f:392.f;
    const Box actions{w-(Edge+span)*s,h-(Edge+42)*s,span*s,42*s};
    const Box tip{w-(Edge+388)*s,actions.y-(30+Gap)*s,388*s,30*s};
    // Stack only when a narrow editor viewport can't fit the two edge docks.
    const bool stacked=(Edge+232+Gap)*s>actions.x;
    return {{Edge*s,stacked?tip.y-(42+Gap)*s:actions.y,232*s,42*s},actions,tip};
}
// Distortion is purely decorative: full strength only at the outermost 22%.
// It never moves screen-space picking rectangles or world projections.
inline constexpr float Periphery(float x,float width)
{
    if(width<=0)return 0;
    const float dx=x*2/width-1;
    const float t=Smaller(1.f,Larger(0.f,((dx<0?-dx:dx)-.56f)/.44f));
    return t*t;
}
}
