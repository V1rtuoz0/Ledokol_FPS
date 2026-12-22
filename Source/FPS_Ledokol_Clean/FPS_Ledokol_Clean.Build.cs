// Fill out your copyright notice in the Description page of Project Settings.

using UnrealBuildTool;

public class FPS_Ledokol_Clean : ModuleRules
{
	public FPS_Ledokol_Clean(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new string[] {
            "Core",
            "CoreUObject",
            "Engine", "Niagara",
            "InputCore",
            "UMG", "SlateCore", "Slate",
            "EnhancedInput",
            "GameplayTags",
            "AIModule",
            "NavigationSystem",
            "AnimGraphRuntime",
            "GameplayTasks",
            "SmartObjectsModule",
            "GameplayBehaviorsModule",
            "GameplayBehaviorSmartObjectsModule"
        });

		PrivateDependencyModuleNames.AddRange(new string[] {  });

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"UnrealEd",
				"AnimGraph",
				"BlueprintGraph",
				"Kismet",
				"KismetCompiler",
				"AssetTools",
				"AssetRegistry"
			});
		}

		// Uncomment if you are using Slate UI
		// PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" });
		
		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
