#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "ArktikaAnimInterfaces.generated.h"

UINTERFACE(MinimalAPI, Blueprintable)
class UArktikaAnimStateProvider : public UInterface
{
	GENERATED_BODY()
};

/**
 * Typed interface implemented by BP_AICharacter so UGasMaskAnimInstance can read
 * animation flags without per-frame string-based FindFProperty lookups.
 */
class FPS_LEDOKOL_CLEAN_API IArktikaAnimStateProvider
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Arktika|Animation")
	void GetAnimStateFlags(bool& bOutIsDead, bool& bOutIsCrouching, bool& bOutIsAiming) const;
};
