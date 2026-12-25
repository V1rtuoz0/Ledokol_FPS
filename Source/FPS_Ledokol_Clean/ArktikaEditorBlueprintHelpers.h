#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "ArktikaEditorBlueprintHelpers.generated.h"

class UBlueprint;

/**
 * Small editor-only utility library exposing FBlueprintEditorUtils::ImplementNewInterface
 * to editor automation / Python scripts. Compiled as no-op stubs in non-editor builds.
 */
UCLASS()
class FPS_LEDOKOL_CLEAN_API UArktikaEditorBlueprintHelpers : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Arktika|Editor")
	static bool ImplementBlueprintInterface(UBlueprint* Blueprint, UClass* InterfaceClass);
};
