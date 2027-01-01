#include "Combat/CombatBattle.h"
#include "AI/Intelligence.h"

#if WITH_EDITOR
namespace
{
// Independent of the level and of actor coordinates. No authored cover slots.
// A road passes through the middle of the grid. Banks shelter the verges.
struct FTestBattleGrid final : FCombatRouteProvider
{
    const FVector Centre{53100.,-71900.,310.};
    FVector Along, Across;
    int32 Markers=0;
    bool bBlocked=false, bField=false, bWall=false, bStepBlocked=false, bIndoor=false;
    TOptional<FVector> Pocket;
    explicit FTestBattleGrid(double Yaw)
    {
        Along=FRotator(0,Yaw,0).Vector();
        Across=FVector(-Along.Y,Along.X,0.);
        Build(nullptr);
    }
    FVector At(double X,double Y) const {return Centre+Along*X+Across*Y;}
    void Build(UWorld*) override
    {
        Nodes.Reset();
        for(int X=-10;X<=10;++X)for(int Y=-6;Y<=6;++Y)
        {
            const int J=Nodes.Emplace(At(X*250.,Y*250.));
            auto& N=Nodes[J];
            N.bRoad=Road(N.Foot);
            if(X>-10){N.Nearby.Add(J-13); Nodes[J-13].Nearby.Add(J);}
            if(Y>-6){N.Nearby.Add(J-1); Nodes[J-1].Nearby.Add(J);}
        }
    }
    FVector Ground(FVector P) const override {P.Z=Centre.Z;return P;}
    bool CanPass(FVector A,FVector B) const override
    {
        const double D=FVector::Dist2D(A,B);
        if(Pocket.IsSet() && (A.Equals(*Pocket,.1) || B.Equals(*Pocket,.1)) && D>165.)return false;
        return !bBlocked && !(bStepBlocked && D>1. && D<25.);
    }
    bool Sees(FVector A,FVector B,FHitResult* Hit=nullptr) const override
    {
        return !bBlocked && !(bWall && FVector::DistSquared2D(A,B)>FMath::Square(780.));
    }
    int32 Nearest(FVector P,bool) const override
    {
        return FMath::Clamp(FMath::RoundToInt((P-Centre).Dot(Along)/250.)+10,0,20)*13+
               FMath::Clamp(FMath::RoundToInt((P-Centre).Dot(Across)/250.)+6,0,12);
    }
    TArray<FVector> Plan(FVector A,FVector B,const TArray<FVector>&,TOptional<FVector>,int,bool) const override
    {return CanPass(A,B)?TArray<FVector>{B}:TArray<FVector>{};}
    bool Road(FVector P) const override {return !bField && FMath::Abs((P-Centre).Dot(Across))<310.;}
    bool Sheltered(FVector P,FVector) const override
    {
        return bField?FMath::Abs((P-Centre).Dot(Across))>=650.:!Road(P);
    }
    bool FireStep(int32,FVector,FVector&) const override {return false;}
    bool IsIndoor(FVector) const override {return bIndoor;}
    bool IsCloseQuartersArea(FVector) const override {return false;}
    FVector SpawnPoint(int Team,int Slot) const override {return At(Team?2250.:-2250.,Slot*120.);}
    int32 ObjectiveCount() const override {return Markers;}
    FVector ObjectiveCenter(int32 I) const override {return At(500.*I,500.);}
};
}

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
    // Crawling stays on the verge. The shot and hearing fixtures above
    // deliberately use the carriageway to obtain an open line of sight.
    E.Foot=At(-5150,530);
    E.Seen={At(-6800,530),State.Time,0,true};
    E.Mind.ProneUntil=State.Time+2.f;
    E.Order={ECombatOrder::Move,At(-5950,530),At(-5950,530)};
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
    {
        // Use the same open stretch and the same launch for both trials.
        // Only the friendly vehicle's committed route changes.
        TGuardValue<TArray<FVector>> PathGuard(Carrier.Path,TArray<FVector>{});
        TGuardValue<int32> IndexGuard(Carrier.Waypoint,0);
        FCombatThrow Canister;
        Canister.Owner=Blue.Id;
        Canister.Kind=ECombatPayload::Smoke;
        Canister.Purpose=ECombatRequest::Crossing;
        Canister.Release=State.Time;
        Canister.End=At(-5840.,150.)+FVector(0,0,10.);
        Canister.Launch(Blue.Foot+FVector(27.,0,171.),1.25f,GetWorld()->GetGravityZ());
        const bool Before=ClearArc(Canister);
        Carrier.Path={Canister.End};
        Check(Before && !ClearArc(Canister),TEXT("avoid a carrier entering the smoke landing area before ignition"));
    }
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
    {
        FTestBattleGrid Grid(63.);
        TGuardValue<FCombatRouteProvider*> MapGuard(RouteProvider,&Grid);
        TGuardValue<FCombatLayout> LayoutGuard(State.Layout,FCombatLayout{});
        TGuardValue<TArray<FCombatObjective>> ZoneGuard(State.Zones,TArray<FCombatObjective>{});
        State.Layout.Build(Grid);
        State.Tactics.Rebuild(Grid);
        State.Zones.Reset();
        Check(Grid.ObjectiveCount()==0 && State.Layout.Middle.Equals(Grid.Centre,.1) &&
            State.Layout.Forward(0).Dot(Grid.Along)>.999 && State.Layout.Forward(1).Dot(Grid.Along)<-.999,
            TEXT("translated and rotated deployment without markers"));
        FTestBattleGrid Orthogonal(153.);
        FCombatLayout Rotated;
        Rotated.Build(Orthogonal);
        Check((Rotated.PatrolPoint(1,2,3)-Grid.Centre).Equals(
            (State.Layout.PatrolPoint(1,2,3)-Grid.Centre).RotateAngleAxis(90.,FVector::UpVector),.1),
            TEXT("patrol follows the deployment frame"));
        Grid.Markers=4;
        State.Zones.SetNum(Grid.ObjectiveCount());
        for(int I=0;I<Grid.Markers;++I)State.Zones[I].Center=Grid.ObjectiveCenter(I);
        Check(State.Zones.Num()==4 && State.Zones[3].Center.Equals(Grid.At(1500.,500.)),TEXT("optional fourth objective"));
        const int Post=State.Tactics.StandingNode(Grid,Grid.Centre,false);
        Check(Grid.Nodes.IsValidIndex(Post) && !Grid.Nodes[Post].bRoad,TEXT("do not assign a road as a firing position"));
        FCombatMind AmmoTest;
        Check(AmmoTest.AffordableBurst(12,200,200)==12 &&
            AmmoTest.AffordableBurst(12,110,200)==8 && AmmoTest.AffordableBurst(12,48,200)==2 &&
            AmmoTest.AffordableBurst(12,15,200)==1 && AmmoTest.AffordableBurst(12,0,200)==0,
            TEXT("ammunition controls burst size"));
        Check(AmmoTest.AffordableBurst(12,123,200)==8 && AmmoTest.AffordableBurst(12,140,200)==12,
            TEXT("ammunition recovery hysteresis"));
        const TArray<FVector> DeadEnd{Grid.At(370.,20.),Grid.At(-300.,0.)};
        const TArray<FVector> Bypass{Grid.At(370.,20.),Grid.At(650.,500.)};
        Check(FTravelMemory::ReturnsToStart(Grid.Centre,Grid.At(400.,0.),DeadEnd) &&
            !FTravelMemory::ReturnsToStart(Grid.Centre,Grid.At(400.,0.),Bypass),
            TEXT("reject detours routed back through the blocked location"));
        FCombatPressure Street;
        Street.ExposedStep=Grid.At(300.,0.);Street.ExposedUntil=5.f;
        Check(Street.RemembersExposure(Grid.Centre,Grid.Centre,4.f) &&
            !Street.RemembersExposure(Grid.Centre,Grid.At(0.,220.),4.f) &&
            !Street.RemembersExposure(Grid.Centre,Grid.At(220.,0.),5.1f),
            TEXT("a blocked approach survives path clearing but permits a safe turn"));
        FTravelMemory Momentum;
        Momentum.RecordCourse(Grid.Centre,1.f);
        Momentum.RecordCourse(Grid.At(235.,0.),2.f);
        Check(Momentum.AwaitTurn(-Grid.Along,2.1f,2.2f) && !Momentum.AwaitTurn(Grid.Across,2.4f,2.2f),
            TEXT("a transient reversal does not undo the previous leg"));
        Check(Momentum.AwaitTurn(-Grid.Along,2.5f,2.2f) && !Momentum.AwaitTurn(-Grid.Along,4.8f,2.2f),
            TEXT("a persistent change of direction is accepted"));
        FTravelMemory Track;
        Track.ResetLeg(Grid.Centre,Grid.At(2000.,0.),0.,0.);
        Check(!Track.Observe(Grid.At(310.,0.),Grid.At(2000.,0.),310.,1.,5.) &&
            Track.Observe(Grid.At(10.,0.),Grid.At(2000.,0.),610.,2.,5.),TEXT("detect out-and-back travel"));
        Check(!Track.Observe(Grid.At(10.,0.),Grid.At(2000.,0.),610.,6.,5.) &&
            Track.Observe(Grid.At(10.,0.),Grid.At(2000.,0.),610.,7.1f,5.),TEXT("stall requires a full observation period"));
        State.Time=4.f;
        State.Vehicles.Reset();
        for(auto& U:State.Units)if(U.Id>1){U.Health=0;U.bDead=true;}
        auto& H=State.Units[1];
        auto& D=State.Units[0];
        auto& Squad=State.Squads[0];
        {
            TGuardValue<float> TimeGuard(State.Time,State.Time);
            TGuardValue<FRandomStream> RandomGuard(State.Rng(),State.Rng());
            const auto Bank=Grid.At(-210.,1000.);
            const auto Turn=Grid.At(-105.,1062.);
            const auto Nook=Grid.At(0.,1000.);
            const auto Goal=Grid.At(-1300.,1000.);
            Grid.Pocket=Nook;
            FCombatFighter Runner;
            Runner.Id=H.Id; Runner.Team=H.Team; Runner.Squad=H.Squad;
            Runner.Foot=Bank; Runner.Action=ECombatAction::GetCover;
            Runner.Path={Turn,Nook}; Runner.FinalGoal=Nook;
            Runner.Position={FCombatPosition::LocalSlot,Nook,Nook,{Goal},false};
            for(int Step=0;Step<32 && Runner.HasRoute();++Step)
            {
                State.Time+=1.f/30;
                Walk(Runner,1.f/30);
            }
            Check(Runner.AtCover() && Runner.Position.EntryBend.IsSet() &&
                !Grid.CanPass(Nook,Goal) && AssignPath(Runner,Goal,true) &&
                Runner.Path.Num()>=2 && Runner.Path[0]==Turn && Runner.Path.Last()==Goal,
                TEXT("a short corner retains the way out to the route graph"));
            Grid.bBlocked=true;
            Check(!AssignPath(Runner,Goal,true),TEXT("never retrace a corner through new debris"));
            Grid.Pocket.Reset(); Grid.bBlocked=false;
        }
        {
            TGuardValue<bool> Interior(Grid.bIndoor,true);
            auto& Ally=State.Units[16];
            TGuardValue<FCombatFighter> AllyGuard(Ally,FCombatFighter{});
            TGuardValue<FCombatFighter> FirstGuard(D,FCombatFighter{});
            const auto Centre=Grid.At(0.,1000.);
            const auto Side=Grid.At(-450.,1000.);
            D.Id=0; D.Team=H.Team; D.Squad=H.Squad; D.Foot=Grid.At(0.,700.);
            Ally.Id=16; Ally.Team=H.Team; Ally.Squad=2; Ally.Foot=Grid.At(1500.,750.);
            Grid.Cover.Add({Side,-Grid.Along,FName(TEXT("TestWall"))});
            State.Tactics.Rebuild(Grid);
            auto Picks=[&](FVector Expected,bool Ordered=false,bool Urgent=false)
            {
                FCombatFighter Runner;
                Runner.Id=H.Id; Runner.Team=H.Team; Runner.Squad=H.Squad;
                Runner.Foot=Grid.At(-900.,1000.); Runner.Path={Centre};
                if(Ordered)Runner.Order={ECombatOrder::Move,Centre,Centre};
                Runner.Pressure.bLocalDanger=Urgent;
                return SelectCoverLeg(Runner,Centre,ECoverLeg::Advance) && Runner.Position.Hide.Equals(Expected,.1);
            };
            Check(Picks(Centre),TEXT("a single neighbour does not displace an indoor pair"));
            Ally.Crossing.bWaiting=true; Ally.Crossing.Exit=Grid.At(0.,1300.);
            Check(Picks(Side),TEXT("avoid joining a tight group at a second squad's reserved indoor exit"));
            Check(Picks(Centre,true),TEXT("an explicit order keeps its indoor formation"));
            Check(Picks(Centre,false,true),TEXT("an urgent escape can use the close indoor post"));
            {
                TGuardValue<FCombatCrossing> ExitGuard(Ally.Crossing,FCombatCrossing{});
                FTacticalVehicle Hull;
                Hull.Foot=Grid.At(-225.,1000.);
                State.Vehicles.Add(Hull);
                auto PathAroundHull=[&](bool Retry)
                {
                    FCombatFighter Runner;
                    Runner.Id=H.Id; Runner.Team=H.Team; Runner.Squad=H.Squad;
                    Runner.Foot=Grid.At(-900.,1000.); Runner.Path={Centre};
                    Runner.AvoidUntil=Retry?State.Time+5.f:0.f;
                    Runner.BlockedAt=Grid.At(800.,1000.);
                    return SelectCoverLeg(Runner,Centre,ECoverLeg::Advance) && PlanCrossing(Runner) &&
                        ClearCrossing(Runner)==Retry && Runner.Crossing.Exit.Equals(Retry?Side:Centre,.1);
                };
                Check(PathAroundHull(false) && PathAroundHull(true),
                    TEXT("on retry take a different covered lane around the blocking vehicle"));
                State.Vehicles.Reset();
            }
            Grid.Cover.Reset();
            State.Tactics.Rebuild(Grid);
            Check(Picks(Centre),TEXT("a crowded room does not disqualify the only shelter"));
        }
        State.Tactics.Rebuild(Grid);
        H.Foot=Grid.Centre; D.Foot=Grid.At(-2000.,-1000.);
        H.Assignment.bGoal=true; H.Assignment.Goal=Grid.Centre;
        Check(LeaveRoad(H,Grid.Centre) && !Grid.Road(H.FinalGoal),TEXT("exit a road on an independent grid"));
        for(int I=0;I<96 && H.HasRoute();++I){State.Time+=1.f/30;Walk(H,1.f/30);}
        Check(!Grid.Road(H.Foot),TEXT("actually walk to the verge"));
        H.Order={ECombatOrder::Move,Grid.Centre,Grid.Centre};
        H.Foot=Grid.Centre;
        H.Pressure.CrossfireUntil=State.Time+6.f;
        Check(LeaveRoad(H,H.Order.Slot) && !Grid.Road(H.FinalGoal),TEXT("even pinned or ordered infantry must clear the road"));
        for(int I=0;I<96 && H.Crossing.bRunning;++I){State.Time+=1.f/30;Walk(H,1.f/30);}
        Check(!Grid.Road(H.Foot),TEXT("a pin cannot stop road recovery"));
        H.Order={}; H.Assignment={}; H.Pressure={}; H.Mind.Travel={};
        H.Foot=Grid.At(0.,-620.); H.Seen={};
        H.Path={Grid.At(0.,780.)}; H.Step=0; H.FinalGoal=H.Path[0];
        SetAction(H,ECombatAction::Move);
        const int Smokes=H.Kit.Smokes;
        H.Kit.Smokes=0;
        const auto OldSmoke=MoveTemp(State.Smoke);
        const int DepotStock=State.SmokeStock[H.Team];
        State.SmokeStock[H.Team]=0;
        State.Smoke.Add({Grid.Centre,State.Time-4.f});
        Walk(H,1.f/30);
        Check(!Grid.Road(H.Foot) && H.Crossing.bWaiting && !H.Moving(),
            TEXT("smoke centred on the walking route never grants clearance"));
        const auto Start=H.Foot;
        State.Smoke[0]={Grid.At(1500.,0.),State.Time-14.f};
        State.Time+=.2f;Walk(H,1.f/30);
        Check(Start==H.Foot && H.Crossing.bWaiting,TEXT("smoke must outlast the crossing"));
        State.Smoke.Add({Grid.At(1500.,0.),State.Time});
        FVector GapInScreen;
        Check(!CrossingProtected(H,GapInScreen),TEXT("two smoke clouds with a time gap cannot clear a crossing"));
        State.Smoke.RemoveAt(0);
        State.Time+=.2f;Walk(H,1.f/30);
        Check(Start==H.Foot && H.Crossing.bWaiting,TEXT("smoke still forming does not clear the street"));
        {
            const auto Since=H.Crossing.Since;
            H.Crossing.Since=State.Time-16.1f;
            State.Smoke[0].StoryStamp=State.Time-6.7f;
            State.Time+=.25f;
            H.Crossing.NextCheck=0;
            Walk(H,1.f/30);
            Check(H.Crossing.bWaiting && Start==H.Foot,
                TEXT("a late canister keeps the lane reserved while it blooms"));
            H.Crossing.Since=Since;
        }
        State.Time+=3.f;
        D.Foot=H.Crossing.Exit;
        Walk(H,1.f/30);
        Check(Start==H.Foot && !H.Crossing.bRunning,TEXT("do not run into a blocked exit"));
        D.Foot=Grid.At(-2000.,-1000.);
        H.Mind.Travel={}; H.Crossing={}; H.Path={Grid.At(0.,780.)};H.Step=0; H.FinalGoal=H.Path[0];
        SetAction(H,ECombatAction::Move);
        Grid.bStepBlocked=true;
        const auto Departures=RoadAudit.Legs;
        State.Time+=.2f; Walk(H,1.f/30);
        Check(H.Crossing.bWaiting && H.Foot==Start && RoadAudit.Legs==Departures,
            TEXT("a blocked first footfall cannot register a departure"));
        Grid.bStepBlocked=false;
        State.Time+=.2f; Walk(H,1.f/30);
        Check(H.Crossing.bRunning && H.Moving(),TEXT("a fully formed screen opens a free lane"));
        bool Passed=false,Continuous=true;
        const int Ammo=H.Ammo;
        while(H.Crossing.bRunning && State.Time-State.Smoke[0].Born<9.f)
        {
            const auto Old=H.Foot;
            if(Grid.Road(Old))
            {
                Passed=true;
                H.Pressure.CrossfireUntil=State.Time+1.f;
                H.Ammo=0;
                H.Path.Reset();H.Mind.Travel.YieldUntil=State.Time+1.f;
                Decide(H);
            }
            State.Time+=1.f/30; Walk(H,1.f/30); RefreshStance(H);
            if(Grid.Road(H.Foot))Continuous&=FVector::Dist2D(Old,H.Foot)>6. &&
                H.Body.Stance==EBodyStance::LowRun && !H.Firing() && H.Action==ECombatAction::Bound;
        }
        Check(Passed && Continuous && !Grid.Road(H.Foot) && (H.Foot-Grid.Centre).Dot(Grid.Across)>0.,
            TEXT("no stop, reload, dive or shooting mid-crossing when pinned or replanned"));
        // Run parallel to the rim of a mature cloud. These offsets produce
        // six, five and four blocked strips of the same 48 cm silhouette.
        for(auto* Field:{&Grid,&Orthogonal})
        {
            TGuardValue<FCombatRouteProvider*> EdgeMap(RouteProvider,Field);
            TGuardValue<bool> FieldGuard(Field->bField,true);
            TGuardValue<float> ClockGuard(State.Time,State.Time);
            FCombatFighter Skim;
            Skim.Id=H.Id; Skim.Squad=H.Squad; Skim.Team=H.Team;
            Skim.Foot=Field->At(-900.,790.);
            Skim.Seen={Field->At(3350.,790.),State.Time,7,true};
            Skim.FinalGoal=Field->At(0.,790.);
            Skim.Position={0,Skim.FinalGoal,Skim.FinalGoal,Skim.Seen,false};
            Skim.Path={Skim.FinalGoal}; Skim.Action=ECombatAction::Move;
            const bool Planned=PlanCrossing(Skim) && Skim.Crossing.Rays.Num()>1;
            Check(Planned,TEXT("survey a nine metre run parallel to the smoke edge"));
            if(!Planned)continue;
            FVector Request;
            int Width=0;
            auto TestRim=[&](double Side,float Age=3.f,double Ahead=150.)
            {
                State.Smoke={{Field->At(Ahead,790.+Side),State.Time-Age}};
                return CrossingProtected(Skim,Request,&Width);
            };
            for(double Sign:{-1.,1.})
            {
                Check(TestRim(Sign*696.) && Width==60,TEXT("six tenths on either shoulder clears the run"));
                Check(!TestRim(Sign*701.) && Width==50,TEXT("half a silhouette is not enough"));
                Check(!TestRim(Sign*706.) && Width==40,TEXT("four tenths cannot clear a run"));
            }
            Check(!TestRim(696.,.3f) && !TestRim(696.,13.f),
                TEXT("an edge must already exist and last through arrival"));
            Check(!TestRim(0.,3.f,-1100.),TEXT("a dense cloud behind the runner cannot clear the lane"));
            Check(TestRim(445.,3.f,3351.) && Width==100 && !TestRim(0.,3.f,4010.),
                TEXT("count the optical depth in front of an observer inside smoke, not behind the observer"));
            State.Smoke={{Field->At(150.,790.-706.),State.Time-3.f},{Field->At(150.,790.+706.),State.Time-3.f}};
            const auto& ExitRay=Skim.Crossing.Rays.Last();
            Check(Obscuration(ExitRay.Point,ExitRay.Source)<FCombatSmoke::BlockThreshold &&
                CrossingProtected(Skim,Request,&Width) && Width==80,
                TEXT("both shoulders can be screened even when a narrow slit leaves the centre visible"));
            Check(TestRim(694.,3.f,100.) && Width==60,
                TEXT("a nearby rim may screen the last step even within the throw setback"));
            Skim.Crossing.Screen=State.Smoke[0].Origin;
            Check(!ValidScreenLanding(Skim,Skim.Crossing.Screen),
                TEXT("borrowing a nearby rim does not move new grenade landings onto the route"));
            {
                // At this distance there is no room to aim a new canister.
                // Do not discard the destination before inspecting old smoke.
                auto ReachesClosePost=[&](double Offset)
                {
                    FCombatFighter Close;
                    Close.Id=H.Id; Close.Squad=H.Squad; Close.Team=H.Team;
                    Close.Foot=Field->At(-330.,790.);
                    Close.Seen={Field->At(515.,790.),State.Time,7,true};
                    Close.Path={Skim.FinalGoal};
                    State.Smoke={{Field->At(115.,790.+Offset),State.Time-3.f}};
                    return SelectCoverLeg(Close,Skim.FinalGoal,ECoverLeg::Advance) &&
                        Close.FinalGoal.Equals(Skim.FinalGoal,.1) && PlanCrossing(Close) &&
                        CrossingProtected(Close,Request,&Width);
                };
                Check(ReachesClosePost(696.) && Width==60 && !ReachesClosePost(706.),
                    TEXT("a close observer still allows a six-tenths edge, not a new throw or a thin rim"));
            }
            Skim.Mind.Tracks.AddDefaulted();
            Skim.Mind.Tracks.Last().Report={Field->At(-4000.,790.),State.Time,8,true};
            SurveyExposure(Skim);
            Check(!TestRim(696.) && Width==0,TEXT("never average partial coverage across opposite observers"));
            Skim.Mind.Tracks.Reset();
            SurveyExposure(Skim);
            State.Smoke.Reset();
            FCombatThrow Flight;
            Flight.Kind=ECombatPayload::Smoke; Flight.Beneficiary=Skim.Id;
            State.Projectiles.Add(Flight);
            Walk(Skim,1.f/30);
            State.Projectiles.Pop();
            Check(Skim.Crossing.bWaiting && !Skim.Moving(),TEXT("a smoke grenade in flight supplies no width"));
            State.Time+=.2f;
            Check(TestRim(696.,3.f,100.) && Width==60 &&
                Skim.Crossing.Clearance(State.Smoke[0].Origin)<State.Smoke[0].Radius(State.Time),
                TEXT("the actual walking line can touch a smoke cloud, not just its distant shadow"));
            const auto Before=RoadAudit;
            for(int Tick=0;Tick<120 && Skim.Crossing.Busy();++Tick)
            {
                Skim.PreviousFoot=Skim.Foot;
                Walk(Skim,1.f/30);
                AuditRoadStep(Skim);
                State.Time+=1.f/30;
            }
            const int Steps=RoadAudit.EdgeSteps-Before.EdgeSteps;
            Check(Skim.AtCover() && !Skim.Crossing.Busy() && RoadAudit.EdgeLegs==Before.EdgeLegs+1 &&
                Steps>0 && Steps==RoadAudit.ScreenSteps-Before.ScreenSteps &&
                RoadAudit.Missing==Before.Missing && RoadAudit.OpenStops==Before.OpenStops,
                TEXT("a six-tenths rim carries a moving fighter all the way without a gap or stop"));
            UE_LOG(LogCombat,Display,TEXT("smoke_edge_test width_pct=%d travel_m=%.2f edge_steps=%d gaps=%d stopped=%d"),
                Width,Skim.Travel*.01,Steps,RoadAudit.Missing-Before.Missing,RoadAudit.OpenStops-Before.OpenStops);
        }
        H.Ammo=Ammo;H.Kit.Smokes=Smokes; H.Pressure={}; H.Mind.Travel={};
        State.Smoke=OldSmoke;State.SmokeStock[H.Team]=DepotStock;
        H.Position=H.LastCover={}; H.Crossing={};
        H.Foot=Grid.At(-62.,750.);D.Foot=Grid.At(62.,750.);
        H.Move=D.Move=FVector::ZeroVector;
        H.LastTransit=State.Time-2.f;
        H.LastHelped=State.Time-1.2f;
        auto Connected=MoveTemp(State.Tactics.Posts);
        Check(!SplitCrowd(H,Grid.At(-1300.,750.)),TEXT("do not disperse into an isolated pocket"));
        State.Tactics.Posts=MoveTemp(Connected);
        H.Mind.Travel.NextSplit=0;
        Check(SplitCrowd(H,Grid.At(-1300.,750.)) && !Grid.CrossesRoad(H.Foot,H.FinalGoal) &&
            FVector::Dist2D(H.FinalGoal,D.Foot)>500.,
            TEXT("a recovered pair can separate from within the normal spacing radius"));
        H.Mind.Travel={}; H.LastHelped=-100.f;
        H.Path={Grid.At(1000.,750.)}; H.Step=0;H.FinalGoal=H.Path[0];
        D.Path={Grid.At(-1000.,750.)};D.Step=0;D.FinalGoal=D.Path[0];
        SetAction(H,ECombatAction::Search);SetAction(D,ECombatAction::Resupply);
        Grid.bWall=true; // Covered passing lane, no smoke needed on either route.
        double Closest=1.e6;
        for(int I=0;I<150;++I)
        {
            State.Time+=1.f/30;
            Walk(H,1.f/30);Walk(D,1.f/30);
            Closest=FMath::Min(Closest,FVector::Dist2D(H.Foot,D.Foot));
        }
        Grid.bWall=false;
        Check(Closest>=87. && FVector::Dist2D(H.Foot,H.FinalGoal)<30. && FVector::Dist2D(D.Foot,D.FinalGoal)<30.,
              TEXT("oncoming friendly supply traffic clears without overlap"));
        H.Foot=Grid.At(80.,750.); D.Foot=Grid.At(0.,750.);
        // A changed drag leg must not silently bypass the crossing controller.
        const FVector OldMedic=H.Foot,OldPatient=D.Foot;
        H.Foot=Grid.At(0.,311.);D.Foot=Grid.At(0.,379.);
        Squad.Helper=H.Id; Squad.Casualty=D.Id;
        Squad.Evac.bFallback=true; Squad.Evac.Started=State.Time-1.f;
        Squad.Evac.Trail={H.Foot};
        H.Path={Grid.Centre};H.Step=0;H.Action=ECombatAction::Drag;
        MoveEvacuation(H,1.f/30);
        Check(!Grid.Road(H.Foot) && H.Foot==Grid.At(0.,311.) && Squad.Evac.BlockedSince>=0,
            TEXT("a replanned tow cannot enter the road without clearance"));
        Squad.Evac={};Squad.Helper=Squad.Casualty=INDEX_NONE;
        H.Foot=OldMedic;D.Foot=OldPatient;D.Lift=0;H.Path.Reset();SetAction(H,ECombatAction::Look);
        const int PatientAmmo=D.Ammo;
        D.Health=0;DownFighter(D,Grid.At(2000.,0.));
        State.Time+=1.f;AssignRescue(0);Decide(H);
        Check(Squad.Helper==H.Id && Squad.Evac.bInPlace,TEXT("last helper treats a protected patient in place"));
        State.Time+=.2f;Decide(H);
        State.Time+=1.f;Decide(H);
        const float Care=D.Care;
        Grid.bBlocked=true;
        State.Time+=.2f;Decide(H);
        State.Time+=.45f;Decide(H);
        Check(Care>0 && Care==D.Care && Squad.Helper==H.Id,TEXT("obstruction pauses aid without erasing progress"));
        Grid.bBlocked=false;
        State.Time+=.1f;Decide(H);
        Check(Care==D.Care,TEXT("blocked time cannot count as treatment"));
        for(int I=0;I<100 && !D.Active();++I){State.Time+=.2f;Decide(H);}
        Check(D.Active() && D.Health==State.Rules.ReviveHealth && PatientAmmo==D.Ammo && Squad.Helper<0,
            TEXT("resume treatment without issuing ammunition"));
        State.Time+=State.Rules.RepeatWoundSeconds+1.f;
        H.Foot=Grid.At(0.,580.);D.Foot=Grid.Centre;
        State.Smoke.Add({Grid.At(1100.,0.),State.Time-2.f});
        D.Health=0;DownFighter(D,Grid.At(2000.,0.));
        Check(FMath::IsNearlyEqual(D.BleedSeconds(State.Rules),State.Rules.RescueWindow*State.Rules.WoundTimeFactor),
            TEXT("subsequent wound window"));
        State.Time+=1.f;AssignRescue(0);Decide(H);
        bool StoppedOnRoad=false;
        for(int I=0;I<120 && !Squad.Evac.Planned();++I)
        {
            const FVector Before=H.Foot;
            State.Time+=1.f/30;
            Decide(H);Walk(H,1.f/30);
            StoppedOnRoad|=Grid.Road(H.Foot) && Before==H.Foot;
        }
        Check(!StoppedOnRoad && Squad.Evac.bFallback && !Grid.Road(Squad.Evac.PatientSpot),TEXT("evacuation without authored slots"));
        bool Obstructed=false, Resumed=false;
        for(int I=0;I<850 && !D.Active() && Squad.Helper==H.Id;++I)
        {
            State.Time+=1.f/30;
            if(I%5==0){AssignRescue(0);Decide(H);}
            if(H.Action==ECombatAction::Drag && D.Lift>=1.f && !Grid.Road(H.Foot) && !Obstructed)
            {
                Obstructed=true;Grid.bBlocked=true;
            }
            if(Grid.bBlocked && Squad.Evac.BlockedSince>=0 && State.Time-Squad.Evac.BlockedSince>.5f)
            {
                Grid.bBlocked=false;Resumed=H.Action==ECombatAction::Drag;
            }
            Walk(H,1.f/30);
        }
        Check(Obstructed && Resumed && D.Active() && !Grid.Road(D.Foot) && H.Rescues==2 &&
            FMath::IsNearlyEqual(D.Health,State.Rules.ReviveHealth*State.Rules.WoundHealthFactor),
            TEXT("drag survives a brief blockage and ends in a second revival"));

        {
            const auto SavedSmoke=MoveTemp(State.Smoke);
            Grid.bField=true;
            FCombatFighter Walker;
            Walker.Id=H.Id;
            Walker.Foot=Grid.At(0.,-790.);
            Walker.Seen={Grid.At(3350.,0.),State.Time,7,true};
            Walker.Position={0,Grid.At(0.,790.),Grid.At(0.,790.),Walker.Seen,false};
            Walker.Action=ECombatAction::Bound;
            Walker.Path={Grid.At(240.,-80.),Walker.Position.Hide};
            Walker.FinalGoal=Walker.Position.Hide;
            Check(!Grid.CrossesRoad(Walker.Foot,Walker.FinalGoal) && PlanCrossing(Walker) &&
                Walker.Crossing.Route.Num()==2 && !Walker.Crossing.Rays.IsEmpty(),
                TEXT("a bend across a roadless field is surveyed from the start"));
            FVector Proposed;
            const bool HeldForSmoke=!CrossingProtected(Walker,Proposed);
            Walker.Crossing.Screen=Proposed;
            Check(HeldForSmoke && ValidScreenLanding(Walker,Proposed) &&
                Walker.Crossing.Clearance(Proposed)>710. && (Proposed-Grid.Centre).Dot(Grid.Along)>0.,
                TEXT("the screen goes on the reported side and away from both edges"));
            const auto FirstScreen=Proposed;
            State.Smoke={{Grid.Centre,State.Time-3.f},{Grid.At(-1230.,0.),State.Time-3.f}};
            Check(!CrossingProtected(Walker,Proposed),TEXT("smoke on the path or behind it is insufficient"));
            State.Smoke={{FirstScreen,State.Time-3.f}};
            Check(CrossingProtected(Walker,Proposed),TEXT("an off-path screen occludes the whole bent run"));
            {
                // Most of this oblique lane is covered right now. By the
                // time a second canister blooms the original cloud fades.
                FCombatFighter LongRun=Walker;
                LongRun.Foot=Grid.At(-1250.,1510.);
                LongRun.Position.Hide=Grid.At(1250.,-910.);
                LongRun.Path={Grid.At(-610.,1390.),LongRun.Position.Hide};
                LongRun.FinalGoal=LongRun.Position.Hide;
                LongRun.Seen.Last=Grid.At(4450.,0.);
                LongRun.Crossing={};
                auto Clouds=MoveTemp(State.Smoke);
                State.Smoke={{Grid.At(1960.,630.),State.Time-8.f}};
                FVector Replacement=LongRun.Foot;
                const bool Replan=PlanCrossing(LongRun) && !CrossingProtected(LongRun,Replacement);
                State.Smoke={{Replacement,State.Time-2.f}};
                Check(Replan && CrossingProtected(LongRun,Proposed),
                    TEXT("a replacement cloud also covers the part fading during delivery"));
                State.Smoke=MoveTemp(Clouds);
            }
            Walker.Mind.Tracks.AddDefaulted();
            auto& Flank=Walker.Mind.Tracks.Last();
            Flank.Report={Grid.At(-3350.,0.),State.Time,8,true};
            Flank.ReadyAt=State.Time+.4f;
            SurveyExposure(Walker);
            Check(CrossingProtected(Walker,Proposed),TEXT("a delayed report supplies no premature location"));
            State.Time+=.5f;
            SurveyExposure(Walker);
            Check(!CrossingProtected(Walker,Proposed) && (Proposed-Grid.Centre).Dot(Grid.Along)<0.,
                TEXT("one screen cannot clear opposing sight lines"));
            State.Smoke.Add({Proposed,State.Time-3.f});
            Check(CrossingProtected(Walker,Proposed),TEXT("both exposed sectors require actual opacity"));
            Grid.bWall=true;State.Smoke.Reset();
            State.Tactics.Rebuild(Grid); // New wall changes the geometry revision.
            SurveyExposure(Walker);
            Check(Walker.Crossing.Rays.IsEmpty() && CrossingProtected(Walker,Proposed),
                TEXT("a solid wall already hides the route and costs no smoke"));
            Grid.bWall=false;
            State.Tactics.Rebuild(Grid);
            Walker.Crossing={}; Walker.Position={};
            Walker.FinalGoal=Grid.Centre; Walker.Path={Grid.Centre}; Walker.Step=0;
            Check(!SelectCoverLeg(Walker,Grid.Centre,ECoverLeg::Advance) ||
                (Walker.Position.Valid() && Grid.Sheltered(Walker.FinalGoal,Walker.Seen.Last)),
                TEXT("an uncovered command point cannot become the end of a bound"));
            Grid.bField=false;
            State.Smoke=SavedSmoke;
        }

        // Identical timing draws make an exact collision in the absence of
        // squad spacing. The second rifle can overlap, just not in lockstep.
        const auto Contact=FCombatContact{Grid.At(4300.,750.),State.Time,7,true};
        TGuardValue<float> Gap(State.Rules.Decisions.BurstSpacingSeconds,.19f);
        for(auto* Rifle:{&D,&H})
        {
            const int Id=Rifle->Id;
            *Rifle=FCombatFighter{};
            Rifle->Id=Id;
            Rifle->Foot=Grid.At(0.,750.+Id*210.);
            Rifle->BurstTarget=Contact;
            Rifle->Position={FCombatPosition::LocalSlot,Rifle->Foot,Rifle->Foot,Contact,true};
            Rifle->Mind.Cadence.Initialize(1357);
            StartBurst(*Rifle,ECombatAction::CoverFire);
        }
        Check(H.BurstSize==D.BurstSize && H.NextShot-D.NextShot>.12f && H.NextShot-State.Time<.9f,
            TEXT("desynchronise matching burst starts and ends within the wait budget"));
        D.Crouch=1.f;
        D.Body.Intent=EFireIntent::Area;
        UpdatePosture(D,1.f/30.f);
        Check(D.Firing() && D.Position.Protects(Grid,D.Foot,Contact.Last),
            TEXT("support fires from physical cover"));
        FCombatFighter Exposed=D;
        Exposed.Position={};Exposed.Action=ECombatAction::Look;
        Exposed.Assignment.bCovering=true;
        Exposed.Pressure.CrossfireUntil=State.Time+10.f;
        Exposed.LastTransit=State.Time-120.f;
        Exposed.Body.Prone=1.f;
        StartBurst(Exposed,ECombatAction::CoverFire);
        Check(!Exposed.Firing(),TEXT("prone, covering and pinned never authorise an open burst"));
        H.Foot=Grid.Centre;
        H.Pressure.CrossfireUntil=H.NextShot-.01f;
        State.Time=H.NextShot;
        const int Before=H.Ammo;
        Fire(H);
        Check(!H.Firing() && H.Ammo==Before,TEXT("expired street defence cannot start a delayed burst"));
    }
    ResetEncounter();
    UE_LOG(LogCombat,Display,TEXT("ai_test cases=%d failures=%d"),Cases,Failures);
    return !Failures;
}
#endif
