#include "Combat/CombatBattle.h"
#include "Components/SkeletalMeshComponent.h"

using EA=ECombatAction;
namespace
{
constexpr double GripDistance=68.;
constexpr float TreatmentTime=3.2f;
constexpr float DragSpeed=139.f;
double Gap(FVector A,FVector B){return FVector::Dist2D(A,B);}
FVector UpAt(FVector P,double Height){P.Z+=Height;return P;}
}

void ACombatBattleSimulation::DownFighter(FCombatFighter& F,FVector Source)
{
    F.Order={};
    if(bTrace && F.Strike.Active())UE_LOG(LogCombat,Display,TEXT("strike_cancel %.3f %d"),Time,F.Id);
    F.Strike={};
    auto& Q=Squads[F.Team];
    if(Q.Helper==F.Id) CancelRescue(F.Team,TEXT("helper_down"));
    CancelThrow(F,TEXT("down"));
    F.WoundSource=Source;
    F.FailedHelper=F.FailedShelter=INDEX_NONE;
    F.Lift=0;
    F.FallVelocity=F.Move*.7+(F.Foot-Source).GetSafeNormal2D()*72.;
    F.DownAt=Time;
    F.RetryRescueAt=Time+.85f;
    LetGo(F);
    F.Move=FVector::ZeroVector;
    if(bTrace && F.Burst>0 && F.Burst<F.BurstSize)
        UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d down"),Time,F.Id);
    if(F.Burst>0 && !bFastForward)Figures[F.Id]->StopReport();
    F.bDead=Time-F.LastHelped<27.f;
    F.Burst=0;
    F.bDirectRoomFire=F.bDefensiveFire=false;
    F.bOverwatch=false;
    SetAction(F,F.bDead?EA::Lost:EA::Wounded);
}

void ACombatBattleSimulation::CancelRescue(int Side,const TCHAR* Reason)
{
    auto& Q=Squads[Side];
    if(Q.Helper<0)return;
    auto& H=Units[Q.Helper];
    auto& D=Units[Q.Casualty];
    Witnesses.Add({ECombatWitnessKind::Abort,Time,H.Id,D.Id,H.Foot,D.Foot});
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("evac_cancel %.2f %d %d %s"),Time,H.Id,D.Id,Reason);
    if(D.Action==EA::Dragged)SetAction(D,D.bDead?EA::Lost:EA::Wounded);
    D.Move=FVector::ZeroVector;
    D.Lift=0;
    D.RetryRescueAt=Time+.85f;
    D.FailedHelper=H.Id;
    D.FailedShelter=Q.Evac.Slot;
    D.RetryShelterAt=Time+5.f;
    H.AidTime=0;
    H.NextPlan=0;
    H.Path.Reset();
    if(H.Active())SetAction(H,EA::Look);
    Q.Helper=Q.Casualty=INDEX_NONE;
    Q.Evac={};
}

void ACombatBattleSimulation::AssignRescue(int Side)
{
    auto& Q=Squads[Side];
    // Follow the fallen torso, not the point where the standing soldier was hit.
    // Once pulling starts, the walked path is the handle target, not a teleport.
    if(!bFastForward)
    {
        for(auto& D:Units)
        {
            if(D.Team!=Side || D.Action!=EA::Wounded || !Figures[D.Id]->IsRagdoll() ||
               (Q.Casualty==D.Id && Q.Evac.Slot>=0))continue;
            const FVector Rest=RoutesRef().Ground(Figures[D.Id]->DragAnchor());
            if(Gap(Rest,D.Foot)>5. && RoutesRef().CanPass(D.Foot,Rest))D.Foot=Rest;
        }
    }
    if(Q.Helper>=0)
    {
        const auto& H=Units[Q.Helper];
        const auto& D=Units[Q.Casualty];
        if(!H.Active() || D.Active() || D.bDead)CancelRescue(Side,TEXT("unavailable"));
        else if(H.Suppression>82 || H.Stamina<4 || H.Health<16 ||
           (H.Pressure.Pinned(Time) && H.Action!=EA::Drag && H.Action!=EA::Aid))CancelRescue(Side,TEXT("pinned"));
        else if(Time-Q.Evac.LastProgress>3.f && H.Action!=EA::Aid)CancelRescue(Side,TEXT("stuck"));
        else return;
    }
    if(CountActive(Side)<2)return;
    double Best=3000.;
    for(const auto& D:Units)
    {
        if(D.Team!=Side || D.Active() || D.bDead || Time<D.RetryRescueAt ||
           Time-D.DownAt>RescueWindow-TreatmentTime-.6f)continue;
        for(const auto& H:Units)
        {
            if(H.Team!=Side || !H.Active() || H.Health<29 || H.Suppression>62 ||
               H.Pressure.Pinned(Time) || Time-H.LastIncoming<1.4f ||
               H.Stamina<14 || H.Action==EA::Reload || H.Action==EA::Bandage ||
               H.Exposing() || H.Throwing() || H.Action==EA::Retract || Time<H.StopUntil)continue;
            const double Cost=Gap(H.Foot,D.Foot)+H.Suppression*16.+(H.Kit.IsHeavy()?380.:0.)+(H.Lane!=D.Lane?420.:0.)
                +(D.FailedHelper==H.Id && Time<D.RetryShelterAt?720.:0.);
            if(Cost<Best){Best=Cost;Q.Helper=H.Id;Q.Casualty=D.Id;}
        }
    }
    if(Q.Helper<0)return;
    auto& H=Units[Q.Helper];
    H.bOverwatch=false;
    H.AidTime=0;
    LetGo(H);
    Q.Evac={};
    Q.Evac.LastProgress=Time;
    Q.Evac.Threat=Units[Q.Casualty].WoundSource;
    Witnesses.Add({ECombatWitnessKind::Rescue,Time,Q.Helper,Q.Casualty,Units[Q.Helper].Foot,Units[Q.Casualty].Foot});
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("t=%.1f rescue %d -> %d"),Time,Q.Helper,Q.Casualty);
}

bool ACombatBattleSimulation::SelectEvacuationRoute(FCombatFighter& H,FCombatFighter& D)
{
    auto& E=Squads[H.Team].Evac;
    // The attacker position is frozen at the hit. No tracking through solid walls.
    const double Budget=FMath::Min(1840.,(RescueWindow-(Time-D.DownAt)-TreatmentTime-1.6)*DragSpeed);
    struct FSpot {int32 Slot; FVector Medic; double Cost;};
    TArray<FSpot> Choices;
    auto Occupied=[this,&H](FVector P)
    {
        for(const auto& U:Units)
        {
            if(U.Id==H.Id || !U.Active())continue;
            if(Gap(P,U.Foot)<124. || (U.Position.Valid() && Gap(P,U.Position.Hide)<133.))return true;
        }
        return false;
    };
    for(int32 I=0;I<RoutesRef().Cover.Num();++I)
    {
        const auto& C=RoutesRef().Cover[I];
        if(C.Surface.IsNone())continue;
        const FVector P=C.Foot;
        if(Time<D.RetryShelterAt && RoutesRef().Cover.IsValidIndex(D.FailedShelter) &&
           Gap(P,RoutesRef().Cover[D.FailedShelter].Foot)<120.)continue;
        const double Dist=Gap(D.Foot,P);
        if(Dist<95. || Dist+GripDistance>Budget || Occupied(P))continue;
        if(C.Normal.Dot((P-E.Threat).GetSafeNormal2D())<.08 || !RoutesRef().Sheltered(P,E.Threat) || RoutesRef().Road(P))continue;
        const FVector Tangent(-C.Normal.Y,C.Normal.X,0);
        if(!RoutesRef().Sheltered(P+Tangent*30.,E.Threat) || !RoutesRef().Sheltered(P-Tangent*30.,E.Threat))continue;
        // Leave room for the casualty's legs and for a kneeling teammate on the protected side.
        for(double Side:{1.,-1.})
        {
            const FVector Medic=RoutesRef().Ground(P+Tangent*(Side*GripDistance));
            const FVector Feet=RoutesRef().Ground(P-Tangent*(Side*125.));
            if(Occupied(Medic) || RoutesRef().Road(Medic) || RoutesRef().Road(Feet) ||
               !RoutesRef().Sheltered(Medic,E.Threat) || !RoutesRef().CanPass(P,Medic) || !RoutesRef().CanPass(P,Feet) ||
               FMath::Abs(P.Z-Medic.Z)>35.)continue;
            const double Turn=1.-(P-D.Foot).GetSafeNormal2D().Dot(Tangent*Side);
            const double Cost=Dist+Turn*86.+(RoutesRef().CanPass(H.Foot,P)?0.:430.);
            Choices.Add({I,Medic,Cost});
        }
    }
    Choices.Sort([](const FSpot& A,const FSpot& B){return A.Cost<B.Cost;});
    for(const auto& C:Choices)
    {
        const FVector P=RoutesRef().Cover[C.Slot].Foot;
        if(!AssignPath(H,P,true) || Gap(H.Path.Last(),P)>4.)continue;
        double Len=GripDistance;
        FVector Prev=H.Foot;
        for(FVector Next:H.Path){Len+=Gap(Prev,Next);Prev=Next;}
        if(Len>Budget || Len>Gap(P,D.Foot)*1.8+390.)continue;
        const FVector Toward=(RoutesRef().CanPass(D.Foot,P)?P:H.Path[0])-D.Foot;
        const FVector Pickup=RoutesRef().Ground(D.Foot+Toward.GetSafeNormal2D()*GripDistance);
        if(!RoutesRef().CanPass(D.Foot,Pickup))continue;
        H.Path.Reset();
        if(Gap(H.Foot,Pickup)>18. && (!AssignPath(H,Pickup,true) || Gap(H.Path.Last(),Pickup)>4.))continue;
        E.Slot=C.Slot;
        E.Pickup=Pickup;
        E.PatientSpot=P;
        E.MedicSpot=C.Medic;
        E.LastProgress=Time;
        SetAction(H,EA::Rescue);
        return true;
    }
    return false;
}

bool ACombatBattleSimulation::SafeForAid(const FCombatFighter& H,const FCombatFighter& D) const
{
    const auto& E=Squads[H.Team].Evac;
    if(E.Slot<0 || E.Dropped<0.f || E.Distance<85. || D.Active() || D.bDead ||
       Gap(H.Foot,E.MedicSpot)>8. || Gap(D.Foot,E.PatientSpot)>8. ||
       RoutesRef().Road(H.Foot) || RoutesRef().Road(D.Foot) ||
       !RoutesRef().Sheltered(H.Foot,E.Threat) || !RoutesRef().Sheltered(D.Foot,E.Threat) ||
       !RoutesRef().Sees(UpAt(H.Foot,86.),UpAt(D.Foot,38.)))return false;
    if(Time-H.LastIncoming<1.6f && H.Seen.bVisual && Time-H.Seen.Stamp<1.6f &&
       (!RoutesRef().Sheltered(H.Foot,H.Seen.Last) || !RoutesRef().Sheltered(D.Foot,H.Seen.Last)))return false;
    // The fixed-clock audit has no physics frames. In play also check the actual released body.
    if(!bFastForward)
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

bool ACombatBattleSimulation::Rescue(FCombatFighter& H)
{
    auto& Q=Squads[H.Team];
    if(Q.Casualty<0)return false;
    auto& D=Units[Q.Casualty];
    auto& E=Q.Evac;
    H.AimPoint=D.Foot;
    if(E.Slot==INDEX_NONE)
    {
        if(Gap(H.Foot,D.Foot)<=112. && RoutesRef().CanPass(H.Foot,D.Foot) &&
           RoutesRef().Sees(UpAt(H.Foot,89.),UpAt(D.Foot,42.)))
        {
            if(SelectEvacuationRoute(H,D))return true;
            CancelRescue(H.Team,TEXT("no_shelter"));
            D.RetryRescueAt=Time+3.f;
            return false;
        }
        H.AidTime=0;
        if(H.Action!=EA::Rescue || Time>=H.NextPlan || !H.HasRoute())
            if(!AssignPath(H,D.Foot,true))
            {
                CancelRescue(H.Team,TEXT("unreachable"));
                return false;
            }
        if(H.Moving())E.LastProgress=Time;
        SetAction(H,EA::Rescue);
        return true;
    }
    if(H.Action==EA::Rescue)
    {
        if(Gap(H.Foot,E.Pickup)>21.)
        {
            if(!H.HasRoute())CancelRescue(H.Team,TEXT("pickup_blocked"));
            return true;
        }
        if(!RoutesRef().CanPass(H.Foot,D.Foot) || Gap(H.Foot,D.Foot)>96. ||
           (!bFastForward && Gap(H.Foot,Figures[D.Id]->DragAnchor())>112.) ||
           !AssignPath(H,E.PatientSpot,true) || Gap(H.Path.Last(),E.PatientSpot)>4.)
        {
            CancelRescue(H.Team,TEXT("lost_grip"));
            return true;
        }
        H.Path.Add(E.MedicSpot);
        H.FinalGoal=E.MedicSpot;
        E.Trail={H.Foot};
        E.Started=E.LastProgress=Time;
        D.Lift=0;
        SetAction(H,EA::Drag);
        SetAction(D,EA::Dragged);
        Witnesses.Add({ECombatWitnessKind::Drag,Time,H.Id,D.Id,H.Foot,D.Foot});
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("drag %.2f %d %d %d %d %.2f %.2f %.2f %.2f %s"),
            Time,H.Id,D.Id,E.Slot,RoutesRef().Road(D.Foot),D.Foot.X*.01,D.Foot.Y*.01,E.PatientSpot.X*.01,E.PatientSpot.Y*.01,
            *RoutesRef().Cover[E.Slot].Surface.ToString());
    }
    if(E.Dropped<0)return true;
    if(Time-E.Dropped<.5f)return true;
    if(!SafeForAid(H,D))
    {
        H.AidTime=0;
        if(H.Action==EA::Aid || Time-E.Dropped>1.4f)CancelRescue(H.Team,TEXT("unsafe"));
        return true;
    }
    if(H.Action!=EA::Aid)
    {
        SetAction(H,EA::Aid);
        Witnesses.Add({ECombatWitnessKind::Aid,Time,H.Id,D.Id,H.Foot,D.Foot});
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("aid %.2f %d %d %d %.2f %d %d %d %d %.2f %.2f"),
            Time,H.Id,D.Id,E.Slot,E.Distance*.01,RoutesRef().Road(H.Foot),RoutesRef().Road(D.Foot),
            RoutesRef().Sheltered(H.Foot,E.Threat),RoutesRef().Sheltered(D.Foot,E.Threat),D.Foot.X*.01,D.Foot.Y*.01);
    }
    H.AidTime=Time-H.LastAction;
    if(H.AidTime+.001f>=TreatmentTime)
    {
        D.Health=46;D.Suppression=24;D.Organisation=55;D.Stamina=48;
        D.NextPlan=0;D.LastHelped=Time;D.bDressing=false;
        D.StopUntil=Time+1.05f;D.NextShot=Time+1.05f;
        D.Move=FVector::ZeroVector;
        D.Crouch=1.f;
        D.AimPoint=E.Threat;
        SetAction(D,EA::Recover);
        H.NextPlan=0;H.AidTime=0;++H.Rescues;
        SetAction(H,EA::Look);
        Q.Helper=Q.Casualty=INDEX_NONE;
        Q.Evac={};
        Witnesses.Add({ECombatWitnessKind::Revive,Time,H.Id,D.Id,H.Foot,D.Foot});
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("t=%.1f treatment %d revived %d"),Time,H.Id,D.Id);
    }
    return true;
}

void ACombatBattleSimulation::MoveEvacuation(FCombatFighter& H,float Dt)
{
    auto& Q=Squads[H.Team];
    auto& E=Q.Evac;
    H.Move=FVector::ZeroVector;
    if(Q.Helper!=H.Id || Q.Casualty<0 || E.Slot<0){SetAction(H,EA::Look);return;}
    auto& D=Units[Q.Casualty];
    D.Move=FVector::ZeroVector;
    if(E.Dropped>=0)return;
    D.Lift=FMath::Clamp((Time-E.Started)/.42f,0.f,1.f);
    if(D.Lift<1.f)return;
    if(E.Lowering>=0)
    {
        D.Lift=1.f-FMath::Clamp((Time-E.Lowering)/.45f,0.f,1.f);
        if(D.Lift>0.f)return;
        E.Dropped=Time;
        Witnesses.Add({ECombatWitnessKind::Drop,Time,H.Id,D.Id,H.Foot,D.Foot});
        SetAction(D,EA::Wounded);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("drop %.2f %d %d %d %.2f %.2f %.2f"),
            Time,H.Id,D.Id,E.Slot,E.Distance*.01,D.Foot.X*.01,D.Foot.Y*.01);
        return;
    }
    // Stop pulling when a limb snags or the physical body is lagging behind a corner.
    if(!bFastForward && Figures[D.Id]->IsRagdoll() &&
       (!Figures[D.Id]->IsHeld() || Gap(Figures[D.Id]->DragAnchor(),D.Foot)>80.))return;
    const double Step=Dt*DragSpeed*(.75+.0025*H.Stamina);
    if(H.HasRoute())
    {
        const FVector Toward=H.Path[H.Step]-H.Foot;
        const FVector Next=Toward.Size2D()<=Step ? H.Path[H.Step] :
            RoutesRef().Ground(H.Foot+Toward.GetSafeNormal2D()*Step);
        if(!RoutesRef().CanPass(H.Foot,Next))return;
        for(const auto& U:Units)
        {
            if(U.Id==H.Id || !U.Active() || Gap(Next,U.Foot)>=97.)continue;
            if(Gap(Next,U.Foot)<Gap(H.Foot,U.Foot) && RoutesRef().Sees(UpAt(Next,110.),UpAt(U.Foot,110.)))return;
        }
        H.Move=(Next-H.Foot)/Dt;
        H.Move.Z=0;
        H.Travel+=Gap(Next,H.Foot);
        H.Foot=Next;
        H.LastTransit=E.LastProgress=Time;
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
        if(!RoutesRef().CanPass(D.Foot,Next)){CancelRescue(H.Team,TEXT("blocked"));return;}
        const double Moved=Gap(D.Foot,Next);
        D.Move+=(Next-D.Foot)/Dt;
        D.Foot=Next;
        Advance-=Moved;
        E.Distance+=Moved;
        if(!Reached)break;
        E.Trail.RemoveAt(0,1,EAllowShrinking::No);
    }
    H.AimPoint=D.Foot;
    if(!H.HasRoute() && Gap(D.Foot,E.PatientSpot)<5.)E.Lowering=Time;
}
