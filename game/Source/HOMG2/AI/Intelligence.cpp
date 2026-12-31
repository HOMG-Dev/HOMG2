#include "AI/Intelligence.h"
#include "Combat/CombatBattle.h"

namespace CombatIntel
{
bool Facing(const FCombatFighter& Observer,FVector At,float FullView,float CloseCm)
{
    const FVector Delta=At-Observer.Foot;
    return Delta.SizeSquared2D()<FMath::Square(CloseCm) ||
        Observer.Body.Forward().Dot(Delta.GetSafeNormal2D())>=FMath::Cos(FMath::DegreesToRadians(FullView*.5f));
}

void Report(FCombatWorldState& State,int32 Squad,const FCombatContact& Contact,float LastFire)
{
    if(!State.Units.IsValidIndex(Contact.Enemy) || !State.Squads.IsValidIndex(Squad))return;
    const int32 Team=State.Squads[Squad].Team;
    if(State.Units[Contact.Enemy].Team==Team)return;
    // Snapshot the time AND the location. Updating an in-flight report to a
    // newer position would bypass the simulated transmission time.
    for(const auto& Q:State.Squads)
    {
        if(Q.Team!=Team || (Q.Id!=Squad && !Contact.bVisual))continue;
        const auto& Known=Q.Contacts[State.Units[Contact.Enemy].Number];
        if(Known.Stamp>=Contact.Stamp || (!Contact.bVisual && Known.bVisual && State.Time-Known.Stamp<5.f))continue;
        if(State.Inbox.ContainsByPredicate([&](const auto& Msg){return Msg.Destination==Q.Id &&
               Msg.Report.Enemy==Contact.Enemy && Msg.Report.bVisual==Contact.bVisual &&
               Contact.Stamp-Msg.Report.Stamp<.26f;}))continue;
        const float Delay=State.Squads[Squad].Delay(State.Rules.Decisions)+(Q.Id==Squad?0.f:State.Rules.Decisions.ReportRelay);
        State.Inbox.Add({Contact,State.Time+Delay,LastFire,Q.Id});
    }
}

void Deliver(FCombatWorldState& State)
{
    int32 Write=0;
    for(int32 Index=0;Index<State.Inbox.Num();++Index)
    {
        const auto Msg=State.Inbox[Index];
        if(Msg.Due>State.Time){State.Inbox[Write++]=Msg;continue;}
        auto& Q=State.Squads[Msg.Destination];
        const auto& C=Msg.Report;
        if(Msg.Vehicle>=0)
        {
            if(Q.VehicleContacts.IsValidIndex(Msg.Vehicle) && C.Stamp>Q.VehicleContacts[Msg.Vehicle].Stamp)
                Q.VehicleContacts[Msg.Vehicle]=C;
            continue;
        }
        const int Number=State.Units[C.Enemy].Number;
        auto& Current=Q.Contacts[Number];
        if(C.bVisual && Msg.FiringAt>Q.ObservedFire[Number].Stamp)
            Q.ObservedFire[Number]={C.Last,Msg.FiringAt,C.Enemy,true};
        if(!C.bVisual && Current.bVisual && State.Time-Current.Stamp<5.f)continue;
        if(Current.Stamp>=C.Stamp && (Current.bVisual || !C.bVisual))continue;
        Current=C;
        if(State.Time-Q.Radio.Stamp>2.f)Q.ContactSince=State.Time;
        if(C.Stamp>Q.Radio.Stamp)Q.Radio=C;
    }
    State.Inbox.SetNum(Write,EAllowShrinking::No);
}

void Hear(FCombatWorldState& State,FCombatFighter& F,int32 Source,FVector Origin,bool bIncoming)
{
    if(!State.Units.IsValidIndex(Source) || State.Units[Source].Team==F.Team)return;
    auto& M=F.Mind;
    const int Number=State.Units[Source].Number;
    if(!M.Tracks.IsValidIndex(Number))return;
    auto& T=M.Tracks[Number];
    if(State.Time-T.LastVisual<2.4f || State.Time-T.Report.Stamp<.58f ||
        (T.Report.bVisual && State.Time-T.Report.Stamp<4.f))return;
    const double Range=FVector::Dist2D(F.Foot,Origin);
    const double Error=FMath::Clamp(Range*(bIncoming?.21:.15),85.,1750.);
    FRandomStream Estimate(uint32(F.Id+71)*2017u+uint32(Source)*401u+uint32(State.Time*1.7));
    const FVector Guess=Origin+FRotator(0.,Estimate.FRandRange(0.f,360.f),0.).Vector()*Error;
    T.ReadyAt=State.Time+M.Reaction*(bIncoming?.5f:1.f);
    T.Source=bIncoming?EIntelSource::Incoming:EIntelSource::Hearing;
    T.Report={Guess,State.Time,Source,false};
    Report(State,F.Squad,T.Report);
}
}

void ACombatBattleSimulation::Sense()
{
    if(State.Time<.7f)return;
    CombatIntel::Deliver(State);
    State.Sounds.RemoveAll([&](const auto& Sound){return State.Time-Sound.Time>.62f;});
    const float Now=State.Time;
    const auto& Spec=State.Rules.Decisions;
    for(auto& F:State.Units)
    {
        auto& M=F.Mind;
        if(!F.Active() || Now<M.NextSense)continue;
        const auto& Q=State.Squads[F.Squad];
        auto& P=F.Pressure;
        if(!P.Pinned(Now))P.PinOrigin=F.Foot;
        const float PreviousVisual=P.LastVisual;
        const bool Alert=Now-F.LastThreat<Spec.MemorySeconds || Now-F.LastIncoming<2.f || F.Exposing();
        const float Period=1.f/(Alert?Spec.PerceptionHz:Spec.IdlePerceptionHz);
        M.NextSense=FMath::Max(Now-1.f/30.f,M.NextSense)+Period;
        const FVector Eye=F.Eye();
        int Rays=Spec.ScanBudget;
        const float Range=Spec.SightCm*M.SightScale*(1.f-F.Suppression*.0035f);
        auto Observe=[&](const FCombatFighter& E)
        {
            if(!E.Active() || E.Team==F.Team)return;
            auto& T=M.Tracks[E.Number];
            if(T.LastChecked==Now)return;
            const double D=FVector::Dist2D(F.Foot,E.Foot);
            const bool Loud=Now-E.LastShot<.58f;
            const double Reach=Range*(1.-.25*E.Body.Prone);
            bool Visible=false;
            if(D<=Reach && CombatIntel::Facing(F,E.Foot,Spec.FullViewDegrees,Spec.CloseAwarenessCm) && Rays>0)
            {
                --Rays;
                Visible=VisibleLine(Eye,E.Eye());
                if(!Visible && Rays>0 && D<5200.)
                {
                    --Rays;
                    Visible=VisibleLine(Eye,E.Eye()-FVector(0,0,18));
                }
            }
            T.LastChecked=Now;
            if(!Visible)
            {
                if(D<1100. && FMath::Abs(E.Foot.Z-F.Foot.Z)<185. && (E.Moving() || Now-E.LastShot<1.55f))
                    CombatIntel::Hear(State,F,E.Id,E.Foot,false);
                return;
            }
            if(Now-T.LastVisual>1.1f)T.ReadyAt=Now+M.Reaction*(D<Spec.CloseAwarenessCm?.5f:1.f);
            const bool Transmit=Now-T.LastVisual>.6f || Now-Q.Contacts[E.Number].Stamp>.34f ||
                (Loud && E.LastShot>T.LastFiring);
            T.Source=EIntelSource::Visual;
            T.Report={E.Foot,Now,E.Id,true}; T.LastVisual=Now;
            if(Loud)T.LastFiring=E.LastShot;
            if(Transmit)CombatIntel::Report(State,F.Squad,T.Report,Loud?E.LastShot:-1000.f);
            P.LastVisual=Now;
            if(D<=FCombatPressure::CloseRange)P.CloseUntil=Now+2.1f;
            if(D<=5000.)P.LastBearing[E.Number]=Now;
        };
        if(State.Units.IsValidIndex(F.Target))Observe(State.Units[F.Target]);
        // A rotating cursor prevents a full set of nearby targets from starving
        // the rear of the roster. Only valid in-cone candidates consume traces.
        for(int I=0;I<State.Units.Num() && Rays>0;++I)
        {
            const int Index=M.Cursor;
            M.Cursor=(M.Cursor+1)%State.Units.Num();
            Observe(State.Units[Index]);
        }
        for(const auto& V:State.Vehicles)
        {
            if(!V.Active() || V.Spec.Team==F.Team || Rays<=0 || FVector::Dist2D(V.Foot,F.Foot)>Range ||
                !CombatIntel::Facing(F,V.Foot,Spec.FullViewDegrees,Spec.CloseAwarenessCm) || Now-Q.VehicleContacts[V.Id].Stamp<.5f)continue;
            --Rays;
            if(!VisibleLine(Eye,V.Centre()+FVector(0,0,35)))continue;
            for(const auto& Allied:State.Squads)
            {
                if(Allied.Team!=F.Team || State.Inbox.ContainsByPredicate([&](const auto& Msg){
                    return Msg.Destination==Allied.Id && Msg.Vehicle==V.Id && Now-Msg.Report.Stamp<.45f;}))continue;
                const float Delay=Q.Delay(Spec)+(Allied.Id==F.Squad?0.f:Spec.ReportRelay);
                State.Inbox.Add({{V.Foot,Now,INDEX_NONE,true},Now+Delay,-1000.f,Allied.Id,V.Id});
            }
        }
        for(const auto& Sound:State.Sounds)
            if(Sound.Time>Now-.3f && FVector::DistSquared(F.Foot,Sound.Location)<FMath::Square(Sound.Range))
                CombatIntel::Hear(State,F,Sound.Source,Sound.Location,false);
        if(P.LastVisual==Now && Now-PreviousVisual>3.f && !F.Position.bReady)
            P.PauseUntil=Now+(F.Order.Kind==ECombatOrder::Move?2.f:1.15f)*M.Patience;
        F.Order.bClearing=false;
        int32 Best=INDEX_NONE;
        double BestScore=-1.e8;
        bool Personal=false;
        for(int I=0;I<M.Tracks.Num();++I)
        {
            auto& T=M.Tracks[I];
            const auto& C=Q.Contacts[I];
            if(C.Stamp>T.Report.Stamp && Now-T.LastVisual>.26f && (C.bVisual || !T.Report.bVisual || Now-T.Report.Stamp>4.f))
            {
                if(T.Report.Enemy<0 || Now-T.Report.Stamp>Spec.MemorySeconds)T.ReadyAt=Now+M.Reaction*.48f;
                T.Report=C;
                T.Source=EIntelSource::Radio;
                T.LastFiring=FMath::Max(T.LastFiring,Q.ObservedFire[I].Stamp);
            }
            const auto& R=T.Report;
            if(R.Enemy<0 || Now<T.ReadyAt || Now-R.Stamp>=Spec.MemorySeconds)continue;
            const bool Visible=T.Source==EIntelSource::Visual && Now-T.LastVisual<.24f && T.LastVisual==T.LastChecked;
            const bool Area=InAttackArea(F.Order,R.Last);
            if(Area && Now-R.Stamp<3.f)F.Order.bClearing=true;
            if(Now-P.LastBearing[I]<1.6f)for(int J=0;J<I;++J)
            {
                if(Now-P.LastBearing[J]>1.6f)continue;
                if((R.Last-F.Foot).GetSafeNormal2D().Dot((M.Tracks[J].Report.Last-F.Foot).GetSafeNormal2D())<-.12)
                    P.CrossfireUntil=Now+2.2f;
            }
            const double D=FVector::Dist2D(F.Foot,R.Last);
            const double Score=3.5*T.Confidence(Now,Spec.MemorySeconds)+(Visible?5.:R.bVisual?.85:0.)+
                (Visible && D<FCombatPressure::CloseRange?12.:0.)+(Area?1.45:0.)+
                (F.Target==R.Enemy?.78:0.)+(Now-T.LastFiring<1.f?1.2:0.)+
                (F.Assignment.Focus.Enemy==R.Enemy?.64:0.)+(Now-F.LastIncoming<1.5f && F.LastIncomingFrom==R.Enemy?1.3:0.)-
                FMath::Min(3.5,D/5400.)-FMath::Min(1.3,FMath::Abs(D-F.Kit.Weapon.IdealRangeCm)*.00055);
            if(Score>BestScore){BestScore=Score; Best=I; Personal=Visible;}
        }
        const int32 Previous=F.Target;
        M.bVisible=Personal;
        F.Target=INDEX_NONE;
        F.bCQBSearch=false;
        if(Best>=0)
        {
            const auto& Track=M.Tracks[Best];
            F.Seen=Track.Report;
            F.LastThreat=F.Seen.Stamp;
            F.bCQBSearch=!Personal && !F.Seen.bVisual && Now-F.Seen.Stamp<Spec.SearchSeconds &&
                FVector::Dist2D(F.Foot,F.Seen.Last)<1280. && FMath::Abs(F.Foot.Z-F.Seen.Last.Z)<185.;
            if(Personal || F.bCQBSearch)F.Target=F.Seen.Enemy;
            if(F.bCQBSearch)
            {
                if(F.CloseContact.Enemy!=F.Target || FVector::Dist2D(F.CloseContact.Last,F.Seen.Last)>380.)
                    F.CQBGoalTarget=INDEX_NONE;
                F.CloseContact=F.Seen; F.CQBUntil=F.Seen.Stamp+Spec.SearchSeconds;
                if(bTrace && Previous!=F.Target)UE_LOG(LogCombat,Display,TEXT("t=%.1f heard %d->%d %.1f m visual=0 hall=1"),
                    Now,F.Id,F.Target,FVector::Dist2D(F.Foot,F.Seen.Last)*.01);
            }
            if(Personal && Previous!=F.Target)
            {
                M.NextThink=Now;
                if(bTrace)UE_LOG(LogCombat,Display,TEXT("t=%.1f contact %d->%d %.1f m visual=1"),Now,F.Id,F.Target,FVector::Dist2D(F.Foot,F.Seen.Last)*.01);
            }
        }
        P.bLocalDanger=P.Pinned(Now) || Now-F.LastIncoming<2.5f || F.bCQBSearch ||
            Now-P.LastVisual<(F.Order.Kind==ECombatOrder::Move?4.5f:3.f);
        if(!P.bLocalDanger && F.Seen.bVisual && Now-F.Seen.Stamp<2.5f && FVector::Dist2D(F.Foot,F.Seen.Last)<7800.)
        {
            const FVector Ahead=F.HasRoute()?F.Foot+(F.Path[F.Step]-F.Foot).GetClampedToMaxSize(350.):F.Foot;
            const bool Exposed=VisibleLine(Ahead+FVector(0,0,132),F.Seen.Last+FVector(0,0,145));
            // Clearing the old path on contact must not clear knowledge of
            // the exposed corner. A different, screened route remains usable.
            if(Exposed && F.HasRoute() && FVector::DistSquared2D(Ahead,F.Foot)>FMath::Square(70.))
            {
                P.ExposedStep=Ahead;
                P.ExposedUntil=Now+Spec.CoverCommit;
            }
            P.bLocalDanger=Exposed || P.RemembersExposure(F.Foot,Ahead,Now);
        }
        F.bSheltered=Now-F.Seen.Stamp<Spec.MemorySeconds && RoutesRef().Sheltered(F.Foot,F.Seen.Last);
    }
}
