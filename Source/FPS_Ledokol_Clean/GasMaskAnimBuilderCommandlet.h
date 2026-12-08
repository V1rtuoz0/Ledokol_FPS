#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "GasMaskAnimBuilderCommandlet.generated.h"

/**
 * Editor commandlet that programmatically generates and compiles:
 *  - /Game/Root/AI/GasMask/Gas_Anim/BS_GasMask_Locomotion (2D Standing Walk/Run/Sprint BlendSpace)
 *  - /Game/Root/AI/GasMask/Gas_Anim/BS_GasMask_CrouchLocomotion (2D Crouching Walk BlendSpace)
 *  - /Game/Root/AI/GasMask/ABP_GasMask (AnimBlueprint with full Locomotion StateMachine & bidirectional transitions)
 *
 * Uses all 40 non-"Jump" animations from /Game/Root/AI/GasMask/Gas_Anim/Pro_Pack/.
 * Run via: UnrealEditor-Cmd <Project.uproject> -run=GasMaskAnimBuilder -unattended -nop4
 */
UCLASS()
class FPS_LEDOKOL_CLEAN_API UGasMaskAnimBuilderCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UGasMaskAnimBuilderCommandlet();
	virtual int32 Main(const FString& Params) override;
};
