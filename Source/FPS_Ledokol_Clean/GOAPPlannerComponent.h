// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "SmartObjectRuntime.h"
#include "AISquadCoordinatorSubsystem.h"
#include "GOAPAction.h"
#include "GOAPGoal.h"
#include "GOAPPlannerComponent.generated.h"

/**
 * C++ GOAP Planner Component (Layer 3 - Brain).
 * Owns backward A* search from GoalState to CurrentWorldState using Action BaseCost,
 * admissible heuristics, clobber protection, forward plan validation, diagnostics, and backoff.
 *
 * Tactical navigation, Smart Object management, perception/combat traces, and squad coordination
 * are modularized into UAITacticalNavigationLibrary, UAISmartObjectLibrary,
 * UAIPerceptionCombatLibrary, and UAISquadCoordinatorSubsystem; thin Blueprint-compatible
 * forwarding methods remain on this component for backward compatibility.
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

	// =========================================================================
	// Core GOAP Planning, Validation & Diagnostics
	// =========================================================================

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool BuildPlan(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TMap<FGameplayTag, bool>& GoalState,
		const TArray<UGOAPAction*>& AvailableActions,
		TArray<UGOAPAction*>& OutPlan
	);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	UGOAPGoal* EvaluateGoals(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TArray<UGOAPGoal*>& GoalSet
	) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	void GetRankedEligibleGoals(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TArray<UGOAPGoal*>& GoalSet,
		TArray<UGOAPGoal*>& OutRankedGoals
	) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool SelectBestAchievableGoalAndPlan(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TArray<UGOAPGoal*>& GoalSet,
		const TArray<UGOAPAction*>& AvailableActions,
		UGOAPGoal*& OutSelectedGoal,
		TArray<UGOAPAction*>& OutPlan
	);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool ValidatePlan(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TMap<FGameplayTag, bool>& GoalState,
		const TArray<UGOAPAction*>& Plan,
		FString& OutFailureReason
	) const;

	UFUNCTION(BlueprintPure, Category = "GOAP AI")
	bool IsWorldStateSatisfied(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const TMap<FGameplayTag, bool>& RequiredState
	) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool AreActionPreconditionsMet(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const UGOAPAction* Action
	) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool AreActionPreconditionsMetDetailed(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const UGOAPAction* Action,
		FString& OutFailureDetails
	) const;

	UFUNCTION(BlueprintPure, Category = "GOAP AI")
	static FString FormatWorldStateDebugString(const TMap<FGameplayTag, bool>& CurrentWorldState);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	void RecordActionFailure(
		const UGOAPAction* FailedAction,
		const FString& FailureReason,
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		float CooldownSeconds = 3.5f,
		float CostPenalty = 3.0f
	);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	void ClearActionFailurePenalty(FName ActionName);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	void RecordPlanCommitted(
		const UGOAPGoal* SelectedGoal,
		const TArray<UGOAPAction*>& Plan,
		const TMap<FGameplayTag, bool>& CurrentWorldState
	);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	void ApplyActionEffects(
		UPARAM(ref) TMap<FGameplayTag, bool>& CurrentWorldState,
		const UGOAPAction* Action
	);

	UFUNCTION(BlueprintPure, Category = "GOAP AI")
	static FString FormatPlanDebugString(const TArray<UGOAPAction*>& Plan);

	// =========================================================================
	// Thin Forwarding Wrappers -> UAITacticalNavigationLibrary
	// =========================================================================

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

	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool FindTacticalCoverPoint(
		AAIController* AIController,
		AActor* ThreatActor,
		float SearchRadius,
		FVector& OutCoverLocation
	) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FindFlankPosition(
		AAIController* AIController,
		AActor* TargetActor,
		const FVector& LastKnownLocation,
		bool bHasLastKnownLocation,
		float SearchRadius,
		FVector& OutFlankLocation
	) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FindRetreatPosition(
		AAIController* AIController,
		AActor* ThreatActor,
		float PreferredMinRange,
		float PreferredMaxRange,
		float SearchRadius,
		FVector& OutRetreatLocation
	) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FindFlankAdvancePosition(
		AAIController* AIController,
		AActor* TargetActor,
		const FVector& LastKnownLocation,
		bool bHasLastKnownLocation,
		float PreferredMaxRange,
		float SearchRadius,
		FVector& OutFlankLocation
	) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FindSuppressAdvancePosition(
		AAIController* AIController,
		AActor* TargetActor,
		const FVector& LastKnownLocation,
		bool bHasLastKnownLocation,
		float StepDistance,
		FVector& OutAdvanceLocation
	) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FindTacticalStrafePosition(
		AAIController* AIController,
		AActor* TargetActor,
		int32 PreferredSideSign,
		float StrafeDistance,
		FVector& OutStrafeLocation
	) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FindReloadEvadePosition(
		AAIController* AIController,
		AActor* ThreatActor,
		float DesiredDistance,
		FVector& OutMoveLocation
	) const;

	// =========================================================================
	// Thin Forwarding Wrappers -> UAIPerceptionCombatLibrary
	// =========================================================================

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool HasClearLineOfSight(AAIController* AIController, AActor* TargetActor) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool HasClearLineOfSightToLocation(AAIController* AIController, const FVector& TargetLocation) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool IsCoverPositionCompromised(AAIController* AIController, AActor* ThreatActor, float PointBlankRadius) const;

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

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	void ShutdownAndDestroyAIController(AAIController* AIController);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Perception")
	void EnsureHearingSenseConfigured(AAIController* AIController, float HearingRange = 2200.0f);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Perception")
	static void EmitCombatNoise(AActor* NoiseMaker, float Loudness = 1.0f, float MaxRange = 2200.0f);

	// =========================================================================
	// Thin Forwarding Wrappers -> UAISmartObjectLibrary
	// =========================================================================

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP AI|SmartObject")
	bool FindAndClaimNearestSmartObject(
		AAIController* AIController,
		float SearchRadius,
		FGameplayTagQuery ActivityRequirements,
		FSmartObjectClaimHandle& OutClaimHandle,
		FTransform& OutSlotTransform,
		AActor*& OutSmartObjectOwner
	);

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP AI|SmartObject")
	bool FindAndClaimBestSmartObject(
		AAIController* AIController,
		float SearchRadius,
		FGameplayTagQuery ActivityRequirements,
		AActor* ExcludedSmartObjectOwner,
		AActor* ThreatActor,
		float MinPreferredDistFromThreat,
		FSmartObjectClaimHandle& OutClaimHandle,
		FTransform& OutSlotTransform,
		AActor*& OutSmartObjectOwner
	);

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP AI|SmartObject")
	bool ClaimSmartObjectOnActor(
		AAIController* AIController,
		AActor* SmartObjectActor,
		FSmartObjectClaimHandle& OutClaimHandle,
		FTransform& OutSlotTransform
	);

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP AI|SmartObject")
	bool ReleaseSmartObjectClaim(
		AAIController* AIController,
		UPARAM(ref) FSmartObjectClaimHandle& ClaimHandle
	);

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP AI|SmartObject")
	bool AbortAndReleaseSmartObject(
		AAIController* AIController,
		UPARAM(ref) FSmartObjectClaimHandle& ClaimHandle
	);

	UFUNCTION(BlueprintPure, Category = "GOAP AI|SmartObject")
	bool IsSmartObjectClaimValid(
		AAIController* AIController,
		const FSmartObjectClaimHandle& ClaimHandle
	) const;

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP AI|SmartObject")
	bool GetClaimedSmartObjectSlotTransform(
		AAIController* AIController,
		const FSmartObjectClaimHandle& ClaimHandle,
		FTransform& OutSlotTransform
	) const;

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|SmartObject")
	void StopActiveGameplayBehaviors(AActor* Avatar);

	// =========================================================================
	// Thin Forwarding Wrappers -> UAISquadCoordinatorSubsystem
	// =========================================================================

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	void RegisterSquadMember(AAIController* AIController, FName ArchetypeName);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	void UnregisterSquadMember(AAIController* AIController);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	void ReportEnemySpottedToSquad(
		AAIController* Spotter,
		AActor* TargetActor,
		const FVector& EnemyLocation,
		float AlertRadius,
		TArray<AAIController*>& OutAlertedAllies
	);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	void NotifySquadMemberDied(
		AAIController* DeadController,
		float AlertRadius,
		TArray<AAIController*>& OutSurvivingAllies
	);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	EGOAPSquadRole AssignAndGetSquadRole(
		AAIController* AIController,
		AActor* TargetActor,
		FName ArchetypeName,
		int32& OutFlankSign,
		int32& OutActiveSquadSize
	);

	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	bool CanEmitSquadCallout(
		AAIController* AIController,
		float BotCooldownSeconds,
		float GlobalSquadCooldownSeconds
	);

protected:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	struct FGOAPActionFailurePenalty
	{
		double ExpireTime = 0.0;
		float PenaltyCost = 0.0f;
		int32 ConsecutiveFailures = 0;
	};

	TMap<FName, FGOAPActionFailurePenalty> ActiveActionPenalties;
	FString LastCommittedPlanSignature;
	double LastCommittedPlanTime = -100.0;
	int32 ConsecutiveSamePlanCount = 0;
	FName LastFailedActionName = NAME_None;
	FString LastFailureReason;

	double GetDiagnosticTimeSeconds() const;
	float GetActiveActionFailurePenalty(FName ActionName) const;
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
