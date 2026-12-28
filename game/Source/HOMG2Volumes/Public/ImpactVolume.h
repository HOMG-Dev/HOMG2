#pragma once

#include "CoreMinimal.h"

class UTextureRenderTargetVolume;

namespace ImpactVolume
{
    HOMG2VOLUMES_API bool Available();
    HOMG2VOLUMES_API void BuildEddies(UTextureRenderTargetVolume* Detail);
}
