// Fill out your copyright notice in the Description page of Project Settings.

#include "AIAgentPreset.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "Sound/SoundBase.h"

float UAIAgentPreset::ClampPresetMoveSpeed(float DesiredSpeed) const
{
	const float HardCap = bCanRun
		? FMath::Max(80.0f, MaxAllowedMoveSpeed)
		: FMath::Clamp(MaxAllowedMoveSpeed, 80.0f, 195.0f);

	return FMath::Clamp(DesiredSpeed, 80.0f, HardCap);
}

USoundBase* UAIAgentPreset::GetCalloutSound(FName CalloutKey) const
{
	if (CalloutKey.IsNone())
	{
		return nullptr;
	}
	if (const TObjectPtr<USoundBase>* Found = TacticalCalloutSounds.Find(CalloutKey))
	{
		return Found->Get();
	}
	return nullptr;
}

float UAIAgentPreset::GetDamageMultiplierForBone(FName BoneName, FName& OutHitZoneName) const
{
	if (BoneName.IsNone())
	{
		OutHitZoneName = FName(TEXT("Body"));
		return 1.0f;
	}

	if (const float* CustomMult = CustomBoneDamageMultipliers.Find(BoneName))
	{
		OutHitZoneName = BoneName;
		return FMath::Max(0.05f, *CustomMult);
	}

	const FString Lower = BoneName.ToString().ToLower();

	// Head / Neck zone
	if (Lower.Contains(TEXT("head")) || Lower.Contains(TEXT("neck")) || Lower.Contains(TEXT("jaw")) || Lower.Contains(TEXT("eye")))
	{
		OutHitZoneName = FName(TEXT("Head"));
		return FMath::Max(0.05f, HeadDamageMultiplier);
	}

	// Torso / Body zone
	if (Lower.Contains(TEXT("spine")) || Lower.Contains(TEXT("hips")) || Lower.Contains(TEXT("pelvis")) ||
		Lower.Contains(TEXT("chest")) || Lower.Contains(TEXT("torso")) || Lower.Contains(TEXT("shoulder")) ||
		Lower.Contains(TEXT("clavicle")))
	{
		OutHitZoneName = FName(TEXT("Body"));
		return FMath::Max(0.05f, BodyDamageMultiplier);
	}

	// Limbs zone (arms, hands, legs, feet)
	if (Lower.Contains(TEXT("arm")) || Lower.Contains(TEXT("hand")) || Lower.Contains(TEXT("thumb")) ||
		Lower.Contains(TEXT("index")) || Lower.Contains(TEXT("middle")) || Lower.Contains(TEXT("ring")) ||
		Lower.Contains(TEXT("pinky")) || Lower.Contains(TEXT("leg")) || Lower.Contains(TEXT("thigh")) ||
		Lower.Contains(TEXT("calf")) || Lower.Contains(TEXT("shin")) || Lower.Contains(TEXT("foot")) ||
		Lower.Contains(TEXT("toe")))
	{
		OutHitZoneName = FName(TEXT("Limb"));
		return FMath::Max(0.05f, LimbDamageMultiplier);
	}

	OutHitZoneName = FName(TEXT("Body"));
	return FMath::Max(0.05f, BodyDamageMultiplier);
}

bool UAIAgentPreset::ComputeAIAimShot(
	const FVector& MuzzleLocation,
	AActor* TargetActor,
	bool bIsInCover,
	FVector& OutAimDirection,
	float& OutSpreadAngleDeg,
	float& OutEffectiveHitProbability) const
{
	return ComputeAIAimShotEx(
		MuzzleLocation,
		TargetActor,
		bIsInCover,
		/*bIsMoving=*/false,
		OutAimDirection,
		OutSpreadAngleDeg,
		OutEffectiveHitProbability);
}

bool UAIAgentPreset::ComputeAIAimShotEx(
	const FVector& MuzzleLocation,
	AActor* TargetActor,
	bool bIsInCover,
	bool bIsMoving,
	FVector& OutAimDirection,
	float& OutSpreadAngleDeg,
	float& OutEffectiveHitProbability) const
{
	OutAimDirection = FVector::ForwardVector;
	OutSpreadAngleDeg = bIsInCover ? AISpreadAngleCovered : AISpreadAngleStanding;
	OutEffectiveHitProbability = 0.0f;

	if (!IsValid(TargetActor))
	{
		return false;
	}

	float VerticalAimOffset = 40.0f;
	if (const ACharacter* TargetChar = Cast<ACharacter>(TargetActor))
	{
		VerticalAimOffset = TargetChar->bIsCrouched ? 20.0f : 40.0f;
	}

	const FVector TargetAimPoint = TargetActor->GetActorLocation() + FVector(0.0f, 0.0f, VerticalAimOffset);
	const FVector Delta = TargetAimPoint - MuzzleLocation;
	const float Distance = Delta.Size();
	const FVector DirectDir = (Distance > KINDA_SMALL_NUMBER) ? (Delta / Distance) : FVector::ForwardVector;

	const float FalloffRange = FMath::Max(200.0f, AccuracyFalloffDistance);
	const float DistAlpha = FMath::Clamp(Distance / FalloffRange, 0.0f, 1.0f);

	const float BaseProb = FMath::Clamp(HitProbability, 0.0f, 1.0f);
	const float MinProb = FMath::Clamp(MinHitProbabilityAtMaxRange, 0.0f, BaseProb);

	float EffectiveProb = 0.0f;
	if (BaseProb > 0.0f)
	{
		EffectiveProb = FMath::Lerp(BaseProb, MinProb, DistAlpha);
		if (bIsInCover)
		{
			EffectiveProb += FMath::Clamp(CoveredAccuracyBonus, 0.0f, 0.5f);
		}
		if (bIsMoving)
		{
			EffectiveProb *= FMath::Clamp(RepositionAccuracyScale, 0.1f, 1.0f);
		}
		EffectiveProb = FMath::Clamp(EffectiveProb, 0.0f, 1.0f);
	}

	OutEffectiveHitProbability = EffectiveProb;

	const bool bRollHit = (EffectiveProb >= 1.0f - KINDA_SMALL_NUMBER) ||
		(EffectiveProb > KINDA_SMALL_NUMBER && FMath::FRand() <= EffectiveProb);

	if (bRollHit)
	{
		OutAimDirection = DirectDir;
		const float BaseSpread = FMath::Max(0.0f, bIsInCover ? AISpreadAngleCovered : AISpreadAngleStanding);
		OutSpreadAngleDeg = bIsMoving ? (BaseSpread + 1.6f) : BaseSpread;
		return true;
	}

	// Miss roll: deliberately aim outside the target capsule's angular half-width so even in tight
	// 2m corridors the missed shot cleanly whizzes past left/right/overhead instead of clipping the player.
	const float TargetCapsuleClearanceRad = FMath::Atan2(58.0f, FMath::Max(Distance, 80.0f));
	const float TargetClearanceDeg = FMath::RadiansToDegrees(TargetCapsuleClearanceRad);
	const float MinMissDeg = FMath::Max(MissMinAngleDeg, TargetClearanceDeg + 3.5f);
	const float MaxMissDeg = FMath::Max(MissMaxAngleDeg, MinMissDeg + 5.0f);
	const float ChosenMissDeg = FMath::FRandRange(MinMissDeg, MaxMissDeg);

	FVector RightAxis = FVector::CrossProduct(FVector::UpVector, DirectDir).GetSafeNormal();
	if (RightAxis.IsNearlyZero())
	{
		RightAxis = FVector::RightVector;
	}
	const FVector UpAxis = FVector::CrossProduct(DirectDir, RightAxis).GetSafeNormal();

	// Bias misses laterally left/right and slightly upward so tracers look cinematic and avoid hitting the floor at feet
	const float SideSign = FMath::RandBool() ? 1.0f : -1.0f;
	const float ElevationMix = FMath::FRandRange(-0.15f, 0.55f);
	const FVector OffsetPerp = (RightAxis * SideSign + UpAxis * ElevationMix).GetSafeNormal();

	const float MissRad = FMath::DegreesToRadians(FMath::Clamp(ChosenMissDeg, 2.0f, 65.0f));
	OutAimDirection = (DirectDir * FMath::Cos(MissRad) + OffsetPerp * FMath::Sin(MissRad)).GetSafeNormal();
	OutSpreadAngleDeg = 0.75f;
	return false;
}

void UAIAgentPreset::ComputeSuppressiveLocationShot(
	const FVector& MuzzleLocation,
	const FVector& TargetLocation,
	FVector& OutAimDirection,
	float& OutSpreadAngleDeg) const
{
	const FVector AimTarget = TargetLocation + FVector(0.0f, 0.0f, 55.0f);
	const FVector Delta = AimTarget - MuzzleLocation;
	OutAimDirection = Delta.IsNearlyZero() ? FVector::ForwardVector : Delta.GetSafeNormal();
	OutSpreadAngleDeg = FMath::Max(2.8f, AISpreadAngleStanding + 1.2f);
}
