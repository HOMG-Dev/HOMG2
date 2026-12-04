#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "M2/M2SceneService.h"
#include "M2/M2SceneTypes.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"

namespace
{
class FM2SceneMapValidationCommand final : public IAutomationLatentCommand
{
public:
    explicit FM2SceneMapValidationCommand(FAutomationTestBase* InTest)
        : Test(InTest)
        , StartTimeSeconds(FPlatformTime::Seconds())
    {
    }

    virtual bool Update() override
    {
        UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
        if (!World)
        {
            Test->AddError(TEXT("M2 scene map automation has no editor world"));
            return true;
        }

        if (!World->GetMapName().Contains(TEXT("L_M2_Field")))
        {
            Test->AddError(FString::Printf(TEXT("M2 scene map automation loaded %s"), *World->GetMapName()));
            return true;
        }

        AM2SceneService* Service = nullptr;
        for (TActorIterator<AM2SceneService> It(World); It; ++It)
        {
            Service = *It;
            break;
        }
        if (!Service)
        {
            Test->AddError(TEXT("M2 scene map automation could not find AM2SceneService"));
            return true;
        }

        Service->RefreshScene();
        FM2SceneValidationResult Validation;
        if (Service->ValidateScene(Validation))
        {
            Test->AddInfo(TEXT("M2 scene map automation: both targets reachable, alternate route reachable, LOS blocked and cover removal passed"));
            return true;
        }

        if (FPlatformTime::Seconds() - StartTimeSeconds >= 12.0)
        {
            Test->AddError(FString::Printf(TEXT("M2 scene map automation failed: %s"),
                *FString::Join(Validation.Failures, TEXT(" | "))));
            return true;
        }
        return false;
    }

private:
    FAutomationTestBase* Test = nullptr;
    double StartTimeSeconds = 0.0;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2SceneMapTest, "HOMG2.M2.SceneMap",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2SceneMapTest::RunTest(const FString&)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/M2/L_M2_Field")));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(0.5f));
    ADD_LATENT_AUTOMATION_COMMAND(FM2SceneMapValidationCommand(this));
    return true;
}

#endif
