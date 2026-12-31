#include "Combat/CombatBattle.h"

void FCombatLayout::Build(const FCombatRouteProvider& Graph)
{
    for(int I=0;I<2;++I)Origin[I]=Graph.SpawnPoint(I,0);
    Span=FVector::Dist2D(Origin[0],Origin[1]);
    Axis=Span>1.?(Origin[1]-Origin[0]).GetSafeNormal2D():FVector::ForwardVector;
    Middle=(Origin[0]+Origin[1])*.5;
    double Left=0.,Rightmost=0.;
    const auto Side=Right(0);
    for(const auto& Node:Graph.Nodes)if(!Node.Nearby.IsEmpty())
    {
        const double Offset=(Node.Foot-Middle).Dot(Side);
        Left=FMath::Min(Left,Offset);
        Rightmost=FMath::Max(Rightmost,Offset);
    }
    Width=Rightmost-Left;
}

FVector FCombatLayout::PatrolPoint(int Team,int Section,int Serial) const
{
    // Both parties meet in the central sector. Later sweeps cover the opposite
    // approach, then the other side of the battlefield. Select a graph node downstream.
    const double Sweep=FMath::Min(Width*.22,Span*.18);
    const int Leg=Serial%6;
    const double Depth=Leg==1 || Leg==3?.32:Leg==2?.48:Leg==5?-.32:0.;
    const double Spread=Leg==0?.28:Leg==2?0.:1.;
    const double Sign=((Section+int(Leg>=3))%2)?-1.:1.;
    return Middle+Forward(Team)*(Depth*Span)+Right(Team)*(Spread*Sweep*Sign);
}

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
            const double Spread=FMath::Min(Layout.Width*.21,Layout.Span*.13);
            Extra.Offset=Layout.Right(Side)*Spread-Layout.Forward(Side)*(Layout.Span*.045);
            for(auto Role:{ECombatVehicleRole::FireSupport,ECombatVehicleRole::Supply,ECombatVehicleRole::Recon})
            {
                auto& V=Scenario.Vehicles.AddDefaulted_GetRef();
                V.Team=Side; V.Role=Role;
                const double Rank=Role==ECombatVehicleRole::Recon?1.:Role==ECombatVehicleRole::Supply?-1.:0.;
                V.Spawn=Layout.Origin[Side]+Layout.Forward(Side)*(Rank*Layout.Span*.035)+
                    Layout.Right(Side)*(Rank*Spread*.59);
                V.Stores=Role==ECombatVehicleRole::FireSupport?96:24;
            }
        }
        Scenario.bRearSupply=true;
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
    for(int Team=0;Team<2;++Team)
    {
        Depots[Team].Reset();
        SmokeStock[Team]=SmokeCapacity(Team);
        SmokeDelivery[Team]=Rules.Scenario.SmokeDeliverySeconds;
        NextScreen[Team]=0;
    }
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
    F.Body.Yaw=F.Body.PreviousYaw=float(Layout.Forward(Slot.Team).Rotation().Yaw);
    auto& M=F.Mind;
    FRandomStream Traits(int32(uint32(Seed)*7919u+uint32(F.Id)*104729u));
    const auto& Settings=Rules.Decisions;
    M.Reaction=Traits.FRandRange(Settings.ReactionMin,Settings.ReactionMax);
    M.Aggression=FMath::Clamp(Traits.FRandRange(.55f,1.f)+(Spec.Aggression-.55f),0.f,1.f);
    M.Discipline=FMath::Clamp(Traits.FRandRange(.55f,1.f)+(Spec.Discipline-.62f),0.f,1.f);
    M.Patience=Traits.FRandRange(.75f,1.35f);
    M.Nerve=Traits.FRandRange(.87f,1.08f)+.19f*M.Discipline;
    M.SightScale=Spec.SightScale; M.TreatmentScale=Spec.TreatmentScale;
    M.SupportWeight=Spec.SupportWeight+(F.Kit.IsHeavy()?4.f:0.f);
    M.NextSense=Traits.FRandRange(0.f,.1f);
    M.NextThink=Traits.FRandRange(0.f,.15f);
    M.Cadence.Initialize(int32(Traits.GetUnsignedInt()));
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
