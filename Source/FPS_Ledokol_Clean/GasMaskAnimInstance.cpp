#include "GasMaskAnimInstance.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "AIController.h"

void UGasMaskAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();

	bHasPrevYaw = false;
	AccumulatedStationaryYaw = 0.0f;
	TurnHoldTimer = 0.0f;

	if (const APawn* Pawn = TryGetPawnOwner())
	{
		PrevActorYaw = Pawn->GetActorRotation().Yaw;
		bHasPrevYaw = true;
	}
}

bool UGasMaskAnimInstance::ReadPawnBoolProperty(const APawn* Pawn, FName PropertyName, bool bDefaultValue)
{
	if (!Pawn)
	{
		return bDefaultValue;
	}

	if (const FBoolProperty* BoolProp = FindFProperty<FBoolProperty>(Pawn->GetClass(), PropertyName))
	{
		return BoolProp->GetPropertyValue_InContainer(Pawn);
	}

	return bDefaultValue;
}

void UGasMaskAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);

	if (bUseDebugOverrides)
	{
		Speed = OverrideSpeed;
		Direction = FMath::Clamp(OverrideDirection, -180.0f, 180.0f);
		bIsMoving = Speed > 10.0f;
		bIsCrouching = bOverrideCrouching;
		bIsAiming = bOverrideAiming;
		bIsSprinting = (Speed > 475.0f) && !bIsCrouching;
		bShouldTurnLeft = bOverrideTurnLeft && !bIsMoving;
		bShouldTurnRight = bOverrideTurnRight && !bIsMoving;
		return;
	}

	const APawn* Pawn = TryGetPawnOwner();
	if (!Pawn)
	{
		return;
	}

	const ACharacter* Character = Cast<ACharacter>(Pawn);

	// 1. Velocity, horizontal speed, and movement direction relative to facing [-180, +180]
	FVector HorizontalVel = Pawn->GetVelocity();
	HorizontalVel.Z = 0.0f;
	Speed = HorizontalVel.Size();
	bIsMoving = Speed > 10.0f;

	const float ActorYaw = Pawn->GetActorRotation().Yaw;
	if (Speed > 5.0f)
	{
		const float VelocityYaw = HorizontalVel.Rotation().Yaw;
		Direction = FMath::FindDeltaAngleDegrees(ActorYaw, VelocityYaw);
	}
	else
	{
		Direction = 0.0f;
	}

	// 2. Stance, Combat Aiming, and Death flags synced from BP_AICharacter
	bIsDead = ReadPawnBoolProperty(Pawn, TEXT("bIsDead"), false);

	const bool bCharCrouched = Character ? Character->bIsCrouched : false;
	const bool bBPCrouching = ReadPawnBoolProperty(Pawn, TEXT("bIsCrouching"), false);
	bIsCrouching = bCharCrouched || bBPCrouching;

	// Explicit bIsAiming flag from BP_AICharacter; if absent, check AIController focus as fallback
	if (FindFProperty<FBoolProperty>(Pawn->GetClass(), TEXT("bIsAiming")))
	{
		bIsAiming = ReadPawnBoolProperty(Pawn, TEXT("bIsAiming"), false);
	}
	else if (const AAIController* AICtrl = Cast<AAIController>(Pawn->GetController()))
	{
		bIsAiming = (AICtrl->GetFocusActor() != nullptr);
	}
	else
	{
		bIsAiming = false;
	}

	bIsSprinting = (Speed > 475.0f) && !bIsCrouching;

	// 3. Turn-in-place tracking while stationary
	const float FrameYawDelta = bHasPrevYaw ? FMath::FindDeltaAngleDegrees(PrevActorYaw, ActorYaw) : 0.0f;
	PrevActorYaw = ActorYaw;
	bHasPrevYaw = true;
	YawDelta = FrameYawDelta;

	if (bIsMoving || bIsDead)
	{
		AccumulatedStationaryYaw = 0.0f;
		TurnHoldTimer = 0.0f;
		bShouldTurnLeft = false;
		bShouldTurnRight = false;
	}
	else
	{
		if (TurnHoldTimer > 0.0f)
		{
			TurnHoldTimer -= DeltaSeconds;
			if (TurnHoldTimer <= 0.0f)
			{
				bShouldTurnLeft = false;
				bShouldTurnRight = false;
			}
		}

		if (FMath::Abs(FrameYawDelta) < 0.05f)
		{
			AccumulatedStationaryYaw = FMath::FInterpTo(AccumulatedStationaryYaw, 0.0f, DeltaSeconds, 3.0f);
		}
		else
		{
			AccumulatedStationaryYaw += FrameYawDelta;
		}

		const float YawRate = (DeltaSeconds > KINDA_SMALL_NUMBER) ? (FrameYawDelta / DeltaSeconds) : 0.0f;
		if (AccumulatedStationaryYaw <= -25.0f || YawRate <= -65.0f)
		{
			bShouldTurnLeft = true;
			bShouldTurnRight = false;
			TurnHoldTimer = 0.25f;
			AccumulatedStationaryYaw = 0.0f;
		}
		else if (AccumulatedStationaryYaw >= 25.0f || YawRate >= 65.0f)
		{
			bShouldTurnRight = true;
			bShouldTurnLeft = false;
			TurnHoldTimer = 0.25f;
			AccumulatedStationaryYaw = 0.0f;
		}
	}
}

FName UGasMaskAnimInstance::GetActiveLocomotionStateName() const
{
	const int32 MachineIndex = GetStateMachineIndex(TEXT("Locomotion"));
	if (MachineIndex != INDEX_NONE)
	{
		return GetCurrentStateName(MachineIndex);
	}
	return NAME_None;
}

void UGasMaskAnimInstance::SetDebugAnimOverrides(
	bool bEnable,
	float InSpeed,
	float InDirection,
	bool bInCrouching,
	bool bInAiming,
	bool bInTurnLeft,
	bool bInTurnRight)
{
	bUseDebugOverrides = bEnable;
	OverrideSpeed = InSpeed;
	OverrideDirection = InDirection;
	bOverrideCrouching = bInCrouching;
	bOverrideAiming = bInAiming;
	bOverrideTurnLeft = bInTurnLeft;
	bOverrideTurnRight = bInTurnRight;
}
