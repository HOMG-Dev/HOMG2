#include "Combat/CombatBattle.h"
#include "AI/Intelligence.h"

#if WITH_EDITOR
// Opt-in fixture on the loaded map. Never executed in regular encounters.
bool ACombatBattleSimulation::RunTacticsTest()
{
    int Cases=0,Failures=0;
    auto Check=[&](bool Pass,const TCHAR* Label){
        ++Cases;
        if(!Pass){++Failures;UE_LOG(LogCombat,Error,TEXT("ai_test failed %s"),Label);}
    };
    if(!State.bCombined || State.Units.Num()<24 || State.Squads.Num()<4)
    {
        UE_LOG(LogCombat,Error,TEXT("ai_test requires -CombatCombinedArms on the example map"));return false;
    }
    State.bFastForward=true;
    Check(State.Vehicles.Num()==6 && State.TeamSize[0]==12 && State.TeamSize[1]==12,TEXT("combined scenario"));
    Check(State.Units[14].Team==0 && State.Units[15].Team==1 && State.Units[16].Squad==2 &&
          State.Units[20].Squad==3,TEXT("stable soldier ids and squad identities"));
    Check(State.Units[16].Mind.SightScale>State.Units[0].Mind.SightScale && State.Units[17].Mind.TreatmentScale<1.f &&
          State.Units[18].Supply>0,TEXT("specialist capabilities"));
    State.bDeploying=true;
    FVector Placement;
    Check(CheckDeployment(0,State.Vehicles[0].Foot,Placement)==ECombatPlacement::Occupied,TEXT("vehicle deployment exclusion"));
    State.bDeploying=false;
    const int Gen=State.Generation;
    State.Squads[2].Commander=4;
    State.Seats.Add({0,4,0});
    auto Issue=[&](int Seat,int Seq,TArray<int32> Ids){
        return SubmitOrder(0,Seat,Gen,Seq,Ids,ECombatOrder::Attack,State.Zones[1].Center)==ECombatPlacement::Clear;
    };
    Check(!Issue(0,1,{0,16}) && !State.Units[0].Order.Active(),TEXT("atomic authority check"));
    Check(Issue(4,1,{16,17}) && !Issue(4,1,{16}),TEXT("commander seat and stale packet"));
    Check(Issue(0,2,{0,1,2}) && !Issue(0,1,{0}),TEXT("sequence isolation"));
    auto& Gunner=State.Units[19];
    const auto Origin=Gunner.Foot;
    Gunner.Foot=RoutesRef().Ground(FVector(-6800,0,0));
    const auto Mark=RoutesRef().Ground(FVector(-3850,0,0));
    Check(!SubmitRocketStrike(0,0,Gen,3,{19},Mark).Valid() &&
          SubmitRocketStrike(0,4,Gen,2,{19},Mark).Valid() && Gunner.Strike.Active(),TEXT("designations respect command seats"));
    Check(!SubmitCancelRocketStrike(0,4,Gen,3,{19,3}) && Gunner.Strike.Active() &&
          SubmitCancelRocketStrike(0,4,Gen,3,{19}) && !Gunner.Strike.Active() &&
          !SubmitRocketStrike(0,4,Gen,2,{19},Mark).Valid(),TEXT("atomic cancellation and delayed designation"));
    Check(SubmitRocketStrike(0,4,Gen,4,{19},Mark).Valid() &&
          SubmitOrder(0,4,Gen,5,{19},ECombatOrder::Auto,FVector::ZeroVector)==ECombatPlacement::Clear &&
          !Gunner.Strike.Active(),TEXT("autonomy releases nonlocal strike"));
    Gunner.Foot=Origin;
    const auto Token=State.Units[1].Order.Task;
    CoordinateForces();
    Check(State.Parties.Num()==6 && Token!=0 && !State.Units[3].Order.Active(),TEXT("temporary parties coexist"));
    Check(Issue(0,3,{0}) && State.Units[0].Order.Task!=Token && State.Units[1].Order.Task==Token,TEXT("individual retask"));
    ResetEncounter();
    Check(SubmitOrder(0,0,Gen,100,{0},ECombatOrder::Auto,FVector::ZeroVector)==ECombatPlacement::InvalidCommand,
        TEXT("previous round rejected"));
    TArray<int32> All;
    for(const auto& F:State.Units)if(F.Team==0)All.Add(F.Id);
    Check(IssueOrder(0,All,ECombatOrder::Move,RoutesRef().Ground(FVector(-5600,0,0)))==ECombatPlacement::Clear,
        TEXT("twelve-person allocation"));
    ResetEncounter();
    State.Time=5.f;
    auto& Observer=State.Units[0];
    auto& E=State.Units[7];
    auto& Other=State.Units[8];
    const FVector Last=E.Foot;
    CombatIntel::Report(State,Observer.Squad,{Last,5.f,E.Id,true},4.92f);
    E.Foot.X+=600.;
    CombatIntel::Deliver(State);
    Check(State.Squads[0].Contacts[E.Number].Enemy<0,TEXT("no instant broadcast"));
    State.Time+=State.Rules.Decisions.RadioDelay+.01f;
    CombatIntel::Deliver(State);
    Check(State.Squads[0].Contacts[E.Number].Last==Last && State.Squads[2].Contacts[E.Number].Enemy<0,
        TEXT("immutable report and slower cross-squad relay"));
    State.Time+=State.Rules.Decisions.ReportRelay;
    CombatIntel::Deliver(State);
    Check(State.Squads[2].Contacts[E.Number].Last==Last && State.Squads[1].Radio.Enemy<0,
        TEXT("friendly relay only"));
    Check(!CombatIntel::Facing(Observer,Observer.Foot-FVector(1000,0,0),200.f) &&
           CombatIntel::Facing(Observer,Observer.Foot-FVector(180,0,0),200.f),TEXT("peripheral vs close awareness"));
    const auto At=[&](double X,double Y){return RoutesRef().Ground(FVector(X,Y,0));};
    E.Foot=At(-5150,90); Other.Foot=At(-5680,-88);
    auto& Past=State.Units[9]; Past.Foot=At(-4230,0);
    const auto VehiclePath=RoutesRef().TacticalPath(At(-6900,0),At(-4400,0),{},TOptional<FVector>(),
        INDEX_NONE,false,{&State.Tactics,0,State.Time,true});
    bool Clear=!VehiclePath.IsEmpty();
    FVector Previous=At(-6900,0);
    for(auto P:VehiclePath){Clear&=RoutesRef().CanDrive(Previous,P);Previous=P;}
    Check(Clear && !RoutesRef().CanDrive(At(-6900,0),State.Zones[0].Center),TEXT("vehicle route and interior exclusion"));
    const FVector A=At(-6900,0)+FVector(0,0,118);
    const FVector B=At(-4400,0)+FVector(0,0,118);
    FCombatWeaponSystem Weapon{State,RoutesRef(),*this,Witnesses,false};
    Weapon.Suppress(0,0,A,B,INDEX_NONE,320.f,1.f);
    Check(E.Suppression>0 && Other.Suppression>0 && Past.Suppression==0,TEXT("segment pressure and clipped end"));
    Check(!Other.Mind.Tracks[0].Report.bVisual && Other.Mind.Tracks[0].Report.Last!=A,
        TEXT("near miss has uncertainty"));
    const auto Danger=State.Tactics.Cost(1,B,State.Time);
    Check(Danger>0 && State.Tactics.Cost(1,B,State.Time+10)<Danger && State.Tactics.Cost(0,B,State.Time)==0,
        TEXT("team fire memory decays"));
    E.Body.Prone=1.f;
    Check(E.HeadHeight()<50. && E.Muzzle().Z<E.Foot.Z+45.,TEXT("prone simulated geometry"));
    E.Seen={At(-6800,0),State.Time,0,true};
    E.Mind.ProneUntil=State.Time+2.f;
    E.Order={ECombatOrder::Move,At(-5950,0),At(-5950,0)};
    E.Pressure.CloseUntil=State.Time+.1f;
    Check(!TryCrawl(E,E.Order.Slot),TEXT("no crawl during close pin"));
    E.Pressure.CloseUntil=0;
    E.LastIncoming=-1000.f; E.Suppression=0;
    Check(TryCrawl(E,E.Order.Slot) && E.Action==ECombatAction::Crawl &&
          FVector::Dist2D(E.FinalGoal,E.Order.Slot)<FVector::Dist2D(E.Foot,E.Order.Slot) &&
          E.Order.Kind==ECombatOrder::Move,TEXT("prone advance retains the movement task"));
    E.Body.Prone=0; E.Crouch=1; E.Body.Lift=1; E.Body.Weapon=EWeaponPosture::Raised;
    Check(E.HeadHeight()<105. && E.Muzzle().Z>E.Eye().Z+35.,TEXT("eyes tucked, gun raised"));
    auto& Support=State.Units[18];
    Support.Foot=Observer.Foot+FVector(0,75,0);
    const int Supply=Support.Supply;
    Observer.Ammo=0; Observer.SpareMagazines=0;
    Check(HandleSupplies(Observer) && Observer.SpareMagazines+Support.Supply==Supply &&
          Observer.Action==ECombatAction::Reload,TEXT("magazine conservation"));
    FCombatThrow Frag;
    Frag.Kind=ECombatPayload::Frag; Frag.Owner=7; Frag.bResting=true;
    Frag.Release=State.Time-1.f; Frag.Fuse=1.3f; Frag.Position=At(-6000,0);
    Observer.Foot=At(-6120,0); Observer.Action=ECombatAction::Look;
    State.Projectiles.Add(Frag); State.Tactics.Locate(State);ReactToDanger();
    Check(Observer.Action==ECombatAction::Dive && Observer.Mind.DiveUntil>State.Time,TEXT("immediate grenade interrupt"));
    // Vehicles report through the same delayed network as infantry. Fire
    // support must yield to a friendly crossing the line of fire.
    ResetEncounter();
    State.Time=4.f;
    auto& Carrier=State.Vehicles[0];
    Carrier.Foot=Carrier.Previous=At(-6500,0);
    Carrier.NextOrder=100.f; Carrier.Assigned=0;
    const int Rounds=Carrier.Stores;
    for(auto& V:State.Vehicles)if(V.Id!=Carrier.Id)V.NextScan=V.NextOrder=100.f;
    for(auto& F:State.Units)if(F.Id!=0 && F.Id!=7)F.bDead=true;
    auto& Blue=State.Units[0];auto& Red=State.Units[7];
    Blue.Foot=At(-5700,0); Red.Foot=At(-4800,0);
    State.Squads[0].Leader=0;
    UpdateVehicles(1.f/30.f);
    Check(Carrier.LastReport==State.Time && Carrier.Stores==Rounds && !State.Inbox.IsEmpty(),TEXT("vehicle report and friendly exclusion"));
    Blue.Foot=At(-6990,150);
    State.Time+=1.f;
    UpdateVehicles(1.f/30.f);
    Check(Carrier.LastShot==State.Time && Carrier.Stores==Rounds-1,TEXT("support fire after crossing"));
    auto& SupplyCar=State.Vehicles[1];
    SupplyCar.Assigned=0; SupplyCar.NextScan=0; SupplyCar.Foot=At(-7300,150);
    const int Reserve=SupplyCar.Stores;
    Blue.SpareMagazines=0;
    UpdateVehicles(1.f/30.f);
    Check(Blue.SpareMagazines==3 && SupplyCar.Stores==Reserve-3,TEXT("vehicle inventory transfer"));
    SupplyCar.Stores=0; SupplyCar.Home=SupplyCar.Foot;
    UpdateVehicles(1.f/30.f);
    Check(SupplyCar.bReturning && !SupplyCar.Stores && SupplyCar.LoadingUntil>State.Time &&
          SupplyCar.Assigned==INDEX_NONE,TEXT("resupply truck must load at home"));
    State.Time=SupplyCar.LoadingUntil+.1f;
    UpdateVehicles(1.f/30.f);
    Check(!SupplyCar.bReturning && SupplyCar.Stores==SupplyCar.Spec.Stores,TEXT("supply truck returns to service"));
    SupplyCar.Health=0;
    Blue.Ammo=Blue.SpareMagazines=0;
    Blue.Foot=State.Depots[0][0];
    Check(HandleSupplies(Blue) && Blue.SpareMagazines==State.Rules.Infantry.SpareMagazines &&
          !SupplyCar.Active(),TEXT("depot survives the loss of its truck"));
    FCombatThrow Impact;
    Impact.Owner=7;Impact.StoryStamp=State.Time;Impact.Kind=ECombatPayload::RPG;
    Impact.Position=Carrier.Centre();
    Detonate(Impact);
    Check(!Carrier.Active() && Carrier.Assigned==INDEX_NONE,TEXT("knocked-out vehicle releases assignment"));
    ResetEncounter();
    Check(State.Inbox.IsEmpty() && State.Parties.IsEmpty() && State.Units[0].Mind.EvadeUntil==0 &&
        State.Tactics.Fields[1].IsEmpty(),TEXT("complete reset"));
    // An asymmetric order of battle exceeding the old 32-bit witness limit.
    FCombatWorldState Large;
    Large.Rules.Scenario.Blue.Init(ECombatRole::Infantry,21);
    Large.Rules.Scenario.Red.Init(ECombatRole::Heavy,18);
    Large.BuildRoster(); Large.ResetCommand();
    Check(Large.Roster.Num()==39 && Large.Squads[1].Contacts.Num()==21 && Large.Roster[38].Number==17,
        TEXT("asymmetric dynamic roster"));
    UE_LOG(LogCombat,Display,TEXT("ai_test cases=%d failures=%d"),Cases,Failures);
    return !Failures;
}
#endif
