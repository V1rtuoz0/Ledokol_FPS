// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimInstance.h"
#include "GOAPGoal.h"
#include "GOAPAction.h"
#include "AIAgentPreset.generated.h"

/**
 * Primary Data Asset defining an enemy archetype (UPDA_AIAgentPreset),
 * e.g. Rifleman, Shotgunner, Heavy Gunner.
 */
UCLASS(Blueprintable, BlueprintType)
class FPS_LEDOKOL_CLEAN_API UAIAgentPreset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** Archetype display name (e.g. Rifleman, Shotgunner). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Preset")
	FName PresetName;

	/** Goals this AI archetype can pursue, evaluated by priority. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Preset")
	TArray<TObjectPtr<UGOAPGoal>> GoalSet;

	/** Actions available to this AI archetype during A* planning. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Preset")
	TArray<TObjectPtr<UGOAPAction>> ActionSet;

	/** Skeletal mesh applied to the AI character (e.g. GasMask). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Appearance")
	TObjectPtr<USkeletalMesh> BotMesh = nullptr;

	/** Animation Blueprint class applied to BotMesh (e.g. ABP_GasMask). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Appearance")
	TSubclassOf<UAnimInstance> BotAnimBlueprint = nullptr;

	/** Skeletal mesh of the weapon carried by this bot in WeaponSocket. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Weapon")
	TObjectPtr<USkeletalMesh> WeaponMesh = nullptr;

	/** Weapon Data Asset (PDA_WeaponConfig) used for weapon materials, death drop pickup, and MagCapacity ammo refills. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Weapon")
	TObjectPtr<UPrimaryDataAsset> WeaponConfig = nullptr;

	/** Skeleton socket name on BotMesh where the carried weapon is attached. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Weapon")
	FName WeaponSocketName = FName(TEXT("WeaponSocket"));

	/** Optional relative location offset when attaching the weapon to WeaponSocket. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Weapon")
	FVector WeaponAttachLocationOffset = FVector::ZeroVector;

	/** Optional relative rotation offset when attaching the weapon to WeaponSocket. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Weapon")
	FRotator WeaponAttachRotationOffset = FRotator::ZeroRotator;

	/** Maximum (and initial) health of this bot archetype. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Health", meta = (ClampMin = "1.0"))
	float MaxHealth = 100.0f;

	/** Health ratio (0..1) below which the bot triggers low-health retreat and heavy hit reactions. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Health", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float LowHealthThreshold = 0.35f;

	/** Single-hit damage threshold that triggers the heavy standing hit-reaction montage. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Health", meta = (ClampMin = "0.0"))
	float BigHitDamageThreshold = 25.0f;

	/** Minimum seconds between consecutive hit-reaction montages. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Health", meta = (ClampMin = "0.0"))
	float HitReactCooldown = 0.45f;
};
