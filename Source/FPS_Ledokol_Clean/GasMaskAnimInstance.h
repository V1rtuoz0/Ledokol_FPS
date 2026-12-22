#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "GasMaskAnimInstance.generated.h"

class ACharacter;
class APawn;
class UAnimMontage;

/**
 * Native AnimInstance base class for ABP_GasMask.
 * Reads locomotion velocity, relative movement direction, crouch/aiming/death flags
 * from BP_AICharacter and tracks stationary yaw rotation for 90-degree turn-in-place.
 */
UCLASS(Blueprintable, BlueprintType)
class FPS_LEDOKOL_CLEAN_API UGasMaskAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	virtual void NativeInitializeAnimation() override;
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;

	/** Horizontal ground speed in cm/s (0 = Idle, ~200 = Walk, ~400 = Run, ~600 = Sprint). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GasMask|Locomotion")
	float Speed = 0.0f;

	/** Movement direction relative to actor forward in degrees [-180, 180]. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GasMask|Locomotion")
	float Direction = 0.0f;

	/** True when horizontal speed exceeds the movement threshold. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GasMask|Locomotion")
	bool bIsMoving = false;

	/** True when the bot is crouching or in cover. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GasMask|Stance")
	bool bIsCrouching = false;

	/** True when the bot is aiming / engaging in combat. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GasMask|Combat")
	bool bIsAiming = false;

	/** True when moving at sprint speed while standing. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GasMask|Locomotion")
	bool bIsSprinting = false;

	/** True once the bot has died and transitioned to ragdoll. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GasMask|State")
	bool bIsDead = false;

	/** True when a stationary full-body montage (Stand/Crouch/SmartObject) is currently active. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GasMask|State")
	bool bIsPlayingStationaryMontage = false;

	/** Signed frame yaw delta while stationary (degrees). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GasMask|TurnInPlace")
	float YawDelta = 0.0f;

	/** True when stationary and turning left past the turn-in-place threshold. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GasMask|TurnInPlace")
	bool bShouldTurnLeft = false;

	/** True when stationary and turning right past the turn-in-place threshold. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GasMask|TurnInPlace")
	bool bShouldTurnRight = false;

	/** Returns the active state name inside the "Locomotion" state machine (for testing & telemetry). */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "GasMask|Debug")
	FName GetActiveLocomotionStateName() const;

	/** Optional override hook used by automated PIE verification tests to sweep every animation state. */
	UFUNCTION(BlueprintCallable, Category = "GasMask|Debug")
	void SetDebugAnimOverrides(
		bool bEnable,
		float InSpeed,
		float InDirection,
		bool bInCrouching,
		bool bInAiming,
		bool bInTurnLeft,
		bool bInTurnRight);

private:
	static bool ReadPawnBoolProperty(const APawn* Pawn, FName PropertyName, bool bDefaultValue = false);
	static bool IsStationaryFullBodyMontage(const UAnimMontage* Montage);

	float PrevActorYaw = 0.0f;
	bool bHasPrevYaw = false;
	float AccumulatedStationaryYaw = 0.0f;
	float TurnHoldTimer = 0.0f;

	bool bUseDebugOverrides = false;
	float OverrideSpeed = 0.0f;
	float OverrideDirection = 0.0f;
	bool bOverrideCrouching = false;
	bool bOverrideAiming = false;
	bool bOverrideTurnLeft = false;
	bool bOverrideTurnRight = false;
};
