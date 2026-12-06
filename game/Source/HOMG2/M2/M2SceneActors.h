#pragma once

#include "CoreMinimal.h"
#include "M2/M2SceneIdentityActor.h"
#include "M2/M2SceneTypes.h"
#include "M2SceneActors.generated.h"

class UBoxComponent;
class UMaterialInstanceDynamic;
class UNavModifierComponent;
class USplineComponent;
class USphereComponent;
class UStaticMeshComponent;
class UTextRenderComponent;

UCLASS()
class HOMG2_API AM2SceneMarkerActor : public AM2SceneIdentityActor
{
    GENERATED_BODY()

public:
    AM2SceneMarkerActor();

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    EM2SceneTeam GetTeam() const { return Team; }

    void SetTeam(EM2SceneTeam InTeam);
    void SetMarkerLabel(const FString& InLabel);
    virtual void OnConstruction(const FTransform& Transform) override;

protected:
    virtual void BeginPlay() override;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UStaticMeshComponent> MarkerMesh;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UTextRenderComponent> MarkerLabel;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    EM2SceneTeam Team = EM2SceneTeam::Neutral;

private:
    void RefreshVisual();

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> MarkerMaterial;
};

UCLASS()
class HOMG2_API AM2SceneSpawnPoint : public AM2SceneMarkerActor
{
    GENERATED_BODY()
};

UCLASS()
class HOMG2_API AM2SceneTarget : public AM2SceneMarkerActor
{
    GENERATED_BODY()
};

UCLASS()
class HOMG2_API AM2SceneBlocker : public AM2SceneIdentityActor
{
    GENERATED_BODY()

public:
    AM2SceneBlocker();

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    FVector GetBlockingExtent() const;

protected:
    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UStaticMeshComponent> BlockerMesh;
};

UCLASS()
class HOMG2_API AM2SceneCover : public AM2SceneIdentityActor
{
    GENERATED_BODY()

public:
    AM2SceneCover();

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    bool IsCoverAvailable() const { return bCoverAvailable && !IsHidden(); }

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    FVector GetCoverLocation() const;

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void SetCoverAvailable(bool bInAvailable);

    void SetCoverLocationOffset(const FVector& InOffset) { CoverLocationOffset = InOffset; }

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    UStaticMeshComponent* GetCoverMesh() const { return CoverMesh; }

protected:
    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UStaticMeshComponent> CoverMesh;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    FVector CoverLocationOffset = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    bool bCoverAvailable = true;
};

UCLASS()
class HOMG2_API AM2SceneWire : public AM2SceneIdentityActor
{
    GENERATED_BODY()

public:
    AM2SceneWire();

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    bool IsWireAvailable() const { return bWireAvailable && !IsHidden(); }

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    FVector GetWireExtent() const { return WireFootprintExtent; }

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    float GetTraversalCostMultiplier() const;

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    UBoxComponent* GetWireFootprint() const { return WireFootprint; }

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    UNavModifierComponent* GetWireNavModifier() const { return WireNavModifier; }

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void SetWireAvailable(bool bInAvailable);

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void SetWireExtent(const FVector& InExtent);

protected:
    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UBoxComponent> WireFootprint;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UNavModifierComponent> WireNavModifier;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UStaticMeshComponent> WirePostLeft;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UStaticMeshComponent> WirePostRight;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UStaticMeshComponent> WireBandLow;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UStaticMeshComponent> WireBandMiddle;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UStaticMeshComponent> WireBandHigh;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    FVector WireFootprintExtent = FVector(25.f, 400.f, 100.f);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    bool bWireAvailable = true;

private:
    void RefreshVisualTransforms();
};

UCLASS()
class HOMG2_API AM2SceneMine : public AM2SceneIdentityActor
{
    GENERATED_BODY()

public:
    AM2SceneMine();

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    EM2MineKind GetMineKind() const { return MineKind; }

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    EUnitTeam GetOwnerTeam() const { return OwnerTeam; }

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    float GetTriggerRadius() const { return TriggerRadius; }

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    bool IsConsumed() const { return bConsumed; }

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    bool IsArmed() const { return !bConsumed; }

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    bool IsTriggerEffectVisible() const;

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    USphereComponent* GetTriggerVolume() const { return TriggerVolume; }

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void SetMineKind(EM2MineKind InKind);

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void SetOwnerTeam(EUnitTeam InTeam);

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void SetTriggerRadius(float InRadius);

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void SetConsumed(bool bInConsumed);

    bool ContainsUnitLocation2D(const FVector& UnitLocation) const;

protected:
    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<USphereComponent> TriggerVolume;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UStaticMeshComponent> MineMesh;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UStaticMeshComponent> TriggerRingMesh;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UTextRenderComponent> MineLabel;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    EM2MineKind MineKind = EM2MineKind::AntiPersonnel;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    EUnitTeam OwnerTeam = EUnitTeam::Neutral;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    float TriggerRadius = 100.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    bool bConsumed = false;

private:
    void RefreshVisual();

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> MineMaterial;
};

UCLASS()
class HOMG2_API AM2SceneRoute : public AM2SceneIdentityActor
{
    GENERATED_BODY()

public:
    AM2SceneRoute();

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    bool IsAlternateRoute() const { return bAlternateRoute; }

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    TArray<FVector> GetRoutePoints() const;

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void SetAlternateRoute(bool bInAlternate);
    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void SetRoutePointsForSetup(const TArray<FVector>& WorldPoints);

protected:
    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<USplineComponent> RouteSpline;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    bool bAlternateRoute = false;
};

UCLASS()
class HOMG2_API AM2SceneDebugMarker : public AM2SceneIdentityActor
{
    GENERATED_BODY()

public:
    AM2SceneDebugMarker();

    void SetDebugText(const FString& InText) { DebugText = InText; }
    void SetDebugColor(const FLinearColor& InColor) { DebugColor = InColor; }

protected:
    virtual void BeginPlay() override;

    UPROPERTY(VisibleAnywhere, Category = "M2|Scene")
    TObjectPtr<UTextRenderComponent> DebugLabel;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    FString DebugText;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    FLinearColor DebugColor = FLinearColor(1.f, 0.75f, 0.1f, 1.f);
};
