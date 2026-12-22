#include "GasMaskAnimInstance.h"
#include "Animation/AnimMontage.h"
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

bool UGasMaskAnimInstance::IsStationaryFullBodyMontage(const UAnimMontage* Montage)
{
	if (!Montage)
	{
		return false;
	}

	const FString Name = Montage->GetName();
	// Walk/Run montages are locomotion-compatible and allowed while moving
	if (Name.Contains(TEXT("Walk"), ESearchCase::IgnoreCase) ||
		Name.Contains(TEXT("Run"), ESearchCase::IgnoreCase))
	{
		return false;
	}

	// Stationary Stand/Crouch/Cover/SmartObject full-body montages must NOT slide across the floor
	return Name.Contains(TEXT("Stand"), ESearchCase::IgnoreCase) ||
		Name.Contains(TEXT("Crouch"), ESearchCase::IgnoreCase) ||
		Name.Contains(TEXT("Cover"), ESearchCase::IgnoreCase) ||
		Name.Contains(TEXT("SO_"), ESearchCase::IgnoreCase) ||
		Name.Contains(TEXT("Emerging"), ESearchCase::IgnoreCase);
}

void UGasMaskAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);

	if (bUseDebugOverrides)
	{
		Speed = OverrideSpeed;
		Direction = FMath::Clamp(OverrideDirection, -180.0f, 180.0f);
		bIsMoving = Speed > 5.0f;
		bIsCrouching = bOverrideCrouching;
		bIsAiming = bOverrideAiming;
		bIsSprinting = (Speed > 475.0f) && !bIsCrouching;
		bShouldTurnLeft = bOverrideTurnLeft && !bIsMoving;
		bShouldTurnRight = bOverrideTurnRight && !bIsMoving;
		bIsPlayingStationaryMontage = false;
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
	bIsMoving = Speed > 5.0f;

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

	// 2b. Prevent unnatural "sliding" during stationary Stand/Crouch/Cover full-body montages:
	//     If the pawn begins translating horizontally (> 20 cm/s), cleanly blend out any stationary montage
	//     so the 8-way locomotion BlendSpace drives the legs immediately.
	UAnimMontage* ActiveMontage = GetCurrentActiveMontage();
	const bool bStationaryMontage = IsStationaryFullBodyMontage(ActiveMontage);
	if (bStationaryMontage && Speed > 20.0f && !bIsDead)
	{
		Montage_Stop(0.15f, ActiveMontage);
		bIsPlayingStationaryMontage = false;
	}
	else
	{
		bIsPlayingStationaryMontage = bStationaryMontage;
	}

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
