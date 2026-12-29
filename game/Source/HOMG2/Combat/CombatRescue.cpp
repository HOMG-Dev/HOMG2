#include "Combat/CombatBattle.h"
#include "Components/SkeletalMeshComponent.h"

using EA=ECombatAction;
namespace
{
constexpr double GripDistance=68.;

double Gap(FVector A,FVector B){return FVector::Dist2D(A,B);}
FVector UpAt(FVector P,double Height){P.Z+=Height;return P;}
}

void ACombatBattleSimulation::DownFighter(FCombatFighter& F,FVector Source)
{
    FCombatWeaponSystem{State,RoutesRef(),*this,Witnesses,bTrace}.DownFighter(F,Source);
}

void FCombatWeaponSystem::DownFighter(FCombatFighter& F,FVector Source)
{
    F.Order={};
    F.Assignment={};
    F.Mind.EvadeUntil=F.Mind.DiveUntil=F.Mind.ProneUntil=0;
    F.Body.Weapon=EWeaponPosture::Ready;
    if(Trace && F.Strike.Active())UE_LOG(LogCombat,Display,TEXT("strike_cancel %.3f %d"),State.Time,F.Id);
    F.Strike={};
    auto& Q=State.Squads[F.Squad];
    if(Q.Helper==F.Id) Host.CancelRescue(F.Squad,TEXT("helper_down"));
    Host.CancelThrow(F,TEXT("down"));
    F.WoundSource=Source;
    F.FailedHelper=F.FailedShelter=INDEX_NONE;
    F.Lift=0;
    F.FallVelocity=F.Move*.7+(F.Foot-Source).GetSafeNormal2D()*72.;
    F.DownAt=State.Time;
    F.RetryRescueAt=State.Time+.85f;
    Host.LetGo(F);
    F.Move=FVector::ZeroVector;
    if(Trace && F.Burst>0 && F.Burst<F.BurstSize)
        UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d down"),State.Time,F.Id);
    if(F.Burst>0)Events.BurstInterrupted(F.Id);
    F.bDead=State.Time-F.LastHelped<State.Rules.RepeatWoundSeconds;
    F.Burst=0;
    F.bDirectRoomFire=F.bDefensiveFire=false;
    F.bOverwatch=false;
    Host.SetAction(F,F.bDead?EA::Lost:EA::Wounded);
}

void ACombatBattleSimulation::CancelRescue(int SquadId,const TCHAR* Reason)
{
    FCombatRescueSystem{State,RoutesRef(),*this,Witnesses,bTrace}.CancelRescue(SquadId,Reason);
}

void FCombatRescueSystem::CancelRescue(int SquadId,const TCHAR* Reason)
{
    auto& Q=State.Squads[SquadId];
    if(Q.Helper<0)return;
    auto& H=State.Units[Q.Helper];
    auto& D=State.Units[Q.Casualty];
    Events.Add({ECombatWitnessKind::Abort,State.Time,H.Id,D.Id,H.Foot,D.Foot});
    if(Trace)UE_LOG(LogCombat,Display,TEXT("evac_cancel %.2f %d %d %s"),State.Time,H.Id,D.Id,Reason);
    if(D.Action==EA::Dragged)Host.SetAction(D,D.bDead?EA::Lost:EA::Wounded);
    D.Move=FVector::ZeroVector;
    D.Lift=0;
    D.RetryRescueAt=State.Time+.85f;
    D.FailedHelper=H.Id;
    D.FailedShelter=Q.Evac.Slot;
    D.RetryShelterAt=State.Time+5.f;
    H.AidTime=0;
    H.NextPlan=0;
    H.Path.Reset();
    if(H.Active())Host.SetAction(H,EA::Look);
    Q.Helper=Q.Casualty=INDEX_NONE;
    Q.Evac={};
}

void ACombatBattleSimulation::AssignRescue(int SquadId)
{
    const auto& Q=State.Squads[SquadId];
    // Follow the fallen torso, not the point where the standing soldier was hit.
    // Once pulling starts, the walked path is the handle target, not a teleport.
    if(!State.bFastForward)
    {
        for(auto& D:State.Units)
        {
            if(D.Squad!=SquadId || D.Action!=EA::Wounded || !Figures[D.Id]->IsRagdoll() ||
               (Q.Casualty==D.Id && Q.Evac.Slot>=0))continue;
            const FVector Rest=RoutesRef().Ground(Figures[D.Id]->DragAnchor());
            if(Gap(Rest,D.Foot)>5. && RoutesRef().CanPass(D.Foot,Rest))D.Foot=Rest;
        }
    }
    FCombatRescueSystem{State,RoutesRef(),*this,Witnesses,bTrace}.AssignRescue(SquadId);
}

void FCombatRescueSystem::AssignRescue(int SquadId)
{
    auto& Q=State.Squads[SquadId];
    if(Q.Helper>=0)
    {
        const auto& H=State.Units[Q.Helper];
        const auto& D=State.Units[Q.Casualty];
        if(!H.Active() || D.Active() || D.bDead)CancelRescue(SquadId,TEXT("unavailable"));
        else if(H.Suppression>82 || H.Stamina<4 || H.Health<16 ||
           (H.Pressure.Pinned(State.Time) && H.Action!=EA::Drag && H.Action!=EA::Aid))CancelRescue(SquadId,TEXT("pinned"));
        else if(State.Time-Q.Evac.LastProgress>3.f && H.Action!=EA::Aid)CancelRescue(SquadId,TEXT("stuck"));
        else return;
    }
    if(Host.CountActive(Q.Team)<2)return;
    double Best=3000.;
    for(const auto& D:State.Units)
    {
        if(D.Squad!=SquadId || D.Active() || D.bDead || State.Time<D.RetryRescueAt ||
           State.Time-D.DownAt>State.Rules.RescueWindow-State.Rules.TreatmentSeconds-.6f)continue;
        for(const auto& H:State.Units)
        {
            if(H.Squad!=SquadId || !H.Active() || H.Health<29 || H.Suppression>62 ||
               H.Pressure.Pinned(State.Time) || State.Time-H.LastIncoming<1.4f ||
               H.Stamina<14 || H.Action==EA::Reload || H.Action==EA::Bandage ||
               H.Exposing() || H.Throwing() || H.Action==EA::Retract || State.Time<H.StopUntil)continue;
            const double Cost=Gap(H.Foot,D.Foot)+H.Suppression*16.+(H.Kit.IsHeavy()?380.:H.Kit.Role==ECombatRole::Medic?-760.:0.)+(H.Lane!=D.Lane?420.:0.)
                +(D.FailedHelper==H.Id && State.Time<D.RetryShelterAt?720.:0.);
            if(Cost<Best){Best=Cost;Q.Helper=H.Id;Q.Casualty=D.Id;}
        }
    }
    if(Q.Helper<0)return;
    auto& H=State.Units[Q.Helper];
    H.bOverwatch=false;
    H.AidTime=0;
    Host.LetGo(H);
    Q.Evac={};
    Q.Evac.LastProgress=State.Time;
    Q.Evac.Threat=State.Units[Q.Casualty].WoundSource;
    Events.Add({ECombatWitnessKind::Rescue,State.Time,Q.Helper,Q.Casualty,State.Units[Q.Helper].Foot,State.Units[Q.Casualty].Foot});
    if(Trace)UE_LOG(LogCombat,Display,TEXT("t=%.1f rescue %d -> %d"),State.Time,Q.Helper,Q.Casualty);
}

bool FCombatRescueSystem::SelectEvacuationRoute(FCombatFighter& H,FCombatFighter& D)
{
    auto& E=State.Squads[H.Squad].Evac;
    // The attacker position is frozen at the hit. No tracking through solid walls.
    const double Budget=FMath::Min(1840.,(State.Rules.RescueWindow-(State.Time-D.DownAt)-State.Rules.TreatmentSeconds-1.6)*State.Rules.DragSpeed);
    struct FSpot {int32 Slot; FVector Medic; double Cost;};
    TArray<FSpot> Choices;
    auto Occupied=[this,&H](FVector P)
    {
        for(const auto& U:State.Units)
        {
            if(U.Id==H.Id || !U.Active())continue;
            if(Gap(P,U.Foot)<124. || (U.Position.Valid() && Gap(P,U.Position.Hide)<133.))return true;
        }
        return false;
    };
    for(int32 I=0;I<Routes.Cover.Num();++I)
    {
        const auto& C=Routes.Cover[I];
        if(C.Surface.IsNone())continue;
        const FVector P=C.Foot;
        if(State.Time<D.RetryShelterAt && Routes.Cover.IsValidIndex(D.FailedShelter) &&
           Gap(P,Routes.Cover[D.FailedShelter].Foot)<120.)continue;
        const double Dist=Gap(D.Foot,P);
        if(Dist<95. || Dist+GripDistance>Budget || Occupied(P))continue;
        if(C.Normal.Dot((P-E.Threat).GetSafeNormal2D())<.08 || !Routes.Sheltered(P,E.Threat) || Routes.Road(P))continue;
        const FVector Tangent(-C.Normal.Y,C.Normal.X,0);
        if(!Routes.Sheltered(P+Tangent*30.,E.Threat) || !Routes.Sheltered(P-Tangent*30.,E.Threat))continue;
        // Leave room for the casualty's legs and for a kneeling teammate on the protected side.
        for(double Side:{1.,-1.})
        {
            const FVector Medic=Routes.Ground(P+Tangent*(Side*GripDistance));
            const FVector Feet=Routes.Ground(P-Tangent*(Side*125.));
            if(Occupied(Medic) || Routes.Road(Medic) || Routes.Road(Feet) ||
               !Routes.Sheltered(Medic,E.Threat) || !Routes.CanPass(P,Medic) || !Routes.CanPass(P,Feet) ||
               FMath::Abs(P.Z-Medic.Z)>35.)continue;
            const double Turn=1.-(P-D.Foot).GetSafeNormal2D().Dot(Tangent*Side);
            const double Cost=Dist+Turn*86.+(Routes.CanPass(H.Foot,P)?0.:430.);
            Choices.Add({I,Medic,Cost});
        }
    }
    Choices.Sort([](const FSpot& A,const FSpot& B){return A.Cost<B.Cost;});
    for(const auto& C:Choices)
    {
        const FVector P=Routes.Cover[C.Slot].Foot;
        if(!Host.AssignPath(H,P,true) || Gap(H.Path.Last(),P)>4.)continue;
        double Len=GripDistance;
        FVector Prev=H.Foot;
        for(FVector Next:H.Path){Len+=Gap(Prev,Next);Prev=Next;}
        if(Len>Budget || Len>Gap(P,D.Foot)*1.8+390.)continue;
        const FVector Toward=(Routes.CanPass(D.Foot,P)?P:H.Path[0])-D.Foot;
        const FVector Pickup=Routes.Ground(D.Foot+Toward.GetSafeNormal2D()*GripDistance);
        if(!Routes.CanPass(D.Foot,Pickup))continue;
        H.Path.Reset();
        if(Gap(H.Foot,Pickup)>18. && (!Host.AssignPath(H,Pickup,true) || Gap(H.Path.Last(),Pickup)>4.))continue;
        E.Slot=C.Slot;
        E.Pickup=Pickup;
        E.PatientSpot=P;
        E.MedicSpot=C.Medic;
        E.LastProgress=State.Time;
        Host.SetAction(H,EA::Rescue);
        return true;
    }
    return false;
}

bool FCombatRescueSystem::SafeForAid(const FCombatFighter& H,const FCombatFighter& D) const
{
    const auto& E=State.Squads[H.Squad].Evac;
    if(E.Slot<0 || E.Dropped<0.f || E.Distance<85. || D.Active() || D.bDead ||
       Gap(H.Foot,E.MedicSpot)>8. || Gap(D.Foot,E.PatientSpot)>8. ||
       Routes.Road(H.Foot) || Routes.Road(D.Foot) ||
       !Routes.Sheltered(H.Foot,E.Threat) || !Routes.Sheltered(D.Foot,E.Threat) ||
       !Routes.Sees(UpAt(H.Foot,86.),UpAt(D.Foot,38.)))return false;
    if(State.Time-H.LastIncoming<1.6f && H.Seen.bVisual && State.Time-H.Seen.Stamp<1.6f &&
       (!Routes.Sheltered(H.Foot,H.Seen.Last) || !Routes.Sheltered(D.Foot,H.Seen.Last)))return false;
    return Host.CheckReleasedBody(H,D);
}

bool ACombatBattleSimulation::Rescue(FCombatFighter& H)
{
    return FCombatRescueSystem{State,RoutesRef(),*this,Witnesses,bTrace}.Rescue(H);
}

bool FCombatRescueSystem::Rescue(FCombatFighter& H)
{
    auto& Q=State.Squads[H.Squad];
    if(Q.Casualty<0)return false;
    auto& D=State.Units[Q.Casualty];
    auto& E=Q.Evac;
    H.AimPoint=D.Foot;
    if(E.Slot==INDEX_NONE)
    {
        if(Gap(H.Foot,D.Foot)<=112. && Routes.CanPass(H.Foot,D.Foot) &&
           Routes.Sees(UpAt(H.Foot,89.),UpAt(D.Foot,42.)))
        {
            if(SelectEvacuationRoute(H,D))return true;
            CancelRescue(H.Squad,TEXT("no_shelter"));
            D.RetryRescueAt=State.Time+3.f;
            return false;
        }
        H.AidTime=0;
        if(H.Action!=EA::Rescue || State.Time>=H.NextPlan || !H.HasRoute())
            if(!Host.AssignPath(H,D.Foot,true))
            {
                CancelRescue(H.Squad,TEXT("unreachable"));
                return false;
            }
        if(H.Moving())E.LastProgress=State.Time;
        Host.SetAction(H,EA::Rescue);
        return true;
    }
    if(H.Action==EA::Rescue)
    {
        if(Gap(H.Foot,E.Pickup)>21.)
        {
            if(!H.HasRoute())CancelRescue(H.Squad,TEXT("pickup_blocked"));
            return true;
        }
        if(!Routes.CanPass(H.Foot,D.Foot) || Gap(H.Foot,D.Foot)>96. ||
           !Host.WithinGrip(H,D) ||
           !Host.AssignPath(H,E.PatientSpot,true) || Gap(H.Path.Last(),E.PatientSpot)>4.)
        {
            CancelRescue(H.Squad,TEXT("lost_grip"));
            return true;
        }
        H.Path.Add(E.MedicSpot);
        H.FinalGoal=E.MedicSpot;
        E.Trail={H.Foot};
        E.Started=E.LastProgress=State.Time;
        D.Lift=0;
        Host.SetAction(H,EA::Drag);
        Host.SetAction(D,EA::Dragged);
        Events.Add({ECombatWitnessKind::Drag,State.Time,H.Id,D.Id,H.Foot,D.Foot});
        if(Trace)UE_LOG(LogCombat,Display,TEXT("drag %.2f %d %d %d %d %.2f %.2f %.2f %.2f %s"),
            State.Time,H.Id,D.Id,E.Slot,Routes.Road(D.Foot),D.Foot.X*.01,D.Foot.Y*.01,E.PatientSpot.X*.01,E.PatientSpot.Y*.01,
            *Routes.Cover[E.Slot].Surface.ToString());
    }
    if(E.Dropped<0)return true;
    if(State.Time-E.Dropped<.5f)return true;
    if(!SafeForAid(H,D))
    {
        H.AidTime=0;
        if(H.Action==EA::Aid || State.Time-E.Dropped>1.4f)CancelRescue(H.Squad,TEXT("unsafe"));
        return true;
    }
    if(H.Action!=EA::Aid)
    {
        Host.SetAction(H,EA::Aid);
        Events.Add({ECombatWitnessKind::Aid,State.Time,H.Id,D.Id,H.Foot,D.Foot});
        if(Trace)UE_LOG(LogCombat,Display,TEXT("aid %.2f %d %d %d %.2f %d %d %d %d %.2f %.2f"),
            State.Time,H.Id,D.Id,E.Slot,E.Distance*.01,Routes.Road(H.Foot),Routes.Road(D.Foot),
            Routes.Sheltered(H.Foot,E.Threat),Routes.Sheltered(D.Foot,E.Threat),D.Foot.X*.01,D.Foot.Y*.01);
    }
    H.AidTime=State.Time-H.LastAction;
    if(H.AidTime+.001f>=State.Rules.TreatmentSeconds*H.Mind.TreatmentScale)
    {
        D.Health=46;D.Suppression=24;D.Organisation=55;D.Stamina=48;
        D.NextPlan=0;D.LastHelped=State.Time;D.bDressing=false;
        D.StopUntil=State.Time+1.05f;D.NextShot=State.Time+1.05f;
        D.Move=FVector::ZeroVector;
        D.Crouch=1.f;
        D.Body=FCombatBody{}; D.Body.PreviousYaw=D.Body.Yaw=D.Team?180.f:0.f;
        D.Mind.bVisible=false;D.Mind.NextThink=State.Time;
        D.Target=INDEX_NONE; D.Seen={}; D.CloseContact={};
        D.AimPoint=E.Threat;
        Host.SetAction(D,EA::Recover);
        H.NextPlan=0;H.AidTime=0;++H.Rescues;
        Host.SetAction(H,EA::Look);
        Q.Helper=Q.Casualty=INDEX_NONE;
        Q.Evac={};
        Events.Add({ECombatWitnessKind::Revive,State.Time,H.Id,D.Id,H.Foot,D.Foot});
        if(Trace)UE_LOG(LogCombat,Display,TEXT("t=%.1f treatment %d revived %d"),State.Time,H.Id,D.Id);
    }
    return true;
}

void ACombatBattleSimulation::MoveEvacuation(FCombatFighter& H,float Dt)
{
    auto& Q=State.Squads[H.Squad];
    auto& E=Q.Evac;
    H.Move=FVector::ZeroVector;
    if(Q.Helper!=H.Id || Q.Casualty<0 || E.Slot<0){SetAction(H,EA::Look);return;}
    auto& D=State.Units[Q.Casualty];
    D.Move=FVector::ZeroVector;
    if(E.Dropped>=0)return;
    D.Lift=FMath::Clamp((State.Time-E.Started)/.42f,0.f,1.f);
    if(D.Lift<1.f)return;
    if(E.Lowering>=0)
    {
        D.Lift=1.f-FMath::Clamp((State.Time-E.Lowering)/.45f,0.f,1.f);
        if(D.Lift>0.f)return;
        E.Dropped=State.Time;
        Witnesses.Add({ECombatWitnessKind::Drop,State.Time,H.Id,D.Id,H.Foot,D.Foot});
        SetAction(D,EA::Wounded);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("drop %.2f %d %d %d %.2f %.2f %.2f"),
            State.Time,H.Id,D.Id,E.Slot,E.Distance*.01,D.Foot.X*.01,D.Foot.Y*.01);
        return;
    }
    // Stop pulling when a limb snags or the physical body is lagging behind a corner.
    if(!State.bFastForward && Figures[D.Id]->IsRagdoll() &&
       (!Figures[D.Id]->IsHeld() || Gap(Figures[D.Id]->DragAnchor(),D.Foot)>80.))return;
    const double Step=Dt*State.Rules.DragSpeed*(.75+.0025*H.Stamina);
    if(H.HasRoute())
    {
        const FVector Toward=H.Path[H.Step]-H.Foot;
        const FVector Next=Toward.Size2D()<=Step ? H.Path[H.Step] :
            RoutesRef().Ground(H.Foot+Toward.GetSafeNormal2D()*Step);
        if(!RoutesRef().CanPass(H.Foot,Next))return;
        for(const auto& U:State.Units)
        {
            if(U.Id==H.Id || !U.Active() || Gap(Next,U.Foot)>=97.)continue;
            if(Gap(Next,U.Foot)<Gap(H.Foot,U.Foot) && RoutesRef().Sees(UpAt(Next,110.),UpAt(U.Foot,110.)))return;
        }
        H.Move=(Next-H.Foot)/Dt;
        H.Move.Z=0;
        H.Travel+=Gap(Next,H.Foot);
        H.Foot=Next;
        H.LastTransit=E.LastProgress=State.Time;
        H.Stamina=FMath::Max(0.f,H.Stamina-Dt*1.65f);
        E.Trail.Add(Next);
        if(Toward.Size2D()<=Step)++H.Step;
    }
    // Consume only the walked section beyond the grip length. Never cut diagonally through a door jamb.
    double Slack=GripDistance;
    for(int I=1;I<E.Trail.Num();++I)Slack-=Gap(E.Trail[I-1],E.Trail[I]);
    double Advance=FMath::Min(Step*1.45,Gap(D.Foot,E.Trail[0])-Slack);
    while(Advance>.001 && !E.Trail.IsEmpty())
    {
        const FVector To=E.Trail[0]-D.Foot;
        const bool Reached=To.Size2D()<=Advance+.001;
        const FVector Next=Reached?E.Trail[0]:RoutesRef().Ground(D.Foot+To.GetSafeNormal2D()*Advance);
        if(!RoutesRef().CanPass(D.Foot,Next)){CancelRescue(H.Squad,TEXT("blocked"));return;}
        const double Moved=Gap(D.Foot,Next);
        D.Move+=(Next-D.Foot)/Dt;
        D.Foot=Next;
        Advance-=Moved;
        E.Distance+=Moved;
        if(!Reached)break;
        E.Trail.RemoveAt(0,1,EAllowShrinking::No);
    }
    H.AimPoint=D.Foot;
    if(!H.HasRoute() && Gap(D.Foot,E.PatientSpot)<5.)E.Lowering=State.Time;
}

bool ACombatBattleSimulation::WithinGrip(const FCombatFighter& H,const FCombatFighter& D) const
{
    return State.bFastForward || Gap(H.Foot,Figures[D.Id]->DragAnchor())<=112.;
}

bool ACombatBattleSimulation::CheckReleasedBody(const FCombatFighter& H,const FCombatFighter& D) const
{
    const auto& E=State.Squads[H.Squad].Evac;
    // The fixed-clock audit has no physics frames. In play also check the actual released body.
    if(!State.bFastForward)
    {
        const auto* Pawn=Figures[D.Id].Get();
        const FVector Torso=Pawn->DragAnchor();
        if(!Pawn->IsRagdoll() || Pawn->IsHeld() || Gap(Torso,D.Foot)>70. ||
           Torso.Z-D.Foot.Z>72. || Torso.Z<D.Foot.Z-12.)return false;
        const FVector Point=RoutesRef().Ground(Torso);
        if(RoutesRef().Road(Point) || !RoutesRef().Sheltered(Point,E.Threat) ||
           !RoutesRef().Sees(UpAt(H.Foot,86.),Torso))return false;
        static const FName BodyPoints[]={TEXT("head"),TEXT("pelvis"),TEXT("foot_l"),TEXT("foot_r")};
        for(FName Bone:BodyPoints)
            if(RoutesRef().Road(RoutesRef().Ground(Pawn->Body->GetSocketLocation(Bone))))return false;
    }
    return true;
}
