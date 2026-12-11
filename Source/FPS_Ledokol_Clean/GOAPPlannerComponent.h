// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "GOAPAction.h"
#include "GOAPGoal.h"
#include "GOAPPlannerComponent.generated.h"

/**
 * C++ GOAP Planner Component (Layer 3 - Brain).
 * Implements backward A* search from GoalState to CurrentWorldState using Action BaseCost
 * and optional procedural precondition checks.
 */
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class FPS_LEDOKOL_CLEAN_API UGOAPPlannerComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UGOAPPlannerComponent();

	/** Maximum A* node expansions before aborting search (prevents runaway loops). */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "GOAP AI", meta = (ClampMin = "16", ClampMax = "4096"))
	int32 MaxSearchIterations = 256;

	/**
	 * Builds the lowest-cost ordered action plan from CurrentWorldState to GoalState using backward A*.
	 * Returns true if a valid plan was found (OutPlan is ordered from first action to last).
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool BuildPlan(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TMap<FGameplayTag, bool>& GoalState,
		const TArray<UGOAPAction*>& AvailableActions,
		TArray<UGOAPAction*>& OutPlan
	);

	/**
	 * Selects the highest-priority goal from GoalSet whose ActivationConditions match CurrentWorldState
	 * and whose GoalState is not already satisfied.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	UGOAPGoal* EvaluateGoals(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TArray<UGOAPGoal*>& GoalSet
	) const;

	/**
	 * Returns all eligible (activated and not yet satisfied) goals sorted by descending Priority.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	void GetRankedEligibleGoals(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TArray<UGOAPGoal*>& GoalSet,
		TArray<UGOAPGoal*>& OutRankedGoals
	) const;

	/**
	 * Evaluates eligible goals in descending priority order and returns the highest-priority goal
	 * for which a valid, forward-verified action plan actually exists.
	 * Automatically falls back to lower-priority achievable goals when a higher-priority goal has no valid plan.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool SelectBestAchievableGoalAndPlan(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TArray<UGOAPGoal*>& GoalSet,
		const TArray<UGOAPAction*>& AvailableActions,
		UGOAPGoal*& OutSelectedGoal,
		TArray<UGOAPAction*>& OutPlan
	);

	/**
	 * Forward-simulates Plan from CurrentWorldState, verifying that every action's preconditions
	 * (and procedural checks) hold immediately before execution and that the resulting state satisfies GoalState.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool ValidatePlan(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TMap<FGameplayTag, bool>& GoalState,
		const TArray<UGOAPAction*>& Plan,
		FString& OutFailureReason
	) const;

	/**
	 * Checks whether all key-value pairs in RequiredState match CurrentWorldState.
	 * Missing keys in CurrentWorldState are treated as false.
	 */
	UFUNCTION(BlueprintPure, Category = "GOAP AI")
	bool IsWorldStateSatisfied(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TMap<FGameplayTag, bool>& RequiredState
	) const;

	/**
	 * Checks whether an action's Preconditions (and optional ProceduralConditionClass) are currently satisfied.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool AreActionPreconditionsMet(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const UGOAPAction* Action
	) const;

	/**
	 * Applies an action's Effects into CurrentWorldState after the action succeeds.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	void ApplyActionEffects(
		UPARAM(ref) TMap<FGameplayTag, bool>& CurrentWorldState,
		const UGOAPAction* Action
	);

	/**
	 * Formats an action plan as a readable string (e.g. "MoveToCover -> ReloadCovered -> AttackFromCover").
	 */
	UFUNCTION(BlueprintPure, Category = "GOAP AI")
	static FString FormatPlanDebugString(const TArray<UGOAPAction*>& Plan);

	/**
	 * Resolves a valid NavMesh world destination for a Goto action based on ActionPayload.TargetLocationKey
	 * ("PatrolLocation", "CoverLocation", "FlankLocation", "LastKnownLocation", "EnemyLocation").
	 * Returns false if no valid destination exists so the AI never falls back to (0, 0, 0).
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool ResolveActionDestination(
		AAIController* AIController,
		const UGOAPAction* Action,
		const FVector& SavedCoverLocation,
		bool bHasValidCoverLocation,
		AActor* TargetActor,
		const FVector& LastKnownEnemyLocation,
		bool bHasLastKnownLocation,
		float PatrolRadius,
		FVector& OutDestination
	) const;

	/**
	 * Samples reachable NavMesh points around the AI and selects the best position occluded
	 * from ThreatActor by world geometry (walls/obstacles). Used as a tactical cover finder
	 * or fallback when EQS_FindCover returns no items.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool FindTacticalCoverPoint(
		AAIController* AIController,
		AActor* ThreatActor,
		float SearchRadius,
		FVector& OutCoverLocation
	) const;

	/**
	 * Checks whether the controlled pawn currently has an unobstructed visibility line of sight to TargetActor.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool HasClearLineOfSight(
		AAIController* AIController,
		AActor* TargetActor
	) const;

	/**
	 * Finds a tactical flanking / pursuit NavMesh position around obstacles that regains clear line of sight
	 * to TargetActor (or advances on LastKnownLocation when target is fully hidden).
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FindFlankPosition(
		AAIController* AIController,
		AActor* TargetActor,
		const FVector& LastKnownLocation,
		bool bHasLastKnownLocation,
		float SearchRadius,
		FVector& OutFlankLocation
	) const;

	/**
	 * Fires a single line-trace shot from the AI pawn toward TargetActor with random angular cone spread
	 * (allowing realistic misses). Applies damage via UGameplayStatics::ApplyDamage ONLY when the trace
	 * actually hits an actor (reusing the character's existing EventAnyDamage logic).
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FireLineTraceShot(
		AAIController* AIController,
		AActor* TargetActor,
		float SpreadHalfAngleDeg,
		float BulletDamage,
		float MaxRange,
		bool bDrawDebugTrace,
		FVector& OutImpactPoint
	) const;

	/**
	 * Completely shuts down and destroys an AIController from C++ when its pawn dies.
	 * (Blueprint's DestroyActor / AController::K2_DestroyActor is an intentional engine no-op,
	 * so C++ Destroy() is required to actually remove the dead AIController from the scene,
	 * along with clearing all timers, latent actions, perception stimuli, and brain logic.)
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	void ShutdownAndDestroyAIController(AAIController* AIController);

private:
	static bool DoesWorldStateMatchEntry(const TMap<FGameplayTag, bool>& WorldState, const FGameplayTag& Tag, bool ExpectedValue);
	static FString MakeStateKey(const TMap<FGameplayTag, bool>& State);
	static FString MakeFactKey(const FGameplayTag& Tag, bool Value);
	static bool ComputeAdmissibleHeuristic(
		const TMap<FGameplayTag, bool>& RequiredConditions,
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TMap<FString, float>& MinCostPerFact,
		float MinActionCost,
		int32 MaxEffectsPerAction,
		float& OutHCost
	);
	bool PassesProceduralCheck(const UGOAPAction* Action, const TMap<FGameplayTag, bool>& CurrentWorldState) const;
};
