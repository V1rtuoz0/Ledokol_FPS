// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Animation/AnimMontage.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "GOAPAction.generated.h"

class AAIController;

/**
 * The 3 execution FSM states inspired by F.E.A.R. (Jeff Orkin, GDC 2006).
 */
UENUM(BlueprintType)
enum class EGOAPState : uint8
{
	Goto            UMETA(DisplayName = "Goto (Move)"),
	Animate         UMETA(DisplayName = "Animate (Attack/Reload/Dodge)"),
	UseSmartObject  UMETA(DisplayName = "Use Smart Object")
};

/**
 * Execution payload passed to the StateTree executor for a GOAP action card.
 */
USTRUCT(BlueprintType)
struct FPS_LEDOKOL_CLEAN_API FGOAPActionPayload
{
	GENERATED_BODY()

	/** Optional AnimMontage to play during the Animate state (reload, dodge, grenade, peek-and-fire). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Payload")
	TObjectPtr<UAnimMontage> AnimMontage = nullptr;

	/** Desired stance tag applied to the character / AnimBP (Stance.Standing, Stance.Crouching, Stance.InCover). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Payload")
	FGameplayTag DesiredStanceTag;

	/** Named location key for Goto state (e.g. CoverLocation, EnemyLocation, PatrolLocation). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Payload")
	FName TargetLocationKey = NAME_None;

	/** Optional EQS query to resolve a destination dynamically in Goto state. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Payload")
	TObjectPtr<UEnvQuery> EQSQuery = nullptr;

	/** Whether the AI should fire its weapon while executing this action. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Payload")
	bool bFireWeapon = false;

	/** Number of rounds to fire in a burst when bFireWeapon is true. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Payload", meta = (ClampMin = "0"))
	int32 BurstCount = 0;

	/** Fallback duration (seconds) used in Animate/UseSmartObject when no AnimMontage is assigned. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Payload", meta = (ClampMin = "0.1"))
	float FallbackDuration = 1.0f;
};

/**
 * Optional lightweight Blueprintable object evaluated by the GOAP planner
 * to verify dynamic world conditions (e.g. LineTrace, NavMesh reachability, cooldowns).
 */
UCLASS(Blueprintable, BlueprintType, Abstract)
class FPS_LEDOKOL_CLEAN_API UGOAPProceduralCheck : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Override in Blueprint or C++ to validate dynamic world preconditions before this action is considered in A*.
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "GOAP")
	bool CheckProceduralPrecondition(AAIController* AIController, const TMap<FGameplayTag, bool>& CurrentWorldState) const;

	virtual bool CheckProceduralPrecondition_Implementation(AAIController* AIController, const TMap<FGameplayTag, bool>& CurrentWorldState) const;
};

/**
 * Primary Data Asset representing a single declarative GOAP Action card (UPDA_GOAPAction).
 */
UCLASS(Blueprintable, BlueprintType)
class FPS_LEDOKOL_CLEAN_API UGOAPAction : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** Display / debug name of the action (e.g. ReloadCovered, MoveToCover). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP")
	FName ActionName;

	/** Base A* traversal cost (lower cost = higher preference). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP", meta = (ClampMin = "0.01"))
	float BaseCost = 1.0f;

	/** World state tags that must match before this action can execute. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP")
	TMap<FGameplayTag, bool> Preconditions;

	/** World state tags promised to change upon successful completion of this action. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP")
	TMap<FGameplayTag, bool> Effects;

	/** Target StateTree FSM branch (Goto, Animate, or UseSmartObject). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP")
	EGOAPState TargetFSMState = EGOAPState::Animate;

	/** Legacy/direct montage slot kept for backwards compatibility with existing Blueprints/DataAssets. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Payload")
	TObjectPtr<UAnimMontage> ActionMontage = nullptr;

	/** Structured execution payload consumed by the StateTree executor. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Payload")
	FGOAPActionPayload ActionPayload;

	/** Optional procedural precondition check class evaluated during A* search. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP")
	TSubclassOf<UGOAPProceduralCheck> ProceduralConditionClass;

	/** Returns ActionPayload.AnimMontage if set, otherwise falls back to legacy ActionMontage. */
	UFUNCTION(BlueprintPure, Category = "GOAP")
	UAnimMontage* GetEffectiveMontage() const;
};
