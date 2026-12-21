#include "Combat/CombatBattle.h"

void ACombatBattleSimulation::BeginDeployment()
{
    if(bFinished || bDeploying || SimFrame!=0 || Units.IsEmpty() || Figures.Num()!=Units.Num())return;
    bDeploying=true;
    DeploymentIdle=1.5f; // Past the equip animation, with a separate presentation clock.
    DefaultFormation.Reset(Units.Num());
    for(const auto& F:Units)DefaultFormation.Add(F.Foot);
    if(Formation.Num()!=Units.Num())Formation=DefaultFormation;
    ApplyFormation();
    UE_LOG(LogCombat,Display,TEXT("Deployment ready: %d soldiers, clock stopped"),Units.Num());
}

void ACombatBattleSimulation::StartEncounter()
{
    if(!bDeploying)return;
    CancelPlacement();
    DeploymentHistory.Reset();
    bDeploying=false;
    UE_LOG(LogCombat,Display,TEXT("Deployment confirmed: %d soldiers"),Units.Num());
}

ECombatPlacement ACombatBattleSimulation::CheckDeployment(int32 Id, FVector Hit, FVector& Foot) const
{
    if(!bDeploying || !Units.IsValidIndex(Id) || Hit.ContainsNaN())return ECombatPlacement::NoGround;
    const ECombatPlacement Surface=CheckGround(Hit,Foot);
    if(Surface!=ECombatPlacement::Clear)return Surface;
    for(const auto& F:Units)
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
    auto& F=Units[Id];
    F.PreviousFoot=F.Foot=Foot;
    // Teleport both visual samples so a drag cannot become a running stride.
    Figures[Id]->SetActorLocation(Foot,false,nullptr,ETeleportType::TeleportPhysics);
}

void ACombatBattleSimulation::ApplyFormation()
{
    for(int32 I=0;I<Formation.Num();++I)SetDeploymentFoot(I,Formation[I]);
}

void ACombatBattleSimulation::CancelPlacement()
{
    if(PreviewId==INDEX_NONE)return;
    SetDeploymentFoot(PreviewId,Formation[PreviewId]);
    PreviewId=INDEX_NONE;
}

ECombatPlacement ACombatBattleSimulation::PlaceSoldier(int32 Id,FVector Hit,bool bCommit)
{
    if(PreviewId!=Id)CancelPlacement();
    FVector Foot;
    const ECombatPlacement Result=CheckDeployment(Id,Hit,Foot);
    if(Result!=ECombatPlacement::Clear)
    {
        CancelPlacement();
        return Result;
    }
    if(bCommit && !Formation[Id].Equals(Foot,1.))
    {
        RememberFormation();
        Formation[Id]=Foot;
        UE_LOG(LogCombat,Display,TEXT("Deployment slot %d at %s"),Id,*Foot.ToString());
    }
    PreviewId=bCommit?INDEX_NONE:Id;
    SetDeploymentFoot(Id,bCommit?Formation[Id]:Foot);
    return Result;
}

void ACombatBattleSimulation::RememberFormation()
{
    if(DeploymentHistory.Num()>=32)DeploymentHistory.RemoveAt(0,1,EAllowShrinking::No);
    DeploymentHistory.Add(Formation);
}

void ACombatBattleSimulation::UndoDeployment()
{
    if(!CanUndoDeployment())return;
    CancelPlacement();
    Formation=DeploymentHistory.Pop(EAllowShrinking::No);
    ApplyFormation();
}

void ACombatBattleSimulation::RestoreDeployment()
{
    if(!bDeploying)return;
    CancelPlacement();
    if(!HasCustomDeployment())return;
    RememberFormation();
    Formation=DefaultFormation;
    ApplyFormation();
}
