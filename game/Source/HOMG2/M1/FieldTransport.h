#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FieldTransport.generated.h"

// Movement is driven by the match clock, never by an arrival button.
UCLASS()
class HOMG2_API AFieldTransport : public AActor
{
    GENERATED_BODY()
public:
    AFieldTransport();
    static FVector Rear() { return FVector(-3700, 0, 65); }
    void Initialize(FGuid Id, bool bToHospital);
    bool StepTowards(FVector Destination);
    bool IsBlocked() const { return bBlocked; }
    FGuid GetMemberId() const { return MemberId; }
private:
    FGuid MemberId;
    bool bBlocked = false;
    bool bMedical = false;
    UPROPERTY() TObjectPtr<class UTextRenderComponent> Label;
};
