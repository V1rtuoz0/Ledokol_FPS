#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "GasMaskAnimBuilderCommandlet.generated.h"

/**
 * Safe editor commandlet that programmatically generates, validates, and compiles:
 *  - /Game/Root/AI/GasMask/Gas_Anim/BS_GasMask_Locomotion (2D Standing Walk/Run/Sprint BlendSpace)
 *  - /Game/Root/AI/GasMask/Gas_Anim/BS_GasMask_CrouchLocomotion (2D Crouching Walk BlendSpace)
 *  - /Game/Root/AI/GasMask/ABP_GasMask (AnimBlueprint with Locomotion StateMachine -> DefaultSlot -> Root)
 *
 * Uses all non-"Jump" animations from /Game/Root/AI/GasMask/Gas_Anim/In_Place_Anims/.
 * Safety guarantees:
 *  - Refuses to overwrite existing assets unless -OverwriteExisting (or -Force) is passed.
 *  - Validates all source animations and compiles ABP_GasMask with 0 errors in memory BEFORE writing to disk.
 *  - Backs up existing target .uasset files and automatically rolls back if any save fails.
 *  - Supports -DryRun to validate and compile in memory without modifying disk files.
 *
 * Run via:
 *   UnrealEditor-Cmd <Project.uproject> -run=GasMaskAnimBuilder -OverwriteExisting -unattended -nop4
 */
UCLASS()
class FPS_LEDOKOL_CLEAN_API UGasMaskAnimBuilderCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UGasMaskAnimBuilderCommandlet();
	virtual int32 Main(const FString& Params) override;
};
