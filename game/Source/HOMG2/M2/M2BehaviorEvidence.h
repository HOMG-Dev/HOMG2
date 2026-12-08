#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace M2BehaviorEvidence
{
inline bool SaveRun(const FString& FileStem, const FString& Transcript)
{
    const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("M2E1"));
    IFileManager::Get().MakeDirectory(*Directory, true);
    const FString Path = FPaths::Combine(Directory, FileStem + TEXT(".log"));
    return FFileHelper::SaveStringToFile(Transcript, *Path,
        FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
}
#endif
