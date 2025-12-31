// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;


public class OzCore : ModuleRules
{
    public OzCore(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "InputCore",
            "EnhancedInput",
            "HTTP",
            "Json",
            "JsonUtilities",
            "AudioMixer",
	     });
	PublicIncludePaths.Add(
            Path.Combine(ModuleDirectory, "ThirdParty")
        );
        PrivateDependencyModuleNames.AddRange(new string[]
        {
        });
    }
}
