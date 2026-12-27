// No Unreal SDK needed. Compile this file as a standalone C++17 executable.
#include "../../../Source/HOMG2/Snowford/SnowfordUILayout.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace UI = SnowfordUI;
static void Need(bool ok,const char* what)
{
    if(!ok){std::fprintf(stderr,"FAIL: %s\n",what);std::exit(1);}
}
static bool Near(float a,float b){return std::fabs(a-b)<.02f;}
static bool Inside(UI::Box r,float w,float h)
{
    return r.x>=0 && r.y>=0 && r.w>0 && r.h>0 && r.x+r.w<=w+.02f && r.y+r.h<=h+.02f;
}
static bool Separate(UI::Box a,UI::Box b)
{
    return a.x+a.w<=b.x || b.x+b.w<=a.x || a.y+a.h<=b.y || b.y+b.h<=a.y;
}
static void Check(int w,int h)
{
    const float s=UI::Scale(w,h);
    const auto score=UI::ScoreBox(w,h,s),phase=UI::PhaseBox(w,h,s);
    const auto result=UI::ResultBox(w,h,s),intro=UI::HintBox(w,h,s);
    Need(Inside(score,w,h)&&Inside(phase,w,h)&&Inside(result,w,h)&&Inside(intro,w,h),"visible fixed readouts");
    Need(Near(score.x+score.w*.5f,w*.5f) && Near(result.x+result.w*.5f,w*.5f),"center anchors");
    Need(Near(result.w/result.h,384.f/120.f),"result card aspect");
    Need(Separate(score,result)&&Separate(score,intro),"top vs bottom lanes");
    const bool phaseShown=phase.x+phase.w+UI::Gap*s<score.x;
    Need(!phaseShown || Separate(phase,score),"phase never obstructs score");
    Need(Near(UI::Periphery(0,w),1.f) && Near(UI::Periphery(w,w),1.f) &&
         Near(UI::Periphery(w*.5f,w),0.f) && Near(UI::Periphery(w*.25f,w),0.f),"flat center, restrained edges");
    for(bool extended:{false,true})
    {
        const auto d=UI::OrderDock(w,h,s,extended);
        Need(Inside(d.actions,w,h)&&Inside(d.tip,w,h)&&Inside(d.identity,w,h),"on-screen controls and help");
        Need(Separate(d.actions,d.identity)&&Separate(d.actions,d.tip)&&Separate(d.identity,d.tip),"all bottom cards separate");
        Need(Separate(score,d.tip)&&Separate(score,d.identity),"bottom cards clear the clock");
        // The three legacy actions (plus the existing optional slot) retain their spans.
        Need(101*s+(extended?410:288)*s<=d.actions.w,"rightmost button still inside its panel");
        Need(Near(w-d.actions.x-d.actions.w,UI::Edge*s),"right inset");
    }
    std::printf("%4dx%-4d  score=%6.1fx%-5.1f  result=%6.1fx%-5.1f  OK\n",w,h,score.w,score.h,result.w,result.h);
}
int main()
{
    Check(1280,720);Check(1920,1080);Check(1366,768);Check(1024,768);
    Check(640,900);Check(390,844);Check(2560,1080);
    std::puts("PASS: 7 viewport sizes, both standard and extended docks.");
}
