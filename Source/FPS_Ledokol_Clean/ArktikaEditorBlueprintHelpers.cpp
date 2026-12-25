#include "ArktikaEditorBlueprintHelpers.h"

#if WITH_EDITOR
#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#endif

bool UArktikaEditorBlueprintHelpers::ImplementBlueprintInterface(UBlueprint* Blueprint, UClass* InterfaceClass)
{
#if WITH_EDITOR
	if (!IsValid(Blueprint) || !IsValid(InterfaceClass))
	{
		return false;
	}
	const bool bAdded = FBlueprintEditorUtils::ImplementNewInterface(Blueprint, InterfaceClass->GetClassPathName());
	if (bAdded)
	{
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	}
	return bAdded;
#else
	return false;
#endif
}
