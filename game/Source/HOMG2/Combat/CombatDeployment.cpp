#include "Combat/CombatBattle.h"

void ACombatBattleSimulation::BeginDeployment()
{
    if(State.bFinished || State.bDeploying || State.SimFrame!=0 || State.Units.IsEmpty() || Figures.Num()!=State.Units.Num())return;
    State.bDeploying=true;
    State.DeploymentIdle=1.5f; // Past the equip animation, with a separate presentation clock.
    State.DefaultFormation.Reset(State.Units.Num());
    for(const auto& F:State.Units)State.DefaultFormation.Add(F.Foot);
    if(State.Formation.Num()!=State.Units.Num())State.Formation=State.DefaultFormation;
    ApplyFormation();
    UE_LOG(LogCombat,Display,TEXT("Deployment ready: %d soldiers, clock stopped"),State.Units.Num());
}

void ACombatBattleSimulation::StartEncounter()
{
    if(!State.bDeploying)return;
    CancelPlacement();
    State.DeploymentHistory.Reset();
    State.bDeploying=false;
    UE_LOG(LogCombat,Display,TEXT("Deployment confirmed: %d soldiers"),State.Units.Num());
}

ECombatPlacement ACombatBattleSimulation::CheckDeployment(int32 Id, FVector Hit, FVector& Foot) const
{
    if(!State.bDeploying || !State.Units.IsValidIndex(Id) || Hit.ContainsNaN())return ECombatPlacement::NoGround;
    const ECombatPlacement Surface=CheckGround(Hit,Foot);
    if(Surface!=ECombatPlacement::Clear)return Surface;
    if(RoutesRef().Road(Foot))return ECombatPlacement::Blocked;
    for(const auto& V:State.Vehicles)
        if(FVector::DistSquared2D(V.Foot,Foot)<FMath::Square(158.))return ECombatPlacement::Occupied;
    for(const auto& F:State.Units)
        if(F.Id!=Id && FVector::DistSquared2D(F.Foot,Foot)<FMath::Square(150.))
            return ECombatPlacement::Occupied;
    return ECombatPlacement::Clear;
}

ECombatPlacement ACombatBattleSimulation::CheckGround(FVector Hit,FVector& Foot) const
{
    if(!RouteProvider || Hit.ContainsNaN())return ECombatPlacement::NoGround;
    // Match the surface under the cursor to the same floor used by route following.
    // Never snap across a wall, onto a roof, or to the distant edge of the graph.
    const auto& Map=RoutesRef();
    Foot=Map.Ground(Hit);
    if(FMath::Abs(Hit.Z-Foot.Z)>14. || !Map.CanPass(Foot,Foot+FVector(.1,0,0)))
        return ECombatPlacement::Blocked;
    for(const auto& Node:Map.Nodes)
    {
        if(Node.Nearby.IsEmpty() || FVector::DistSquared2D(Node.Foot,Foot)>FMath::Square(900.)
            || FMath::Abs(Node.Foot.Z-Foot.Z)>55.)continue;
        if(Map.CanPass(Foot,Node.Foot))return ECombatPlacement::Clear;
    }
    return ECombatPlacement::OffRoute;
}

void ACombatBattleSimulation::SetDeploymentFoot(int32 Id,const FVector& Foot)
{
    auto& F=State.Units[Id];
    F.PreviousFoot=F.Foot=Foot;
    // Teleport both visual samples so a drag cannot become a running stride.
    Figures[Id]->SetActorLocation(Foot,false,nullptr,ETeleportType::TeleportPhysics);
}

void ACombatBattleSimulation::ApplyFormation()
{
    for(int32 I=0;I<State.Formation.Num();++I)SetDeploymentFoot(I,State.Formation[I]);
}

void ACombatBattleSimulation::CancelPlacement()
{
    if(State.PreviewId==INDEX_NONE)return;
    SetDeploymentFoot(State.PreviewId,State.Formation[State.PreviewId]);
    State.PreviewId=INDEX_NONE;
}

ECombatPlacement ACombatBattleSimulation::PlaceSoldier(int32 Id,FVector Hit,bool bCommit)
{
    if(State.PreviewId!=Id)CancelPlacement();
    FVector Foot;
    const ECombatPlacement Result=CheckDeployment(Id,Hit,Foot);
    if(Result!=ECombatPlacement::Clear)
    {
        CancelPlacement();
        return Result;
    }
    if(bCommit && !State.Formation[Id].Equals(Foot,1.))
    {
        RememberFormation();
        State.Formation[Id]=Foot;
        UE_LOG(LogCombat,Display,TEXT("Deployment slot %d at %s"),Id,*Foot.ToString());
    }
    State.PreviewId=bCommit?INDEX_NONE:Id;
    SetDeploymentFoot(Id,bCommit?State.Formation[Id]:Foot);
    return Result;
}

void ACombatBattleSimulation::RememberFormation()
{
    if(State.DeploymentHistory.Num()>=32)State.DeploymentHistory.RemoveAt(0,1,EAllowShrinking::No);
    State.DeploymentHistory.Add(State.Formation);
}

void ACombatBattleSimulation::UndoDeployment()
{
    if(!CanUndoDeployment())return;
    CancelPlacement();
    State.Formation=State.DeploymentHistory.Pop(EAllowShrinking::No);
    ApplyFormation();
}

void ACombatBattleSimulation::RestoreDeployment()
{
    if(!State.bDeploying)return;
    CancelPlacement();
    if(!HasCustomDeployment())return;
    RememberFormation();
    State.Formation=State.DefaultFormation;
    ApplyFormation();
}
