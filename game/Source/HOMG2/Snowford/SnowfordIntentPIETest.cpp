#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "Tests/AutomationEditorCommon.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"

namespace
{
// Run deterministic fixtures against the playable map's collision, visibility,
// command handling and normal 120 Hz simulation. No mocked path or sight tests.
class FVerifySnowfordIntent final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    double Deadline=FPlatformTime::Seconds()+90.;
public:
    explicit FVerifySnowfordIntent(FAutomationTestBase& T):Test(T){}
    bool Update() override
    {
        if(FPlatformTime::Seconds()>Deadline){Test.AddError(TEXT("Intent PIE startup timeout"));return true;}
        UWorld* W=GEditor->PlayWorld;
        if(!W || !W->HasBegunPlay())return false;
        auto* PC=Cast<ASnowfordController>(W->GetFirstPlayerController());
        auto* B=PC?PC->GetBattle():nullptr;
        if(!B || B->EditForTest().Units.Num()!=FCombatRoster::Total)return false;
        using Order=ECombatOrder;
        using Action=ECombatAction;
        B->SetFastForward(true);
        const auto Reset=[&]()
        {
            B->ResetEncounter();
            for(auto& U:B->EditForTest().Units){U.bDead=true;U.Health=0;}
        };
        const auto Place=[&](int Id,FVector P,bool Still=false)
        {
            auto& F=B->EditForTest().Units[Id];
            F.Health=100;
            F.bDead=false;
            FVector Ground;
            Test.TestTrue(*FString::Printf(TEXT("Fixture %d has walkable ground %s"),Id,*P.ToString()),
                B->CheckGround(P,Ground)==ECombatPlacement::Clear);
            F.Foot=F.PreviousFoot=Ground;
            F.LastCover=F.Position={};
            if(Still)
            {
                // Grenade reactions run independently of the normal decision
                // tick. Keep this stationary fixture in place for both.
                F.Action=Action::Recover;
                F.Mind.NextEvade=F.StopUntil=200.f;
            }
        };
        const auto Step=[&](double Seconds)
        {
            for(int I=0;I<FMath::RoundToInt(Seconds*B->ClockHz) && !B->View().bFinished;++I)B->StepSimulation();
        };
        // A verge may have no physical cover. Both close and distant
        // contacts must still obey the same firing and transit rules.
        auto Safe=[&](const FCombatFighter& U)
        {
            if(U.Crossing.bRunning && (!U.Moving() || U.Exposing() || U.Throwing()))return false;
            if(B->SpectatorRoutes()->Road(U.Foot) && !U.Moving())return false;
            return !U.Firing() || (!U.Moving() && U.Position.Protects(*B->SpectatorRoutes(),U.Foot,U.BurstTarget.Last));
        };
        const auto Road=[](double X){return FVector(X,0.,16.);};
        const auto Verge=[&](double X){return B->SpectatorRoutes()->Ground(FVector(X,490.,0.));};
        const auto Command=[&](Order Kind,FVector Point)
        {
            Test.TestTrue(TEXT("Order accepted"),B->IssueOrder(0,{0},Kind,Point)==ECombatPlacement::Clear);
        };
        for(Order Kind:{Order::Auto,Order::Move,Order::Attack})
        {
            Reset();
            Place(0,Verge(-5700));
            Place(7,Verge(-5070),true);
            Place(8,Verge(-2720),true);
            Command(Kind,Road(-2750));
            Step(1.4);
            auto& F=B->EditForTest().Units[0];
            Test.TestTrue(TEXT("Immediate threat beats a distant area"),F.Target==7 && F.Pressure.Pinned(B->View().Time));
            Step(1.4);
            Test.TestTrue(TEXT("Close contact requires a shelter before returning fire"),
                Safe(F) && (F.Shots==0 || F.Position.Valid()) && !F.Exposing());
            Test.AddInfo(FString::Printf(TEXT("Close %d travel=%.2fm shots=%d"),int32(Kind),F.Travel*.01,F.Shots));
            if(Kind==Order::Move)
            {
                const auto Anchor=F.Order.Anchor;
                Place(7,FVector(-296,-1800,41.),true);
                B->EditForTest().Units[8].bDead=true;
                Step(1.);
                Test.TestTrue(TEXT("A brief break in sight preserves a protected destination"),
                    F.Order.Anchor==Anchor && Safe(F) && F.Position.Valid());
                // The chosen street anchor may require two separate screens.
                // Enforce both the original guard test and continuous transit.
                bool KeptMoving=true;
                for(int I=0;I<42*B->ClockHz && !F.Order.bArrived;++I)
                {
                    B->StepSimulation();
                    if(B->SpectatorRoutes()->Road(F.Foot))
                        KeptMoving&=F.Moving() && !F.Firing() && F.Crossing.bRunning;
                }
                Step(.8);
                Test.TestTrue(TEXT("The ordered soldier never stops or fires in the street"),KeptMoving);
                Test.AddInfo(FString::Printf(TEXT("Resumed move %.2fm from slot"),FVector::Dist2D(F.Foot,F.Order.Slot)*.01));
                Test.TestTrue(TEXT("Resume and guard when safe"),F.Order.Anchor==Anchor && F.Order.bArrived &&
                    FVector::Dist2D(F.Foot,F.Order.Slot)<90. && !F.Moving());
            }
        }

        // Interrupt an actual ongoing march, not just the start of an order.
        Reset();
        Place(0,Verge(-5600));
        Place(7,FVector(-296,-1800,41.),true);
        // A successful close burst can kill the first man immediately. Keep
        // another enemy in the hall so elimination does not clear the order.
        Place(8,FVector(-830,-1800,41.),true);
        Command(Order::Move,Road(-2780));
        Step(2.);
        Test.TestTrue(TEXT("Movement underway before contact"),B->EditForTest().Units[0].Moving() && B->EditForTest().Units[0].Travel>100.);
        const FVector ContactPoint=B->EditForTest().Units[0].Foot;
        const auto MoveAnchor=B->EditForTest().Units[0].Order.Anchor;
        Place(7,Verge(ContactPoint.X+650.),true);
        Step(2.2);
        Test.AddInfo(FString::Printf(TEXT("Danger interrupted move travel=%.2fm shots=%d"),
            FVector::Dist2D(B->EditForTest().Units[0].Foot,ContactPoint)*.01,B->EditForTest().Units[0].Shots));
        const auto& MovingUnit=B->View().Units[0];
        Test.TestTrue(TEXT("A close sighting cannot turn the current route into a firing position"),
            MovingUnit.Order.Anchor==MoveAnchor && Safe(MovingUnit) &&
            (MovingUnit.AtCover() || MovingUnit.Crossing.Busy() || MovingUnit.Exposing() ||
             MovingUnit.Action==Action::Retract));

        Reset();
        Place(0,Verge(-5700));
        Place(7,Verge(-3700),true);
        Place(8,Verge(-7750),true);
        Command(Order::Move,Road(-2750));
        // Hold the first orientation until both tracks have been sampled.
        // Otherwise the soldier may already turn to run toward a nearby car.
        auto& Observer=B->EditForTest().Units[0];
        Observer.Action=Action::Recover;
        Observer.StopUntil=1.46f;
        Observer.AimPoint=Observer.Foot+FVector(1000,0,0);
        Step(1.4);
        Test.TestTrue(TEXT("A quiet rear opponent outside the field of view is unobserved"),
            Observer.Mind.Tracks[1].LastVisual<0 && Observer.Pressure.CrossfireUntil<B->View().Time);
        // Look behind, then return to the front. Both observations must be
        // remembered even though the two men cannot be seen at once.
        Observer.Body.Yaw=180.f;
        Observer.Mind.NextSense=0;
        Step(.08);
        Observer.Body.Yaw=0.f;
        Observer.Mind.NextSense=0;
        Step(.55);
        Test.TestTrue(TEXT("Two separated bearings are recognised"),B->EditForTest().Units[0].Pressure.CrossfireUntil>B->View().Time);
        Command(Order::Attack,Road(-2500));
        Step(1.2);
        Command(Order::Move,Road(-2550));
        Step(1.2);
        Test.TestTrue(TEXT("Reissuing orders under crossfire keeps the protected destination"),
            Observer.Order.Kind==Order::Move && Safe(Observer) &&
            (Observer.Position.Valid() || Observer.Crossing.Busy()) && (!Observer.Moving() ||
             Observer.Crossing.bRunning || Observer.Action==Action::Retract || Observer.Action==Action::Peek));

        Reset();
        Place(0,Verge(-5700));
        Place(7,Verge(-3810),true);
        Place(8,Verge(-2480),true);
        Command(Order::Attack,Road(-2170));
        Step(1.2);
        Test.TestTrue(TEXT("Visible threats inside the ordered area take priority"),B->EditForTest().Units[0].Target==8);
        const FVector Original=B->EditForTest().Units[0].Order.Anchor;
        Place(8,Verge(-992),true);
        Step(2.);
        Test.TestTrue(TEXT("A moving enemy cannot drag the area"),B->EditForTest().Units[0].Order.Anchor==Original);

        // The opponent starts on the order itself and may be fired at only
        // through a real sightline. Keep a second opponent out of sight so the
        // round continues through the subsequent occupation.
        Reset();
        Place(0,Verge(-5700));
        Place(7,Verge(-4880),true);
        Place(8,FVector(-296,-1800,41.),true);
        Command(Order::Attack,Road(-4880));
        Step(2.);
        Test.TestTrue(TEXT("Known opposition starts an area clearance"),B->EditForTest().Units[0].Order.bClearing);
        for(int I=0;I<120*B->ClockHz;++I)
        {
            const auto& U=B->View().Units[0];
            if(!B->View().Units[7].Active() && U.Order.bArrived && U.Action==Action::Hold)break;
            B->StepSimulation();
        }
        const auto& Attacker=B->EditForTest().Units[0];
        Test.TestTrue(TEXT("The defender held the point until incapacitated"),
            B->View().Units[7].Travel<1.);
        Test.AddInfo(FString::Printf(TEXT("Clear area shots=%d defenderHP=%.1f arrived=%d remaining=%.2fm"),
            Attacker.Shots,B->EditForTest().Units[7].Health,Attacker.Order.bArrived,FVector::Dist2D(Attacker.Foot,Attacker.Order.Anchor)*.01));
        Test.TestTrue(TEXT("Clear the defended point, occupy it and stop"),!B->EditForTest().Units[7].Active() &&
            Attacker.Shots>0 && Attacker.Order.bArrived && !Attacker.Order.bClearing &&
            Attacker.Action==Action::Hold && !Attacker.Moving());

        for(int Zone:{0,1})
        {
            Reset();
            Place(0,Verge(-2700));
            Place(7,Zone==0?B->EditForTest().Units[13].Foot:FVector(-296,-1800,41.),true);
            Command(Order::Attack,B->View().Zones[Zone].Center);
            const auto Slot=B->EditForTest().Units[0].Order.Slot;
            Test.TestTrue(TEXT("Attack assigned a position inside the objective"),
                B->EditForTest().Units[0].Order.Objective==Zone && B->IsInside(Zone,Slot));
            for(int I=0;I<80*B->ClockHz;++I)
            {
                const auto& U=B->View().Units[0];
                if(B->IsInside(Zone,U.Foot) && U.AtCover() && !U.Moving())break;
                B->StepSimulation();
            }
            const auto& F=B->EditForTest().Units[0];
            Test.AddInfo(FString::Printf(TEXT("Area %d inside=%d position=%s action=%s"),
                Zone,B->IsInside(Zone,F.Foot),*F.Foot.ToString(),F.Label()));
            Test.TestTrue(TEXT("Area order secures a landmark without deciding the match"),
                B->IsInside(Zone,F.Foot) && !B->View().bFinished && !F.Moving());
        }
        Reset();
        Place(0,FVector(-296,-1800,41.),true);
        Place(7,Verge(-7000.),true);
        Step(185.);
        Test.TestTrue(TEXT("Both sides active beyond three minutes, no control victory"),
            !B->View().bFinished && B->View().Time>180.f && B->View().Winner==INDEX_NONE);
        B->EditForTest().Units[7].Health=0;
        B->EditForTest().Units[7].DownAt=B->View().Time;
        Step(.1);
        Test.TestTrue(TEXT("Last opponent down ends the match immediately"),B->View().bFinished && B->View().Winner==0);
        Reset();
        Place(7,Verge(-7300.),true);
        Step(.1);
        Test.TestTrue(TEXT("Symmetric red elimination victory"),B->View().bFinished && B->View().Winner==1);
        Reset();
        Step(.1);
        Test.TestTrue(TEXT("Mutual elimination is a draw"),B->View().bFinished && B->View().Winner==INDEX_NONE);
        // Both men can see along the facade. The wall behind them does
        // not shield them from each other and the lane is too short for smoke.
        Reset();
        Place(1,FVector(1842.,-1029.,1.));
        Place(9,FVector(1638.,-1029.,1.));
        auto& Blue=B->EditForTest().Units[1];
        auto& Red=B->EditForTest().Units[9];
        Blue.Body.Yaw=180.f;
        Red.Body.Yaw=0.f;
        bool Protected=true;
        for(int I=0;I<20*B->ClockHz && !B->View().bFinished;++I)
        {
            B->StepSimulation();
            for(const auto* U:{&Blue,&Red})
                if(U->Active() && U->Firing())Protected&=Safe(*U);
        }
        Test.AddInfo(FString::Printf(TEXT("Facade contact travel=%.2f/%.2fm shots=%d/%d"),
            Blue.Travel*.01,Red.Travel*.01,Blue.Shots,Red.Shots));
        Test.TestTrue(TEXT("Flanked soldiers break the standoff without firing along an uncovered wall"),
            Protected && Blue.Travel+Red.Travel>150. && Blue.Shots+Red.Shots>0);
        // A fence and a narrow tree have different normals. Neither unit
        // should count its old cover as shielding it along a new bearing.
        Reset();
        Place(14,FVector(-6686.,2624.,0.));
        Place(9,FVector(-6960.,2468.,0.));
        auto& Heavy=B->EditForTest().Units[14];
        auto& Rifle=B->EditForTest().Units[9];
        const auto& Map=*B->SpectatorRoutes();
        auto Occupy=[&](FCombatFighter& U,const FCombatFighter& Other,float Health,int Ammo)
        {
            const auto I=Map.Cover.IndexOfByPredicate([&](const auto& Post)
            {return FVector::Dist2D(U.Foot,Post.Foot)<3. && !Post.Surface.IsNone();});
            Test.TestTrue(TEXT("Fixture has a matching cover slot"),I>=0);
            if(I<0)return;
            const auto& Post=Map.Cover[I];
            U.Foot=U.PreviousFoot=Post.Foot;
            U.Position=U.LastCover={I,U.Foot,U.Foot,{U.Foot-Post.Normal*6000.},true};
            U.Body.Yaw=float((Other.Foot-U.Foot).Rotation().Yaw);
            U.Health=Health; U.Ammo=Ammo; U.SpareMagazines=0; U.Crouch=1.f;
            U.LastTransit=0.f;
            U.Action=Action::Hide;
        };
        Occupy(Heavy,Rifle,55.f,26);
        Occupy(Rifle,Heavy,12.7f,7);
        Step(1.5);
        Test.TestTrue(TEXT("Both observers identify the close flank"),Heavy.Target==9 && Rifle.Target==14);
        Test.TestTrue(TEXT("The existing covers are flanked"),
            Heavy.Mind.bVisible && Rifle.Mind.bVisible &&
            !Map.Sheltered(Heavy.Foot,Rifle.Foot) && !Map.Sheltered(Rifle.Foot,Heavy.Foot));
        auto CheckResponse=[&](FCombatFighter& A,FCombatFighter& C,int Seconds)
        {
            bool AllProtected=true;
            for(int I=0;I<Seconds*B->ClockHz && !B->View().bFinished;++I)
            {
                B->StepSimulation();
                for(const auto* U:{&A,&C})
                    if(U->Active() && U->Firing())AllProtected&=Safe(*U);
            }
            Test.TestTrue(TEXT("All close contact bursts use directional cover"),AllProtected);
        };
        CheckResponse(Heavy,Rifle,28);
        Test.AddInfo(FString::Printf(TEXT("Tree contact travel=%.2f/%.2fm shots=%d/%d at %s and %s"),
            Heavy.Travel*.01,Rifle.Travel*.01,Heavy.Shots,Rifle.Shots,*Heavy.Foot.ToString(),*Rifle.Foot.ToString()));
        Test.TestTrue(TEXT("A close flank at a narrow obstacle produces a covered response"),
            Heavy.Travel+Rifle.Travel>90. || Heavy.Shots+Rifle.Shots>0);
        Reset();
        Place(1,FVector(4731.,-735.,1.));
        Place(9,FVector(4510.,-738.,1.));
        auto& Left=B->EditForTest().Units[1];
        auto& Right=B->EditForTest().Units[9];
        Occupy(Left,Right,42.f,16);
        Occupy(Right,Left,61.f,7);
        CheckResponse(Left,Right,25);
        Test.AddInfo(FString::Printf(TEXT("Fence contact travel=%.2f/%.2fm shots=%d/%d"),
            Left.Travel*.01,Right.Travel*.01,Left.Shots,Right.Shots));
        Test.TestTrue(TEXT("Two soldiers along the same fence disengage or find protected fire"),
            Left.Travel+Right.Travel>90. || Left.Shots+Right.Shots>0);
        B->SetFastForward(false);
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnowfordIntentTest,"HOMG2.Snowford.IntentPIE",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSnowfordIntentTest::RunTest(const FString&)
{
    if(!GEditor || GEditor->PlayWorld)return false;
    if(!GEditor->GetEditorWorldContext().World()->GetMapName().EndsWith(TEXT("L_Snowford")))
    {
        ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Snowford/L_Snowford")));
    }
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(FVerifySnowfordIntent(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
