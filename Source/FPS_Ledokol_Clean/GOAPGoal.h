// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "GOAPGoal.generated.h"

/**
 * Primary Data Asset representing a GOAP Goal (UPDA_GOAPGoal).
 * Defines priority, activation conditions against CurrentWorldState, and desired GoalState.
 */
UCLASS(Blueprintable, BlueprintType)
class FPS_LEDOKOL_CLEAN_API UGOAPGoal : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** Debug / display name of this goal (e.g. Goal_KillEnemy, Goal_Survive, Goal_Patrol). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Goal")
	FName GoalName;

	/** Higher priority goals preempt lower priority goals (e.g. Survive=100, KillEnemy=50, Patrol=10). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Goal")
	int32 Priority = 10;

	/**
	 * World state facts required for this goal to be eligible for selection.
	 * Empty map means the goal is always eligible (e.g. Patrol).
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Goal")
	TMap<FGameplayTag, bool> ActivationConditions;

	/** Desired world state tags that the GOAP A* planner will try to achieve. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GOAP|Goal")
	TMap<FGameplayTag, bool> GoalState;
};
