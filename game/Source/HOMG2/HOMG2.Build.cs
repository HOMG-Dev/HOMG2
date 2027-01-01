// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class HOMG2 : ModuleRules
{
	public HOMG2(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"MassEntity",
			"MassCore",
			"GameplayTags",
			"InputCore",
			"EnhancedInput",
			"AIModule",
			"NavigationSystem",
			"StateTreeModule",
			"GameplayStateTreeModule",
			"Niagara",
			"UMG",
			"Slate"
		});
		PrivateDependencyModuleNames.AddRange(new string[] { "SlateCore", "HOMG2Volumes", "ProceduralMeshComponent", "RenderCore", "RHI", "Chaos" });
		RuntimeDependencies.Add("$(ProjectDir)/Content/Maps/Snowford/Lighting/Rooms.bin", StagedFileType.UFS);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[] {
				"UnrealEd",
				"MovieSceneCapture",
				"ImageWriteQueue"
			}); // Editor-only PIE tests and opt-in captures
		}

		PublicIncludePaths.AddRange(new string[] {
			"HOMG2",
			"HOMG2/Variant_Strategy",
			"HOMG2/Variant_Strategy/UI",
			"HOMG2/Variant_TwinStick",
			"HOMG2/Variant_TwinStick/AI",
			"HOMG2/Variant_TwinStick/Gameplay",
			"HOMG2/Variant_TwinStick/UI"
		});

		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
