#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "Tests/AutomationEditorCommon.h"
#include "InputKeyEventArgs.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"
#include "Camera/CameraActor.h"
namespace
{
class FVerifySnowfordDirector final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    double Deadline=FPlatformTime::Seconds()+20.;
    double PhaseStarted=0.;
    double PhaseWorldStarted=0.;
    int32 Step=0;
    bool bRecordedInitialTakeover=false;
    bool bSawInitialMacro=false;
    FVector BeforeLocation=FVector::ZeroVector;
    FRotator BeforeRotation=FRotator::ZeroRotator;
    TWeakObjectPtr<AActor> SharedCamera;

    void Key(ASnowfordController& PC,FKey Button,EInputEvent Event,float Amount=1.f)
    {
        FInputKeyEventArgs P;
        P.Key=Button;
        P.Event=Event;
        P.AmountDepressed=Amount;
        P.InputDevice=INPUTDEVICEID_NONE;
        P.ControllerId=0;
        P.NumSamples=1;
        P.DeltaTime=1.f/60.f;
        PC.InputKey(P);
    }

public:
    explicit FVerifySnowfordDirector(FAutomationTestBase& InTest):Test(InTest){}

    bool Update() override
    {
        const double Now=FPlatformTime::Seconds();
        if(Now>Deadline)
        {
            Test.AddError(FString::Printf(TEXT("Director PIE timeout in step %d"),Step));
            return true;
        }

        UWorld* World=GEditor?GEditor->PlayWorld:nullptr;
        if(!World || !World->HasBegunPlay())return false;
        auto* PC=Cast<ASnowfordController>(World->GetFirstPlayerController());
        auto* Battle=PC?PC->GetBattle():nullptr;
        AActor* Camera=PC?PC->GetViewTarget():nullptr;
        if(!PC || !Battle || !Camera)return false;

        switch(Step)
        {
        case 0:
            if(Battle->IsDeploying())Battle->StartEncounter();
            Key(*PC,EKeys::RightMouseButton,IE_Pressed);
            Key(*PC,EKeys::RightMouseButton,IE_Released,0.f);
            Test.TestFalse(TEXT("Recent manual input keeps the director idle"),PC->IsAutoDirectorActive());
            PhaseStarted=Now;
            PhaseWorldStarted=World->GetTimeSeconds();
            ++Step;
            break;

        case 1:
            if(!PC->IsAutoDirectorActive())return false;
            if(!bRecordedInitialTakeover)
            {
                bRecordedInitialTakeover=true;
                Test.TestTrue(TEXT("Director takes over after three idle seconds"),
                    World->GetTimeSeconds()-PhaseWorldStarted>=2.95);
            }
            bSawInitialMacro|=PC->IsAutoDirectorShowingGlobal();
            if(!bSawInitialMacro || Now-PhaseStarted<3.2)return false;
            Test.TestTrue(TEXT("Director introduces the battle with a macro composition"),bSawInitialMacro);
            Key(*PC,EKeys::MouseX,IE_Axis,12.f);
            PC->FlushPressedKeys();
            Test.TestTrue(TEXT("Cursor movement and focus cleanup do not reclaim the camera"),
                PC->IsAutoDirectorActive());
            if(FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorDebug")))
            {
                FBattleDirectorDebug View;
                Test.TestTrue(TEXT("Debug display available without trace"),PC->GetDirectorDebug(View));
                Test.TestFalse(TEXT("Director has a live story heading"),View.Story.IsEmpty());
                const int32 FirstPage=View.Page;
                const float Stamp=View.BattleTime;
                Key(*PC,EKeys::Insert,IE_Pressed);
                for(int32 Page=0;Page<FBattleDirectorDebug::PageCount;++Page)
                {
                    Key(*PC,EKeys::PageDown,IE_Pressed);
                    PC->GetDirectorDebug(View);
                    Test.TestEqual(TEXT("Navigation wraps through every page"),View.Page,
                        (FirstPage+Page+1)%FBattleDirectorDebug::PageCount);
                    Test.TestTrue(TEXT("Frozen details belong to one frame"),
                        View.bFrozen && View.BattleTime==Stamp && !View.Details.Lines.IsEmpty());
                }
                PC->SetDirectorScrollRange(5);
                Key(*PC,EKeys::Right,IE_Pressed);
                Key(*PC,EKeys::Down,IE_Pressed);
                PC->GetDirectorDebug(View);
                Test.TestEqual(TEXT("Scroll does not move the camera"),View.Scroll,3);
                Test.TestTrue(TEXT("Frozen panel can move off the subject"),View.bRight);
                Key(*PC,EKeys::Left,IE_Pressed);
                Key(*PC,EKeys::PageUp,IE_Pressed);
                Key(*PC,EKeys::End,IE_Pressed);
                PC->GetDirectorDebug(View);
                Test.TestTrue(TEXT("Compact mode retains the frozen heading"),View.bCompact && View.bFrozen && !View.Story.IsEmpty());
                Key(*PC,EKeys::End,IE_Pressed);
                Key(*PC,EKeys::Insert,IE_Pressed);
                PC->GetDirectorDebug(View);
                Test.TestTrue(TEXT("Unfreeze returns to live details without handoff"),
                    !View.bFrozen && View.Scroll==0 && PC->IsAutoDirectorActive());
                Key(*PC,EKeys::Insert,IE_Pressed);
            }
            BeforeLocation=Camera->GetActorLocation();
            BeforeRotation=Camera->GetActorRotation();
            SharedCamera=Camera;
            // Reclaim the rig without moving the mouse. A subsequent player
            // tick must also preserve the pose; InputKey alone cannot test that.
            Key(*PC,EKeys::RightMouseButton,IE_Pressed);
            Test.TestFalse(TEXT("Manual camera input immediately returns control"),PC->IsAutoDirectorActive());
            {
                FBattleDirectorDebug View;
                if(PC->GetDirectorDebug(View))
                    Test.TestTrue(TEXT("Manual handoff clears the frozen story"),!View.bFrozen && View.Story.IsEmpty());
            }
            Test.TestTrue(TEXT("Taking control preserves the current camera position"),
                Camera->GetActorLocation().Equals(BeforeLocation,.01));
            Test.TestTrue(TEXT("Taking control preserves the current camera rotation"),
                Camera->GetActorRotation().Equals(BeforeRotation,.01f));
            PhaseStarted=Now;
            ++Step;
            break;

        case 2:
            if(Now-PhaseStarted<.18)return false;
            Test.TestFalse(TEXT("Director stays idle while the player is orbiting"),PC->IsAutoDirectorActive());
            Test.TestTrue(TEXT("Player tick preserves camera position on handoff"),
                Camera->GetActorLocation().Equals(BeforeLocation,.1));
            Test.TestTrue(TEXT("Player tick preserves camera rotation on handoff"),
                Camera->GetActorRotation().Equals(BeforeRotation,.01f));
            Test.TestTrue(TEXT("Handoff keeps the same camera actor"),SharedCamera.Get()==Camera);
            Key(*PC,EKeys::MouseX,IE_Axis,12.f);
            PhaseStarted=Now;
            ++Step;
            break;

        case 3:
            if(Now-PhaseStarted<.18)return false;
            Test.TestTrue(TEXT("Mouse movement steers the same camera"),
                SharedCamera.Get()==Camera && !Camera->GetActorRotation().Equals(BeforeRotation,.5f));
            Key(*PC,EKeys::RightMouseButton,IE_Released,0.f);
            PhaseStarted=Now;
            ++Step;
            break;

        case 4:
            if(Now-PhaseStarted<3.2)return false;
            Test.TestTrue(TEXT("Director resumes after the player is idle again"),PC->IsAutoDirectorActive());
            return true;
        }

        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnowfordDirectorPIETest,"HOMG2.Snowford.DirectorPIE",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FSnowfordDirectorPIETest::RunTest(const FString&)
{
    if(!GEditor || GEditor->PlayWorld)return false;
    if(!GEditor->GetEditorWorldContext().World()->GetMapName().EndsWith(TEXT("L_Snowford")))
        ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Snowford/L_Snowford")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(FVerifySnowfordDirector(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
