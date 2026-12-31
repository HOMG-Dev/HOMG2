#pragma once
#include "Combat/CombatTypes.h"

namespace CombatIntel
{
void Report(FCombatWorldState& State,int32 Squad,const FCombatContact& Contact,float LastFire=-1000.f);
void Hear(FCombatWorldState& State,FCombatFighter& Observer,int32 Source,FVector Origin,bool bIncoming);
void Deliver(FCombatWorldState& State);
bool Facing(const FCombatFighter& Observer,FVector At,float FullView,float CloseCm=500.f);
}
