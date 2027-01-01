#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "Tests/AutomationEditorCommon.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Slate/SceneViewport.h"
#include "Widgets/SViewport.h"
#include "Snowford/SnowfordMode.h"
#include "Snowford/SnowfordHUD.h"
#include "Combat/CombatBattle.h"

namespace
{
// Run the real level editor Play command, without any combat switches,
// mode override, test cursor, or direct calls into the deployment actions.
class FVerifySnowfordPIE final : public IAutomationLatentCommand
{
public:
    explicit FVerifySnowfordPIE(FAutomationTestBase& InTest) : Test(InTest) {}
    bool Update() override
    {
        const double Now=FPlatformTime::Seconds();
        if(Now>Deadline)
        {
            Test.AddError(FString::Printf(TEXT("Timed out waiting for Snowford PIE at step %d"),Step));
            return true;
        }
        UWorld* World=GEditor->PlayWorld;
        if(!World || !World->HasBegunPlay() || World->WorldType!=EWorldType::PIE)return false;
        auto* PC=Cast<ASnowfordController>(World->GetFirstPlayerController());
        auto* B=PC?PC->GetBattle():nullptr;
        auto* HUDView=PC?Cast<ASnowfordHUD>(PC->GetHUD()):nullptr;
        auto* Client=World->GetGameViewport();
        auto* VP=Client?Client->GetGameViewport():nullptr;
        if(!PC || !B || !HUDView || !VP || !Client->GetGameViewportWidget().IsValid())return false;
        if(Step<5 && (!B->IsDeploying() || B->View().Time!=0.f || !B->View().Shots.IsEmpty()))
        {
            Test.AddError(TEXT("PIE started the encounter before the Start button was released"));
            return true;
        }
        const FVector2D Start=HUDView->TestPoint({EDeploymentControl::Start});
        if(Step<5 && Start.X<0)return false;
        const auto Mouse=[&](const FVector2D& Pt,bool Down)
        {
            const FGeometry& G=Client->GetGameViewportWidget()->GetCachedGeometry();
            const FIntPoint Size=VP->GetSizeXY();
            const FVector2D Pos=G.LocalToAbsolute(FVector2D(G.GetLocalSize())*Pt/FVector2D(Size));
            TSet<FKey> Buttons;
            if(Down)Buttons.Add(EKeys::LeftMouseButton);
            const FPointerEvent Event(0,Pos,Pos,Buttons,EKeys::LeftMouseButton,0.f,FModifierKeysState());
            if(Down)VP->OnMouseButtonDown(G,Event);
            else VP->OnMouseButtonUp(G,Event);
        };
        if(Step==0)
        {
            int32 FieldInstances=0,FieldCasters=0;
            for(TActorIterator<AActor> It(World);It;++It)
            {
                const auto* Stand=Cast<UInstancedStaticMeshComponent>(It->GetRootComponent());
                if(!Stand || !Stand->GetStaticMesh() ||
                    !Stand->GetStaticMesh()->GetPathName().Contains(TEXT("/HarvestGrass/")))continue;
                FieldInstances+=Stand->GetInstanceCount();
                if(Stand->CastShadow)FieldCasters+=Stand->GetInstanceCount();
            }
            Test.TestTrue(TEXT("The field stands are present"),FieldInstances>0);
            Test.TestEqual(TEXT("Field grass does not cast dynamic shadows"),FieldCasters,0);
            Test.AddInfo(FString::Printf(TEXT("Field grass instances=%d casters=%d"),FieldInstances,FieldCasters));
            Test.TestEqual(TEXT("Both squads ready"),B->View().Units.Num(),FCombatRoster::Total);
            Test.TestFalse(TEXT("No scripted cursor"),PC->HasTestPointer());
            Test.TestTrue(TEXT("Start button receives its own clicks"),HUDView->Pick(Start).Control==EDeploymentControl::Start);
            for(const auto& F:B->View().Units)Positions.Add(F.Foot);
            Test.AddInfo(FString::Printf(TEXT("Editor PIE %s, viewport %dx%d, t=%.2f"),*World->GetMapName(),
                VP->GetSizeXY().X,VP->GetSizeXY().Y,B->View().Time));
            Since=Now;
            ++Step;
        }
        else if(Step==1 && Now-Since>=1.5)
        {
            Capture(TEXT("Deployment"));
            ++Step;
        }
        else if(Step==2 && Now-Since>=3.)
        {
            for(const auto& F:B->View().Units)
                Test.TestTrue(TEXT("Fighter waits in place"),Positions.IsValidIndex(F.Id) && Positions[F.Id]==F.Foot);
            Test.AddInfo(FString::Printf(TEXT("Waited %.2f seconds before input. Combat clock %.2f"),Now-Since,B->View().Time));
            const auto Slot=HUDView->TestPoint({EDeploymentControl::Roster,3});
            Mouse(Slot,true);
            Mouse(Slot,false);
            Test.TestEqual(TEXT("Select the heavy from the viewport"),PC->DeploymentState().Selected,3);
            FVector2D Target;
            Test.TestTrue(TEXT("Reject deployment on the carriageway"),
                B->PlaceSoldier(3,FVector(-3240.,0.,16.),true)==ECombatPlacement::Blocked);
            PC->ProjectWorldLocationToScreen(FVector(-4400.,530.,0.),Target,true);
            Mouse(Slot,true);
            Mouse(Target,false);
            Test.TestTrue(TEXT("Drag places the unit without unpausing"),B->HasCustomDeployment() && B->IsDeploying());
            Since=Now;
            ++Step;
        }
        else if(Step==3 && Now-Since>=.5)
        {
            Capture(TEXT("Positioned"));
            ++Step;
        }
        else if(Step==4 && Now-Since>=1.)
        {
            Mouse(Start,true);
            Test.TestTrue(TEXT("Press alone does not start the simulation"),B->IsDeploying() && B->View().Time==0.f);
            Mouse(Start,false);
            Test.TestFalse(TEXT("Releasing Start begins combat"),B->IsDeploying());
            Since=Now;
            ++Step;
        }
        else if(Step==5 && Now-Since>=2.)
        {
            Test.TestTrue(TEXT("Clock runs after Start"),B->View().Time>0 && !B->IsDeploying());
            Test.TestTrue(TEXT("Start button removed during battle"),Start.X<0);
            Test.AddInfo(FString::Printf(TEXT("After Start, simulated seconds %.2f"),B->View().Time));
            Capture(TEXT("Combat"));
            return true;
        }
        return false;
    }
private:
    FAutomationTestBase& Test;
    TArray<FVector> Positions;
    double Deadline=FPlatformTime::Seconds()+100.,Since=0;
    int32 Step=0;
    static void Capture(const TCHAR* Name)
    {
        if(!FParse::Param(FCommandLine::Get(),TEXT("SnowfordPIEShots")))return;
        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
            FPaths::ProjectSavedDir()/TEXT("Support/EditorDeployment")/(FString(Name)+TEXT(".png"))),false,false);
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnowfordPIEEntry,"HOMG2.Snowford.DeploymentPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSnowfordPIEEntry::RunTest(const FString&)
{
    if(!GEditor || GEditor->PlayWorld){AddError(TEXT("Run outside PIE"));return false;}
    if(!GEditor->GetEditorWorldContext().World()->GetMapName().EndsWith(TEXT("L_Snowford")))
    {
        ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Snowford/L_Snowford")));
    }
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(FVerifySnowfordPIE(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
