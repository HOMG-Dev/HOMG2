#include "Combat/CombatBattle.h"

const TCHAR* FCombatFighter::RoleName() const
{
    switch(Kit.Role)
    {
        case ECombatRole::Heavy:return TEXT("重装兵");
        case ECombatRole::Scout:return TEXT("侦察兵");
        case ECombatRole::Medic:return TEXT("医疗兵");
        case ECombatRole::Support:return TEXT("补给兵");
        default:return TEXT("步兵");
    }
}

void FCombatWorldState::BuildRoster()
{
    auto& Scenario=Rules.Scenario;
    if(bCombined && Roster.IsEmpty())
    {
        // An opt-in exercise uses the same map and the same simulation as the
        // small encounter. A second squad advances from the other approach.
        for(int Side=0;Side<2;++Side)
        {
            auto& Extra=Scenario.AdditionalSquads.AddDefaulted_GetRef();
            Extra.Team=Side;
            Extra.Members={ECombatRole::Scout,ECombatRole::Medic,ECombatRole::Support,ECombatRole::Heavy};
            Extra.Offset=FVector(Side?1350.:-1350.,Side?-2950.:2950.,0.);
            for(auto Role:{ECombatVehicleRole::FireSupport,ECombatVehicleRole::Supply,ECombatVehicleRole::Recon})
            {
                auto& V=Scenario.Vehicles.AddDefaulted_GetRef();
                V.Team=Side; V.Role=Role;
                V.Spawn=FVector((Side?1.:-1.)*(12500.+int32(Role)*480.),
                    (Side?1.:-1.)*(Role==ECombatVehicleRole::Recon?1850.:Role==ECombatVehicleRole::Supply?-1650.:0.),0.);
                V.Stores=Role==ECombatVehicleRole::FireSupport?96:24;
            }
        }
        Scenario.bRearSupply=true;
        Rules.Infantry.SpareMagazines=5;
        Rules.Heavy.SpareMagazines=5;
    }
    Roster.Reset();
    TeamSize[0]=TeamSize[1]=0;
    auto Add=[&](int32 Team,int32 Squad,int32 Local,ECombatRole Role,FVector Offset)
    {
        Roster.Add({Team,Squad,TeamSize[Team]++,Local,Role,Offset});
    };
    // Maintain the historical IDs only for the original two squads. All other
    // gameplay code uses the actual slot table, including asymmetric forces.
    if(Scenario.Blue.Num()==FCombatRoster::SquadSize && Scenario.Red.Num()==FCombatRoster::SquadSize)
    {
        for(int Id=0;Id<FCombatRoster::Total;++Id)
        {
            const int Team=FCombatRoster::TeamFor(Id),I=FCombatRoster::NumberFor(Id);
            Add(Team,Team,I,(Team?Scenario.Red:Scenario.Blue)[I],FVector::ZeroVector);
        }
    }
    else for(int Team=0;Team<2;++Team)
    {
        const auto& Members=Team?Scenario.Red:Scenario.Blue;
        for(int I=0;I<Members.Num();++I)Add(Team,Team,I,Members[I],FVector::ZeroVector);
    }
    for(int I=0;I<Scenario.AdditionalSquads.Num();++I)
    {
        const auto& Spec=Scenario.AdditionalSquads[I];
        for(int J=0;J<Spec.Members.Num();++J)Add(Spec.Team,I+2,J,Spec.Members[J],Spec.Offset);
    }
}

void FCombatWorldState::ResetCommand()
{
    ++Generation;
    NextTask=0;
    Squads.Reset(); Parties.Reset(); Inbox.Reset(); Sounds.Reset(); Seats.Reset(); Vehicles.Reset();
    for(auto& DepotsForTeam:Depots)DepotsForTeam.Reset();
    Tactics=FTacticalMap{};
    Tactics.HalfLife=Rules.Decisions.HeatHalfLife;
    int SquadNumbers[2]={};
    const auto& Extras=Rules.Scenario.AdditionalSquads;
    for(int I=0;I<Extras.Num()+2;++I)
    {
        const int Team=I<2?I:Extras[I-2].Team;
        auto& Q=Squads.Emplace_GetRef(TeamSize[1-Team]);
        Q.Id=I; Q.Team=Team; Q.TeamIndex=SquadNumbers[Team]++; Q.Commander=I<2?0:Extras[I-2].Commander;
        if(!Seats.ContainsByPredicate([&](const auto& Seat){return Seat.Team==Team && Seat.Commander==Q.Commander;}))
            Seats.Add({Team,Q.Commander,0});
    }
    for(const auto& Slot:Roster)++Squads[Slot.Squad].Strength;
}

void FCombatWorldState::InitMind(FCombatFighter& F,const FCombatSlot& Slot) const
{
    const auto Spec=Rules.ForRole(Slot.Role);
    F.Team=Slot.Team; F.Squad=Slot.Squad; F.LocalNumber=Slot.Local; F.Number=Slot.Number;
    F.Kit=FCombatLoadout::FromSpec(Slot.Role,Spec);
    F.Ammo=F.Kit.Capacity(); F.SpareMagazines=Spec.SpareMagazines; F.Supply=Spec.SupplyMagazines;
    F.Body.Yaw=F.Body.PreviousYaw=Slot.Team?180.f:0.f;
    auto& M=F.Mind;
    FRandomStream Traits(int32(uint32(Seed)*7919u+uint32(F.Id)*104729u));
    M.Discipline=FMath::Clamp(Spec.Discipline+Traits.FRandRange(-.15f,.15f),0.f,1.f);
    M.Aggression=FMath::Clamp(Spec.Aggression+Traits.FRandRange(-.18f,.18f),0.f,1.f);
    M.Reaction=Traits.FRandRange(.18f,.39f)*(Slot.Role==ECombatRole::Scout?.76f:1.f);
    M.Patience=Traits.FRandRange(.82f,1.28f);
    M.Nerve=Traits.FRandRange(.87f,1.08f)+.19f*M.Discipline;
    M.SightScale=Spec.SightScale; M.TreatmentScale=Spec.TreatmentScale;
    M.SupportWeight=Spec.SupportWeight+(F.Kit.IsHeavy()?4.f:0.f);
    M.NextSense=Traits.FRandRange(.04f,.19f);
    M.Tracks.SetNum(TeamSize[1-F.Team]);
    F.Pressure.LastBearing.Init(-1000.f,M.Tracks.Num());
    F.Lane=(Slot.Local*2>=Squads[Slot.Squad].Strength)?1:0;
    F.Group=F.Kit.IsHeavy()?0:1;
}

bool ACombatBattleSimulation::OwnsFighter(int32 Id,int32 Team,int32 Commander) const
{
    if(State.bDeploying || State.bFinished || !State.Units.IsValidIndex(Id))return false;
    const auto& F=State.Units[Id];
    return F.Team==Team && F.Active() && State.Squads[F.Squad].Commander==Commander;
}

// A future transport must authenticate the seat. All command kinds share its
// sequence, so a delayed designation cannot undo a newer cancellation.
bool ACombatBattleSimulation::AcceptCommand(int32 Team,int32 Commander,int32 Generation,
    uint64 Sequence,const TArray<int32>& Ids)
{
    auto* Seat=State.Seats.FindByPredicate([&](const auto& P){return P.Team==Team && P.Commander==Commander;});
    if(!Seat || State.Generation!=Generation || Sequence<=Seat->Sequence || Ids.IsEmpty())return false;
    for(int32 Id:Ids)if(!OwnsFighter(Id,Team,Commander))return false;
    Seat->Sequence=Sequence;
    return true;
}

ECombatPlacement ACombatBattleSimulation::SubmitOrder(int32 Team,int32 Commander,int32 Generation,
    uint64 Sequence,const TArray<int32>& Ids,ECombatOrder Kind,FVector Point)
{
    if(Kind>ECombatOrder::Attack || Point.ContainsNaN() || !AcceptCommand(Team,Commander,Generation,Sequence,Ids))
        return ECombatPlacement::InvalidCommand;
    return FCombatOrderSystem{State,RoutesRef(),*this,bTrace}.IssueOrder(Team,Ids,Kind,Point);
}

FCombatRocketChoice ACombatBattleSimulation::SubmitRocketStrike(int32 Team,int32 Commander,int32 Generation,
    uint64 Sequence,const TArray<int32>& Ids,FVector Point,FVector WallNormal)
{
    if(Point.ContainsNaN() || WallNormal.ContainsNaN() || !AcceptCommand(Team,Commander,Generation,Sequence,Ids))return {};
    return AssignRocket(ChooseRocketeer(Team,Commander,Ids,Point,WallNormal),Point);
}

bool ACombatBattleSimulation::SubmitCancelRocketStrike(int32 Team,int32 Commander,int32 Generation,
    uint64 Sequence,const TArray<int32>& Ids)
{
    if(!AcceptCommand(Team,Commander,Generation,Sequence,Ids))return false;
    for(int32 Id:Ids)ClearStrike(State.Units[Id]);
    return true;
}
