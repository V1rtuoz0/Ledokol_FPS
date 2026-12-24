// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimInstance.h"
#include "GOAPGoal.h"
#include "GOAPAction.h"
#include "AIAgentPreset.generated.h"

class AActor;
class UMaterialInterface;
class USoundBase;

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

	/** Optional infection effect for this archetype. Null uses the mesh's default overlay. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Appearance")
	TObjectPtr<UMaterialInterface> InfectionOverlay = nullptr;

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

	// =========================================================================
	// Movement & Archetype Locomotion Limits
	// =========================================================================

	/** If false (e.g. Machine_Gunner), this bot cannot run/sprint and stays strictly at walk speed. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Movement")
	bool bCanRun = true;

	/** Movement speed while patrolling (cm/s). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Movement", meta = (ClampMin = "80.0", ClampMax = "650.0"))
	float PatrolSpeed = 200.0f;

	/** Movement speed during combat repositioning, searching, flanking, or advancing (cm/s). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Movement", meta = (ClampMin = "80.0", ClampMax = "650.0"))
	float CombatMoveSpeed = 400.0f;

	/** Movement speed when rushing to cover or retreating to distance (cm/s). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Movement", meta = (ClampMin = "80.0", ClampMax = "650.0"))
	float CoverRunSpeed = 540.0f;

	/** Hard upper speed cap enforced on CharacterMovement (e.g. 180 cm/s for Machine_Gunner). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Movement", meta = (ClampMin = "80.0", ClampMax = "700.0"))
	float MaxAllowedMoveSpeed = 600.0f;

	// =========================================================================
	// Archetype Combat Tactics & Range Bands
	// =========================================================================

	/** Minimum preferred combat distance (cm). Closer than this sets World.TooCloseToEnemy = true. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics", meta = (ClampMin = "0.0"))
	float PreferredMinRange = 450.0f;

	/** Maximum preferred combat distance (cm). Inside [PreferredMinRange, PreferredMaxRange] sets World.InPreferredRange = true. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics", meta = (ClampMin = "100.0"))
	float PreferredMaxRange = 1600.0f;

	/** Probability [0..1] that this bot seeks cover during tactical updates (Rifleman=1.0, Machine_Gunner=0.15). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float CoverPreferenceChance = 1.0f;

	/** If true (Shotgun_Rush), taking damage from beyond LongRangeDamageThreshold triggers immediate cover-seeking. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics")
	bool bSeekCoverOnLongRangeDamage = false;

	/** Distance (cm) beyond which incoming damage triggers tactical cover-seeking when bSeekCoverOnLongRangeDamage is enabled. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics", meta = (ClampMin = "200.0"))
	float LongRangeDamageThreshold = 750.0f;

	/** If true (Shotgun_Rush), flanking avoids the player's direct forward line of sight and closes via side arcs. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics")
	bool bPreferFlankOverDirectApproach = false;

	/** If true (Machine_Gunner), the bot can fire suppressive bursts while walking forward. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics")
	bool bAllowAdvancingFire = false;

	// =========================================================================
	// Hit-Zone Damage Multipliers (Head / Body / Limbs + Bone Overrides)
	// =========================================================================

	/** Damage multiplier when shot in the Head or Neck (e.g. 2.0x). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|HitZones", meta = (ClampMin = "0.1", ClampMax = "10.0"))
	float HeadDamageMultiplier = 2.0f;

	/** Damage multiplier when shot in the Torso / Spine / Hips / Shoulders (e.g. 1.2x). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|HitZones", meta = (ClampMin = "0.1", ClampMax = "10.0"))
	float BodyDamageMultiplier = 1.2f;

	/** Damage multiplier when shot in Arms, Hands, Legs, or Feet (e.g. 0.85x). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|HitZones", meta = (ClampMin = "0.1", ClampMax = "10.0"))
	float LimbDamageMultiplier = 0.85f;

	/** Optional exact per-bone damage multiplier overrides (takes precedence over Head/Body/Limb categories). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|HitZones")
	TMap<FName, float> CustomBoneDamageMultipliers;

	// =========================================================================
	// Bot Hit Probability (Accuracy) & Combat Fairness
	// =========================================================================

	/** Base probability [0..1] that each bot shot aims on-target at close/optimal range (e.g. 0.30 = 30%). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Combat|Accuracy", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float HitProbability = 0.32f;

	/** Floor hit probability [0..1] reached at AccuracyFalloffDistance. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Combat|Accuracy", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float MinHitProbabilityAtMaxRange = 0.12f;

	/** Distance (cm) over which HitProbability linearly falls off to MinHitProbabilityAtMaxRange. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Combat|Accuracy", meta = (ClampMin = "200.0"))
	float AccuracyFalloffDistance = 2200.0f;

	/** Accuracy bonus added to effective hit probability when firing steadily from cover. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Combat|Accuracy", meta = (ClampMin = "0.0", ClampMax = "0.5"))
	float CoveredAccuracyBonus = 0.08f;

	/** On-target spread cone half-angle (degrees) when standing and a shot rolls a hit. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Combat|Accuracy", meta = (ClampMin = "0.0", ClampMax = "25.0"))
	float AISpreadAngleStanding = 2.4f;

	/** On-target spread cone half-angle (degrees) when firing from cover and a shot rolls a hit. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Combat|Accuracy", meta = (ClampMin = "0.0", ClampMax = "25.0"))
	float AISpreadAngleCovered = 1.4f;

	/** Minimum deliberate miss offset angle (degrees) outside target silhouette when a shot rolls a miss. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Combat|Accuracy", meta = (ClampMin = "2.0", ClampMax = "45.0"))
	float MissMinAngleDeg = 8.5f;

	/** Maximum deliberate miss offset angle (degrees) when a shot rolls a miss. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Combat|Accuracy", meta = (ClampMin = "4.0", ClampMax = "60.0"))
	float MissMaxAngleDeg = 16.0f;

	/** Damage multiplier applied to weapon BaseDamage when fired by this AI archetype against the player. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Combat|Accuracy", meta = (ClampMin = "0.1", ClampMax = "3.0"))
	float AIDamageScale = 0.65f;

	// =========================================================================
	// F.E.A.R. Liveliness: Repositioning Fire, Combat Rhythm, Squad & Callouts
	// =========================================================================

	/** If true, this bot returns fire while executing combat Goto maneuvers (MoveToCover, KeepDistance, Flank, Search) whenever it has LOS. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness")
	bool bCanFireWhileRepositioning = true;

	/** Probability [0..1] to open a return-fire burst during each repositioning window when LOS is clear (1.0 at point-blank). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float RepositionFireChance = 0.80f;

	/** Accuracy multiplier applied to HitProbability while firing on the move (0.65 = 65% of standing accuracy). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness", meta = (ClampMin = "0.1", ClampMax = "1.0"))
	float RepositionAccuracyScale = 0.65f;

	/** Minimum shots per tactical return-fire burst while repositioning. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness", meta = (ClampMin = "1", ClampMax = "15"))
	int32 RepositionBurstMin = 2;

	/** Maximum shots per tactical return-fire burst while repositioning. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness", meta = (ClampMin = "1", ClampMax = "20"))
	int32 RepositionBurstMax = 4;

	/** Pause (seconds) between consecutive moving bursts (bypassed at PointBlankRange for immediate defense). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness", meta = (ClampMin = "0.05", ClampMax = "3.0"))
	float RepositionBurstCooldown = 0.65f;

	/** Distance (cm) considered point-blank: bot immediately engages with zero pause and refuses to jog past silently. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness", meta = (ClampMin = "120.0", ClampMax = "800.0"))
	float PointBlankRange = 360.0f;

	/** Seconds after losing LOS during which Suppressors / gunners fire suppressive bursts at LastKnownEnemyLocation. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness", meta = (ClampMin = "0.0", ClampMax = "8.0"))
	float SuppressLastKnownDuration = 2.6f;

	/** Maximum consecutive stationary attack bursts before the bot tactically strafes or repositions (avoids static turret feel). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness", meta = (ClampMin = "1", ClampMax = "8"))
	int32 MaxStationaryBurstsBeforeMove = 2;

	/** If true, bot tracks a virtual magazine (still infinite reserve ammo) so it ducks to cover and reloads naturally in combat. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness")
	bool bEnableCombatReloads = true;

	/** Virtual magazine size before triggering a tactical reload (0 = auto-fallback default 16). Reserve ammo remains infinite. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness", meta = (ClampMin = "0", ClampMax = "200"))
	int32 VirtualMagSize = 16;

	/** Human-like target acquisition delay (seconds) on first contact before opening fire (0 = instant). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Liveliness", meta = (ClampMin = "0.0", ClampMax = "1.5"))
	float InitialReactionDelay = 0.22f;

	/** If true, this bot participates in the global F.E.A.R. Squad Coordinator (shared alerts, Suppressor/Flanker roles, anti-crowding). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Squad")
	bool bEnableSquadCoordination = true;

	/** If true, this bot emits F.E.A.R.-style tactical radio callouts when changing plans/roles ("Flanking!", "Reloading!", "Man down!"). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Squad")
	bool bEnableTacticalCallouts = true;

	/** If true, displays color-coded tactical radio callout subtitles on screen (helpful when custom voice WAVs are not yet assigned). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Squad")
	bool bShowCalloutSubtitles = true;

	/** Minimum seconds between consecutive callouts from this individual bot. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Squad", meta = (ClampMin = "0.5", ClampMax = "15.0"))
	float CalloutCooldown = 3.5f;

	/** Pitch multiplier applied when playing tactical voice/radio cues (gives each archetype a distinct vocal timbre). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Squad", meta = (ClampMin = "0.5", ClampMax = "1.6"))
	float CalloutVoicePitch = 1.0f;

	/** Optional voice/radio sound cues keyed by callout event ("Contact", "Flanking", "Suppressing", "TakingCover", "Flanked", "Reloading", "LostSight", "ManDown", "Retreating", "LowHealth", "PointBlank", "Strafing"). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "GOAP|Tactics|Squad")
	TMap<FName, TObjectPtr<USoundBase>> TacticalCalloutSounds;

	/** Clamps any requested movement speed according to bCanRun and MaxAllowedMoveSpeed. */
	UFUNCTION(BlueprintPure, Category = "GOAP|Movement")
	float ClampPresetMoveSpeed(float DesiredSpeed) const;

	/** Resolves the hit-zone damage multiplier and human-readable zone name ("Head", "Body", "Limb", or custom bone) for BoneName. */
	UFUNCTION(BlueprintPure, Category = "GOAP|HitZones")
	float GetDamageMultiplierForBone(FName BoneName, FName& OutHitZoneName) const;

	/** Returns optional designer-assigned SoundBase for CalloutKey (or nullptr if none assigned). */
	UFUNCTION(BlueprintPure, Category = "GOAP|Tactics|Squad")
	USoundBase* GetCalloutSound(FName CalloutKey) const;

	/**
	 * Rolls against this preset's distance-scaled HitProbability and computes an aim direction and spread cone.
	 * On a hit roll, aims directly at the target within AISpreadAngle; on a miss roll, deliberately offsets
	 * outside the target's angular silhouette (even in confined spaces) so bullets & tracers whiz past naturally.
	 * Returns true if the shot rolled an on-target aim, false if it rolled an intentional miss.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP|Combat|Accuracy")
	bool ComputeAIAimShot(
		const FVector& MuzzleLocation,
		AActor* TargetActor,
		bool bIsInCover,
		FVector& OutAimDirection,
		float& OutSpreadAngleDeg,
		float& OutEffectiveHitProbability
	) const;

	/**
	 * Extended version of ComputeAIAimShot supporting moving-fire accuracy scaling (bIsMoving)
	 * so bots firing while repositioning remain cinematic, responsive, and fair.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP|Combat|Accuracy")
	bool ComputeAIAimShotEx(
		const FVector& MuzzleLocation,
		AActor* TargetActor,
		bool bIsInCover,
		bool bIsMoving,
		FVector& OutAimDirection,
		float& OutSpreadAngleDeg,
		float& OutEffectiveHitProbability
	) const;

	/**
	 * Computes a suppressive aim direction toward a world position (e.g. LastKnownEnemyLocation)
	 * so bots can pin down corners/doorways right after the player breaks line of sight.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP|Combat|Accuracy")
	void ComputeSuppressiveLocationShot(
		const FVector& MuzzleLocation,
		const FVector& TargetLocation,
		FVector& OutAimDirection,
		float& OutSpreadAngleDeg
	) const;
};
