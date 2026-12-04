#include "M2/M2SceneIdentityActor.h"

AM2SceneIdentityActor::AM2SceneIdentityActor()
{
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = false;
}

FGuid AM2SceneIdentityActor::GetStableId() const
{
    FGuid ParsedId;
    FGuid::Parse(StableGuid, ParsedId);
    return ParsedId;
}

void AM2SceneIdentityActor::SetStableId(const FGuid& InStableId)
{
    StableGuid = InStableId.ToString(EGuidFormats::DigitsWithHyphens);
}
