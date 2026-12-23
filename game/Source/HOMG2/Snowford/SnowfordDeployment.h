#pragma once

#include "CoreMinimal.h"

enum class ECombatPlacement : uint8;

enum class EDeploymentControl : uint8
{
    None, Panel, Soldier, Roster, Locate, Undo, Restore, Start, Objective, MoveOrder, AttackOrder, ReleaseOrder, RocketOrder, CancelRocket
};

struct FDeploymentTarget
{
    EDeploymentControl Control=EDeploymentControl::None;
    int32 Id=INDEX_NONE;
    bool IsUnit() const { return Control==EDeploymentControl::Soldier || Control==EDeploymentControl::Roster; }
    bool IsPanel() const { return Control!=EDeploymentControl::None && Control!=EDeploymentControl::Soldier && Control!=EDeploymentControl::Objective; }
    bool operator==(const FDeploymentTarget&) const=default;
};

struct FDeploymentRegion
{
    FBox2D Rect;
    FDeploymentTarget Target;
};

// Transient input state only. The battle owns all committed positions and undo history.
struct FSnowfordDeployment
{
    int32 Selected=0;
    FDeploymentTarget Pressed, Hover;
    FVector2D Pointer=FVector2D(-1,-1), PressAt=FVector2D::ZeroVector;
    FVector Origin=FVector::ZeroVector;
    bool bDragging=false;
    ECombatPlacement Placement{};
    FString Notice;
    float NoticeLeft=0;
    bool bRejected=false;
    void Notify(FString Message,bool bError=false)
    {
        Notice=MoveTemp(Message);
        NoticeLeft=bError?2.f:1.3f;
        bRejected=bError;
    }
    static const TCHAR* Reason(ECombatPlacement Placement);
};
