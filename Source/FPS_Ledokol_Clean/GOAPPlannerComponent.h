// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "SmartObjectRuntime.h"
#include "GOAPAction.h"
#include "GOAPGoal.h"
#include "GOAPPlannerComponent.generated.h"

/**
 * Dynamic tactical squad roles assigned by the F.E.A.R.-style Global Squad Coordinator.
 */
UENUM(BlueprintType)
enum class EGOAPSquadRole : uint8
{
	None         UMETA(DisplayName = "None"),
	Suppressor   UMETA(DisplayName = "Suppressor (Pin Target)"),
	FlankerLeft  UMETA(DisplayName = "Flanker Left"),
	FlankerRight UMETA(DisplayName = "Flanker Right"),
	Assault      UMETA(DisplayName = "Assault")
};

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
	 * Detailed precondition check that outputs the exact unmet world-state tags (expected vs actual)
	 * or failed ProceduralConditionClass name, and logs a diagnostic warning when preconditions fail.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	bool AreActionPreconditionsMetDetailed(
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		const UGOAPAction* Action,
		FString& OutFailureDetails
	) const;

	/**
	 * Formats all currently-true WorldState tags into a compact debug string for GOAP logging.
	 */
	UFUNCTION(BlueprintPure, Category = "GOAP AI")
	static FString FormatWorldStateDebugString(const TMap<FGameplayTag, bool>& CurrentWorldState);

	/**
	 * Records an action failure reason and applies a temporary A* cost penalty to FailedAction
	 * so the planner avoids blindly looping on the exact same failing plan.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	void RecordActionFailure(
		const UGOAPAction* FailedAction,
		const FString& FailureReason,
		const TMap<FGameplayTag, bool>& CurrentWorldState,
		float CooldownSeconds = 3.5f,
		float CostPenalty = 3.0f
	);

	/**
	 * Clears any active temporary failure penalty for ActionName (call when the action succeeds).
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	void ClearActionFailurePenalty(FName ActionName);

	/**
	 * Records a newly committed plan signature and logs diagnostics whenever an identical plan
	 * is rebuilt consecutively after a failure.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI")
	void RecordPlanCommitted(
		const UGOAPGoal* SelectedGoal,
		const TArray<UGOAPAction*>& Plan,
		const TMap<FGameplayTag, bool>& CurrentWorldState
	);

	/**
	 * Finds a short lateral/backpedal NavMesh point (200-420 cm) so a bot can keep moving
	 * while reloading on the move instead of standing frozen or looping back to distant cover.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FindReloadEvadePosition(
		AAIController* AIController,
		AActor* ThreatActor,
		float DesiredDistance,
		FVector& OutMoveLocation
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
	 * Finds a reachable NavMesh retreat position that increases distance from ThreatActor (used by Rifleman KeepDistance).
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FindRetreatPosition(
		AAIController* AIController,
		AActor* ThreatActor,
		float PreferredMinRange,
		float PreferredMaxRange,
		float SearchRadius,
		FVector& OutRetreatLocation
	) const;

	/**
	 * Finds a reachable lateral flanking position that closes distance toward TargetActor while avoiding
	 * the player's direct forward engagement cone (used by Shotgun_Rush FlankAdvance).
	 */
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

	/**
	 * Finds a steady forward advancing position with a clear firing lane toward TargetActor
	 * (used by Machine_Gunner SuppressAdvance).
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FindSuppressAdvancePosition(
		AAIController* AIController,
		AActor* TargetActor,
		const FVector& LastKnownLocation,
		bool bHasLastKnownLocation,
		float StepDistance,
		FVector& OutAdvanceLocation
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
	 * along with clearing all timers, latent actions, active Smart Object behaviors, perception stimuli, and brain logic.)
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	void ShutdownAndDestroyAIController(AAIController* AIController);

	/**
	 * Queries Unreal Engine's USmartObjectSubsystem around the AI pawn for the nearest free Smart Object slot
	 * supporting GameplayBehaviorSmartObjectBehaviorDefinition (and optional ActivityRequirements),
	 * claims it, and outputs its official FSmartObjectClaimHandle, world slot Transform, and owning Actor.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP AI|SmartObject")
	bool FindAndClaimNearestSmartObject(
		AAIController* AIController,
		float SearchRadius,
		FGameplayTagQuery ActivityRequirements,
		FSmartObjectClaimHandle& OutClaimHandle,
		FTransform& OutSlotTransform,
		AActor*& OutSmartObjectOwner
	);

	/**
	 * Queries USmartObjectSubsystem for the best free Smart Object slot while avoiding ExcludedSmartObjectOwner
	 * (prevents bots from immediately re-sticking to the same cover after finishing a low-cover cycle)
	 * and optionally preferring cover at least MinPreferredDistFromThreat away from ThreatActor.
	 */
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

	/**
	 * Finds and claims the nearest free Smart Object slot on a specific scene Actor carrying a USmartObjectComponent.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP AI|SmartObject")
	bool ClaimSmartObjectOnActor(
		AAIController* AIController,
		AActor* SmartObjectActor,
		FSmartObjectClaimHandle& OutClaimHandle,
		FTransform& OutSlotTransform
	);

	/**
	 * Releases a claimed or occupied Smart Object slot back to USmartObjectSubsystem and invalidates ClaimHandle.
	 * Verifies that the slot is still Claimed/Occupied and owned by this bot before calling MarkSlotAsFree().
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP AI|SmartObject")
	bool ReleaseSmartObjectClaim(
		AAIController* AIController,
		UPARAM(ref) FSmartObjectClaimHandle& ClaimHandle
	);

	/**
	 * Atomically invalidates ClaimHandle, aborts active GameplayBehaviors on the controlled pawn,
	 * and releases the Smart Object slot ONLY if the task did not already free it (prevents double-release
	 * on cancel, bot death, and level teardown).
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP AI|SmartObject")
	bool AbortAndReleaseSmartObject(
		AAIController* AIController,
		UPARAM(ref) FSmartObjectClaimHandle& ClaimHandle
	);

	/**
	 * Returns true if ClaimHandle is valid, the slot is still Claimed/Occupied (not Free),
	 * and it is owned by AIController's controlled pawn inside USmartObjectSubsystem.
	 */
	UFUNCTION(BlueprintPure, Category = "GOAP AI|SmartObject")
	bool IsSmartObjectClaimValid(
		AAIController* AIController,
		const FSmartObjectClaimHandle& ClaimHandle
	) const;

	/**
	 * Returns the world transform (normalized to unit scale) of the claimed Smart Object slot.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "GOAP AI|SmartObject")
	bool GetClaimedSmartObjectSlotTransform(
		AAIController* AIController,
		const FSmartObjectClaimHandle& ClaimHandle,
		FTransform& OutSlotTransform
	) const;

	/**
	 * Immediately stops/aborts all running GameplayBehaviors on Avatar (used on abort or death).
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|SmartObject")
	void StopActiveGameplayBehaviors(AActor* Avatar);

	// =========================================================================
	// F.E.A.R. Global Squad Coordinator, Liveliness & Dynamic Awareness
	// =========================================================================

	/** Registers this AIController in the world's global F.E.A.R. Squad Coordinator. */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	void RegisterSquadMember(AAIController* AIController, FName ArchetypeName);

	/** Removes this AIController from the world's global Squad Coordinator (auto-called on death). */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	void UnregisterSquadMember(AAIController* AIController);

	/**
	 * Propagates enemy contact to all nearby living squadmates within AlertRadius so allies
	 * immediately respond to spotting/gunfire instead of standing idle until direct sight triggers.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	void ReportEnemySpottedToSquad(
		AAIController* Spotter,
		AActor* TargetActor,
		const FVector& EnemyLocation,
		float AlertRadius,
		TArray<AAIController*>& OutAlertedAllies
	);

	/**
	 * Notifies nearby surviving squadmates when a bot dies and immediately triggers squad role rebalance.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	void NotifySquadMemberDied(
		AAIController* DeadController,
		float AlertRadius,
		TArray<AAIController*>& OutSurvivingAllies
	);

	/**
	 * Dynamically assigns and returns this bot's tactical squad role (Suppressor vs FlankerLeft vs FlankerRight)
	 * among nearby active combatants so teammates pin and pincer the player instead of clumping together.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	EGOAPSquadRole AssignAndGetSquadRole(
		AAIController* AIController,
		AActor* TargetActor,
		FName ArchetypeName,
		int32& OutFlankSign,
		int32& OutActiveSquadSize
	);

	/**
	 * Anti-overlap radio chatter throttle (per Jeff Orkin's F.E.A.R. dialogue manager):
	 * enforces both per-bot and squad-wide cooldowns so bots never talk over each other simultaneously.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Squad")
	bool CanEmitSquadCallout(
		AAIController* AIController,
		float BotCooldownSeconds,
		float GlobalSquadCooldownSeconds
	);

	/**
	 * Returns true if the bot's current cover position is compromised (enemy has clear unobstructed LOS
	 * directly onto the bot or rushed inside PointBlankRadius), prompting immediate F.E.A.R. mid-plan relocation.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool IsCoverPositionCompromised(
		AAIController* AIController,
		AActor* ThreatActor,
		float PointBlankRadius
	) const;

	/**
	 * Checks whether the controlled pawn has an unobstructed firing lane to an arbitrary world location
	 * (used for firing suppressive bursts at LastKnownEnemyLocation right after the player ducks behind cover).
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool HasClearLineOfSightToLocation(
		AAIController* AIController,
		const FVector& TargetLocation
	) const;

	/**
	 * Finds a short lateral combat-strafe NavMesh point (220-420 cm) that keeps clear LOS to TargetActor,
	 * respects squadmate spacing, and prevents bots from standing like frozen turrets during firefights.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Combat")
	bool FindTacticalStrafePosition(
		AAIController* AIController,
		AActor* TargetActor,
		int32 PreferredSideSign,
		float StrafeDistance,
		FVector& OutStrafeLocation
	) const;

	/**
	 * Ensures UAISenseConfig_Hearing is configured on AIController's AIPerceptionComponent so bots react
	 * naturally to player gunfire and combat noise nearby.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Perception")
	void EnsureHearingSenseConfigured(AAIController* AIController, float HearingRange = 2200.0f);

	/**
	 * Reports a combat gunshot/noise event to UE5's UAISense_Hearing system.
	 */
	UFUNCTION(BlueprintCallable, Category = "GOAP AI|Perception")
	static void EmitCombatNoise(AActor* NoiseMaker, float Loudness = 1.0f, float MaxRange = 2200.0f);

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
	bool IsClaimStillActiveAndOwned(const AAIController* AIController, const FSmartObjectClaimHandle& ClaimHandle) const;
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
