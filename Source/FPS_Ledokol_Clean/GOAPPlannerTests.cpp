// Automated unit tests for UGOAPPlannerComponent (regression correctness, admissible A* optimality,
// fallback goal selection, and forward plan validation).

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "GOAPPlannerComponent.h"
#include "AIAgentPreset.h"
#include "GOAPAction.h"
#include "GOAPGoal.h"
#include "GameplayTagContainer.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace GOAPPlannerTestHelpers
{
	static FGameplayTag Tag(const TCHAR* TagName)
	{
		return FGameplayTag::RequestGameplayTag(FName(TagName), /*ErrorIfNotFound=*/false);
	}

	static UGOAPAction* MakeAction(
		const TCHAR* Name,
		float BaseCost,
		const TMap<FGameplayTag, bool>& Preconditions,
		const TMap<FGameplayTag, bool>& Effects)
	{
		UGOAPAction* Action = NewObject<UGOAPAction>(GetTransientPackage());
		Action->ActionName = FName(Name);
		Action->BaseCost = BaseCost;
		Action->Preconditions = Preconditions;
		Action->Effects = Effects;
		return Action;
	}

	static UGOAPGoal* MakeGoal(
		const TCHAR* Name,
		int32 Priority,
		const TMap<FGameplayTag, bool>& ActivationConditions,
		const TMap<FGameplayTag, bool>& GoalState)
	{
		UGOAPGoal* Goal = NewObject<UGOAPGoal>(GetTransientPackage());
		Goal->GoalName = FName(Name);
		Goal->Priority = Priority;
		Goal->ActivationConditions = ActivationConditions;
		Goal->GoalState = GoalState;
		return Goal;
	}

	static float ComputePlanCost(const TArray<UGOAPAction*>& Plan)
	{
		float Total = 0.0f;
		for (const UGOAPAction* Action : Plan)
		{
			if (IsValid(Action))
			{
				Total += FMath::Max(0.01f, Action->BaseCost);
			}
		}
		return Total;
	}
}

// =============================================================================
// Test 1: Precondition Clobber Protection (actual project scenario!)
// Bot is already InCover=true, WeaponLoaded=true, InCombat=true, HasLineOfSight=false.
// FlankEnemy sets {HasLineOfSight=true, InCover=false}.
// Old planner dropped InCover=true early and returned unexecutable [FlankEnemy -> AttackFromCover].
// Fixed planner must reject that and return executable [FlankEnemy -> AttackStanding].
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGOAPTest_ClobberAvoidsUnexecutablePlan,
	"FPS_Ledokol_Clean.GOAP.ClobberProtection_AvoidsUnexecutablePlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGOAPTest_ClobberAvoidsUnexecutablePlan::RunTest(const FString& Parameters)
{
	using namespace GOAPPlannerTestHelpers;

	const FGameplayTag T_InCombat = Tag(TEXT("World.InCombat"));
	const FGameplayTag T_InCover = Tag(TEXT("World.InCover"));
	const FGameplayTag T_HasLOS = Tag(TEXT("World.HasLineOfSight"));
	const FGameplayTag T_Loaded = Tag(TEXT("World.WeaponLoaded"));
	const FGameplayTag T_TargetDead = Tag(TEXT("World.TargetDead"));

	UGOAPPlannerComponent* Planner = NewObject<UGOAPPlannerComponent>(GetTransientPackage());

	TMap<FGameplayTag, bool> WorldState = {
		{ T_InCombat, true },
		{ T_InCover, true },
		{ T_Loaded, true },
		{ T_HasLOS, false },
		{ T_TargetDead, false }
	};
	TMap<FGameplayTag, bool> GoalState = {
		{ T_TargetDead, true }
	};

	UGOAPAction* AttackFromCover = MakeAction(
		TEXT("AttackFromCover"), 1.0f,
		{ { T_Loaded, true }, { T_InCover, true }, { T_HasLOS, true } },
		{ { T_TargetDead, true } });
	UGOAPAction* AttackStanding = MakeAction(
		TEXT("AttackStanding"), 2.5f,
		{ { T_Loaded, true }, { T_HasLOS, true } },
		{ { T_TargetDead, true } });
	UGOAPAction* FlankEnemy = MakeAction(
		TEXT("FlankEnemy"), 1.5f,
		{ { T_InCombat, true } },
		{ { T_HasLOS, true }, { T_InCover, false } });

	TArray<UGOAPAction*> Plan;
	const bool bFound = Planner->BuildPlan(WorldState, GoalState, { AttackFromCover, AttackStanding, FlankEnemy }, Plan);
	TestTrue(TEXT("Should find a valid plan"), bFound);
	TestEqual(TEXT("Plan should have 2 actions"), Plan.Num(), 2);
	if (Plan.Num() == 2)
	{
		TestEqual(TEXT("Step 0 must be FlankEnemy"), Plan[0]->ActionName, FName(TEXT("FlankEnemy")));
		TestEqual(TEXT("Step 1 must be AttackStanding (not AttackFromCover)"), Plan[1]->ActionName, FName(TEXT("AttackStanding")));
	}

	FString FailureReason;
	TestTrue(TEXT("Returned plan must pass forward ValidatePlan"), Planner->ValidatePlan(WorldState, GoalState, Plan, FailureReason));
	return true;
}

// =============================================================================
// Test 2: Re-establishing a Clobbered Precondition
// Same setup WITHOUT AttackStanding, WITH MoveToCover (HasCoverNearby=true).
// Planner must discover valid 3-step plan: [FlankEnemy -> MoveToCover -> AttackFromCover].
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGOAPTest_ClobberReestablishPrecondition,
	"FPS_Ledokol_Clean.GOAP.ClobberProtection_ReestablishesClobberedPrecondition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGOAPTest_ClobberReestablishPrecondition::RunTest(const FString& Parameters)
{
	using namespace GOAPPlannerTestHelpers;

	const FGameplayTag T_InCombat = Tag(TEXT("World.InCombat"));
	const FGameplayTag T_InCover = Tag(TEXT("World.InCover"));
	const FGameplayTag T_HasCoverNearby = Tag(TEXT("World.HasCoverNearby"));
	const FGameplayTag T_HasLOS = Tag(TEXT("World.HasLineOfSight"));
	const FGameplayTag T_Loaded = Tag(TEXT("World.WeaponLoaded"));
	const FGameplayTag T_TargetDead = Tag(TEXT("World.TargetDead"));

	UGOAPPlannerComponent* Planner = NewObject<UGOAPPlannerComponent>(GetTransientPackage());

	TMap<FGameplayTag, bool> WorldState = {
		{ T_InCombat, true },
		{ T_InCover, true },
		{ T_HasCoverNearby, true },
		{ T_Loaded, true },
		{ T_HasLOS, false }
	};
	TMap<FGameplayTag, bool> GoalState = {
		{ T_TargetDead, true }
	};

	UGOAPAction* AttackFromCover = MakeAction(
		TEXT("AttackFromCover"), 1.0f,
		{ { T_Loaded, true }, { T_InCover, true }, { T_HasLOS, true } },
		{ { T_TargetDead, true } });
	UGOAPAction* MoveToCover = MakeAction(
		TEXT("MoveToCover"), 2.0f,
		{ { T_HasCoverNearby, true } },
		{ { T_InCover, true } });
	UGOAPAction* FlankEnemy = MakeAction(
		TEXT("FlankEnemy"), 1.5f,
		{ { T_InCombat, true } },
		{ { T_HasLOS, true }, { T_InCover, false } });

	TArray<UGOAPAction*> Plan;
	const bool bFound = Planner->BuildPlan(WorldState, GoalState, { AttackFromCover, MoveToCover, FlankEnemy }, Plan);
	TestTrue(TEXT("Should find 3-step repair plan"), bFound);
	TestEqual(TEXT("Plan should have 3 actions"), Plan.Num(), 3);
	if (Plan.Num() == 3)
	{
		TestEqual(TEXT("Step 0 must be FlankEnemy"), Plan[0]->ActionName, FName(TEXT("FlankEnemy")));
		TestEqual(TEXT("Step 1 must be MoveToCover"), Plan[1]->ActionName, FName(TEXT("MoveToCover")));
		TestEqual(TEXT("Step 2 must be AttackFromCover"), Plan[2]->ActionName, FName(TEXT("AttackFromCover")));
	}

	FString FailureReason;
	TestTrue(TEXT("3-step repair plan must pass forward ValidatePlan"), Planner->ValidatePlan(WorldState, GoalState, Plan, FailureReason));
	return true;
}

// =============================================================================
// Test 3: Preserving Already-Satisfied Goal Conditions
// Goal requires {HasLineOfSight=true, InCover=true}, with InCover already true initially.
// Cheap FlankEnemy clobbers InCover=false; SafePeek keeps InCover=true.
// Planner must preserve InCover=true in final state!
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGOAPTest_GoalConditionPreserved,
	"FPS_Ledokol_Clean.GOAP.ClobberProtection_PreservesAlreadySatisfiedGoalCondition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGOAPTest_GoalConditionPreserved::RunTest(const FString& Parameters)
{
	using namespace GOAPPlannerTestHelpers;

	const FGameplayTag T_InCombat = Tag(TEXT("World.InCombat"));
	const FGameplayTag T_InCover = Tag(TEXT("World.InCover"));
	const FGameplayTag T_HasLOS = Tag(TEXT("World.HasLineOfSight"));

	UGOAPPlannerComponent* Planner = NewObject<UGOAPPlannerComponent>(GetTransientPackage());

	TMap<FGameplayTag, bool> WorldState = {
		{ T_InCombat, true },
		{ T_InCover, true },
		{ T_HasLOS, false }
	};
	TMap<FGameplayTag, bool> GoalState = {
		{ T_HasLOS, true },
		{ T_InCover, true }
	};

	UGOAPAction* ClobberingFlank = MakeAction(
		TEXT("ClobberingFlank"), 1.0f,
		{ { T_InCombat, true } },
		{ { T_HasLOS, true }, { T_InCover, false } });
	UGOAPAction* SafePeek = MakeAction(
		TEXT("SafePeek"), 3.0f,
		{ { T_InCover, true } },
		{ { T_HasLOS, true } });

	TArray<UGOAPAction*> Plan;
	const bool bFound = Planner->BuildPlan(WorldState, GoalState, { ClobberingFlank, SafePeek }, Plan);
	TestTrue(TEXT("Should find plan preserving InCover=true"), bFound);
	TestEqual(TEXT("Plan should select SafePeek only"), Plan.Num(), 1);
	if (Plan.Num() == 1)
	{
		TestEqual(TEXT("Action must be SafePeek"), Plan[0]->ActionName, FName(TEXT("SafePeek")));
	}

	FString FailureReason;
	TestTrue(TEXT("Plan must satisfy full multi-tag GoalState"), Planner->ValidatePlan(WorldState, GoalState, Plan, FailureReason));
	return true;
}

// =============================================================================
// Test 4: Admissible Heuristic Optimality (actions with BaseCost < 1.0 and multi-effects)
// Old heuristic H = UnsatisfiedConditions.Num() overestimated h* and returned suboptimal 1.8 plan
// instead of optimal 1.5 plan [QuickPrep (0.5) -> MultiStep (1.0)].
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGOAPTest_AdmissibleHeuristicOptimality,
	"FPS_Ledokol_Clean.GOAP.AdmissibleHeuristic_FindsMinimumCostPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGOAPTest_AdmissibleHeuristicOptimality::RunTest(const FString& Parameters)
{
	using namespace GOAPPlannerTestHelpers;

	const FGameplayTag T_InCover = Tag(TEXT("World.InCover"));
	const FGameplayTag T_InSafe = Tag(TEXT("World.InSafePosition"));
	const FGameplayTag T_HasCover = Tag(TEXT("World.HasCoverNearby"));
	const FGameplayTag T_SeesEnemy = Tag(TEXT("World.SeesEnemy"));

	UGOAPPlannerComponent* Planner = NewObject<UGOAPPlannerComponent>(GetTransientPackage());

	TMap<FGameplayTag, bool> WorldState = {
		{ T_InCover, false },
		{ T_InSafe, false },
		{ T_HasCover, false },
		{ T_SeesEnemy, false }
	};
	TMap<FGameplayTag, bool> GoalState = {
		{ T_InCover, true },
		{ T_InSafe, true }
	};

	// Optimal 2-step chain: total cost = 0.2 + 0.3 + 1.0 = 1.5 (multi-effect final step + fractional costs)
	UGOAPAction* SpotCover = MakeAction(TEXT("SpotCover"), 0.2f, {}, { { T_SeesEnemy, true } });
	UGOAPAction* MarkCover = MakeAction(TEXT("MarkCover"), 0.3f, { { T_SeesEnemy, true } }, { { T_HasCover, true } });
	UGOAPAction* DiveToCover = MakeAction(TEXT("DiveToCover"), 1.0f, { { T_HasCover, true } }, { { T_InCover, true }, { T_InSafe, true } });

	// Suboptimal 1-step shortcut: total cost = 1.8
	UGOAPAction* ExpensiveDirect = MakeAction(TEXT("ExpensiveDirect"), 1.8f, {}, { { T_InCover, true }, { T_InSafe, true } });

	TArray<UGOAPAction*> Plan;
	const bool bFound = Planner->BuildPlan(WorldState, GoalState, { ExpensiveDirect, DiveToCover, MarkCover, SpotCover }, Plan);
	TestTrue(TEXT("Should find optimal plan"), bFound);
	TestTrue(TEXT("Optimal plan total cost must be 1.5 (not suboptimal 1.8)"),
		FMath::IsNearlyEqual(ComputePlanCost(Plan), 1.5f, 0.01f));
	TestEqual(TEXT("Optimal plan should have 3 actions"), Plan.Num(), 3);

	FString FailureReason;
	TestTrue(TEXT("Optimal plan must pass ValidatePlan"), Planner->ValidatePlan(WorldState, GoalState, Plan, FailureReason));
	return true;
}

// =============================================================================
// Test 5: Fallback Goal Selection
// High-priority Goal_Survive (Priority 100) is activated (InDanger=true) but UNACHIEVABLE
// because HasCoverNearby=false. Planner must fall back to Goal_KillEnemy (Priority 50).
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGOAPTest_FallbackGoalSelection,
	"FPS_Ledokol_Clean.GOAP.FallbackGoalSelection_SkipsUnachievableHigherPriorityGoal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGOAPTest_FallbackGoalSelection::RunTest(const FString& Parameters)
{
	using namespace GOAPPlannerTestHelpers;

	const FGameplayTag T_InDanger = Tag(TEXT("World.InDanger"));
	const FGameplayTag T_InSafe = Tag(TEXT("World.InSafePosition"));
	const FGameplayTag T_HasCover = Tag(TEXT("World.HasCoverNearby"));
	const FGameplayTag T_InCombat = Tag(TEXT("World.InCombat"));
	const FGameplayTag T_HasLOS = Tag(TEXT("World.HasLineOfSight"));
	const FGameplayTag T_Loaded = Tag(TEXT("World.WeaponLoaded"));
	const FGameplayTag T_TargetDead = Tag(TEXT("World.TargetDead"));
	const FGameplayTag T_Patrolled = Tag(TEXT("Area.Patrolled"));

	UGOAPPlannerComponent* Planner = NewObject<UGOAPPlannerComponent>(GetTransientPackage());

	TMap<FGameplayTag, bool> WorldState = {
		{ T_InDanger, true },
		{ T_HasCover, false },
		{ T_InCombat, true },
		{ T_HasLOS, true },
		{ T_Loaded, true }
	};

	UGOAPGoal* GoalSurvive = MakeGoal(TEXT("Goal_Survive"), 100, { { T_InDanger, true } }, { { T_InSafe, true } });
	UGOAPGoal* GoalKill = MakeGoal(TEXT("Goal_KillEnemy"), 50, { { T_InCombat, true } }, { { T_TargetDead, true } });
	UGOAPGoal* GoalPatrol = MakeGoal(TEXT("Goal_Patrol"), 10, { { T_InCombat, false } }, { { T_Patrolled, true } });

	UGOAPAction* MoveToCover = MakeAction(TEXT("MoveToCover"), 2.0f, { { T_HasCover, true } }, { { T_InSafe, true } });
	UGOAPAction* AttackStanding = MakeAction(TEXT("AttackStanding"), 2.5f, { { T_Loaded, true }, { T_HasLOS, true } }, { { T_TargetDead, true } });
	UGOAPAction* PatrolArea = MakeAction(TEXT("PatrolArea"), 1.0f, {}, { { T_Patrolled, true } });

	UGOAPGoal* SelectedGoal = nullptr;
	TArray<UGOAPAction*> Plan;
	const bool bFound = Planner->SelectBestAchievableGoalAndPlan(
		WorldState,
		{ GoalSurvive, GoalKill, GoalPatrol },
		{ MoveToCover, AttackStanding, PatrolArea },
		SelectedGoal,
		Plan);

	TestTrue(TEXT("Should find fallback achievable goal and plan"), bFound);
	TestNotNull(TEXT("SelectedGoal must be valid"), SelectedGoal);
	if (SelectedGoal)
	{
		TestEqual(TEXT("Must fall back from Goal_Survive to Goal_KillEnemy"), SelectedGoal->GoalName, FName(TEXT("Goal_KillEnemy")));
	}
	TestEqual(TEXT("Fallback plan must have 1 action"), Plan.Num(), 1);
	if (Plan.Num() == 1)
	{
		TestEqual(TEXT("Fallback action must be AttackStanding"), Plan[0]->ActionName, FName(TEXT("AttackStanding")));
	}
	return true;
}

// =============================================================================
// Test 6: Plan Validation catches bad plans & approves good plans
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGOAPTest_PlanValidation,
	"FPS_Ledokol_Clean.GOAP.PlanValidation_AcceptsValidAndRejectsInvalidPlans",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGOAPTest_PlanValidation::RunTest(const FString& Parameters)
{
	using namespace GOAPPlannerTestHelpers;

	const FGameplayTag T_InCombat = Tag(TEXT("World.InCombat"));
	const FGameplayTag T_InCover = Tag(TEXT("World.InCover"));
	const FGameplayTag T_HasLOS = Tag(TEXT("World.HasLineOfSight"));
	const FGameplayTag T_Loaded = Tag(TEXT("World.WeaponLoaded"));
	const FGameplayTag T_TargetDead = Tag(TEXT("World.TargetDead"));

	UGOAPPlannerComponent* Planner = NewObject<UGOAPPlannerComponent>(GetTransientPackage());

	TMap<FGameplayTag, bool> WorldState = {
		{ T_InCombat, true },
		{ T_InCover, true },
		{ T_Loaded, true },
		{ T_HasLOS, false }
	};
	TMap<FGameplayTag, bool> GoalState = { { T_TargetDead, true } };

	UGOAPAction* FlankEnemy = MakeAction(TEXT("FlankEnemy"), 1.5f, { { T_InCombat, true } }, { { T_HasLOS, true }, { T_InCover, false } });
	UGOAPAction* AttackFromCover = MakeAction(TEXT("AttackFromCover"), 1.0f, { { T_Loaded, true }, { T_InCover, true }, { T_HasLOS, true } }, { { T_TargetDead, true } });
	UGOAPAction* AttackStanding = MakeAction(TEXT("AttackStanding"), 2.5f, { { T_Loaded, true }, { T_HasLOS, true } }, { { T_TargetDead, true } });

	FString Reason;
	// Invalid: empty plan
	TestFalse(TEXT("Empty plan must fail validation"), Planner->ValidatePlan(WorldState, GoalState, {}, Reason));
	// Invalid: clobbered precondition (FlankEnemy sets InCover=false before AttackFromCover)
	TestFalse(TEXT("Clobbered [FlankEnemy -> AttackFromCover] must fail validation"),
		Planner->ValidatePlan(WorldState, GoalState, { FlankEnemy, AttackFromCover }, Reason));
	TestTrue(TEXT("Failure reason should mention InCover"), Reason.Contains(TEXT("InCover")));
	// Invalid: doesn't achieve GoalState
	TestFalse(TEXT("Incomplete plan [FlankEnemy] must fail validation"),
		Planner->ValidatePlan(WorldState, GoalState, { FlankEnemy }, Reason));
	// Valid: [FlankEnemy -> AttackStanding]
	TestTrue(TEXT("Valid [FlankEnemy -> AttackStanding] must pass validation"),
		Planner->ValidatePlan(WorldState, GoalState, { FlankEnemy, AttackStanding }, Reason));
	return true;
}

// =============================================================================
// Test 7: Already-satisfied & Unsolvable Goals
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGOAPTest_EdgeCases,
	"FPS_Ledokol_Clean.GOAP.EdgeCases_AlreadySatisfiedAndUnsolvableGoals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGOAPTest_EdgeCases::RunTest(const FString& Parameters)
{
	using namespace GOAPPlannerTestHelpers;

	const FGameplayTag T_InSafe = Tag(TEXT("World.InSafePosition"));
	const FGameplayTag T_HasCover = Tag(TEXT("World.HasCoverNearby"));
	const FGameplayTag T_TargetDead = Tag(TEXT("World.TargetDead"));

	UGOAPPlannerComponent* Planner = NewObject<UGOAPPlannerComponent>(GetTransientPackage());
	UGOAPAction* MoveToCover = MakeAction(TEXT("MoveToCover"), 2.0f, { { T_HasCover, true } }, { { T_InSafe, true } });

	TArray<UGOAPAction*> Plan;
	// Already satisfied -> returns false with empty plan
	TestFalse(TEXT("Already satisfied goal returns false"),
		Planner->BuildPlan({ { T_InSafe, true } }, { { T_InSafe, true } }, { MoveToCover }, Plan));
	TestEqual(TEXT("Plan remains empty"), Plan.Num(), 0);

	// Unsolvable precondition (HasCoverNearby=false and no action produces it) -> fast prune returns false
	TestFalse(TEXT("Unsolvable precondition returns false"),
		Planner->BuildPlan({ { T_HasCover, false } }, { { T_InSafe, true } }, { MoveToCover }, Plan));

	// Unproducible goal tag -> fast prune returns false
	TestFalse(TEXT("Unproducible goal tag returns false"),
		Planner->BuildPlan({}, { { T_TargetDead, true } }, { MoveToCover }, Plan));

	// Smart Object claim helpers reject invalid handles / null controllers safely
	FSmartObjectClaimHandle InvalidClaim;
	FTransform DummyXf;
	AActor* DummyOwner = nullptr;
	TestFalse(TEXT("IsSmartObjectClaimValid returns false for invalid handle"),
		Planner->IsSmartObjectClaimValid(nullptr, InvalidClaim));
	TestFalse(TEXT("FindAndClaimNearestSmartObject returns false for null controller"),
		Planner->FindAndClaimNearestSmartObject(nullptr, 1000.0f, FGameplayTagQuery(), InvalidClaim, DummyXf, DummyOwner));
	TestFalse(TEXT("ClaimSmartObjectOnActor returns false for null actor"),
		Planner->ClaimSmartObjectOnActor(nullptr, nullptr, InvalidClaim, DummyXf));
	TestFalse(TEXT("ReleaseSmartObjectClaim returns false for invalid handle"),
		Planner->ReleaseSmartObjectClaim(nullptr, InvalidClaim));
	TestFalse(TEXT("AbortAndReleaseSmartObject returns false for invalid handle"),
		Planner->AbortAndReleaseSmartObject(nullptr, InvalidClaim));
	return true;
}

// =============================================================================
// Test 7B: Detailed Precondition Diagnostics & Failure-Penalty Backoff
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGOAPTest_DiagnosticsAndPenaltyBackoff,
	"FPS_Ledokol_Clean.GOAP.DiagnosticsAndPenaltyBackoff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGOAPTest_DiagnosticsAndPenaltyBackoff::RunTest(const FString& Parameters)
{
	using namespace GOAPPlannerTestHelpers;

	const FGameplayTag T_Loaded = Tag(TEXT("World.WeaponLoaded"));
	const FGameplayTag T_InCover = Tag(TEXT("World.InCover"));
	const FGameplayTag T_HasCover = Tag(TEXT("World.HasCoverNearby"));
	const FGameplayTag T_HasLOS = Tag(TEXT("World.HasLineOfSight"));
	const FGameplayTag T_TargetDead = Tag(TEXT("World.TargetDead"));

	UGOAPPlannerComponent* Planner = NewObject<UGOAPPlannerComponent>(GetTransientPackage());

	UGOAPAction* MoveToCover = MakeAction(TEXT("MoveToCover"), 1.6f, { { T_HasCover, true } }, { { T_InCover, true } });
	UGOAPAction* AttackFromCover = MakeAction(TEXT("AttackFromCover"), 1.0f, { { T_Loaded, true }, { T_InCover, true }, { T_HasLOS, true } }, { { T_TargetDead, true } });
	UGOAPAction* AttackStanding = MakeAction(TEXT("AttackStanding"), 3.2f, { { T_Loaded, true }, { T_HasLOS, true } }, { { T_TargetDead, true } });

	// 1. Detailed precondition failure reports exact unmet tags
	TMap<FGameplayTag, bool> NoLosCoverState = {
		{ T_Loaded, true },
		{ T_InCover, true },
		{ T_HasLOS, false }
	};
	FString Details;
	TestFalse(TEXT("AttackFromCover must fail when HasLineOfSight=false"),
		Planner->AreActionPreconditionsMetDetailed(NoLosCoverState, AttackFromCover, Details));
	TestTrue(TEXT("Failure details must name World.HasLineOfSight"), Details.Contains(TEXT("World.HasLineOfSight")));
	TestTrue(TEXT("Failure details must include expected=true"), Details.Contains(TEXT("expected=true")));
	TestTrue(TEXT("Failure details must include actual=false"), Details.Contains(TEXT("actual=false")));

	// 2. Without failure penalty, [MoveToCover -> AttackFromCover] (2.6) beats [AttackStanding] (3.2)
	TMap<FGameplayTag, bool> OpenState = {
		{ T_Loaded, true },
		{ T_InCover, false },
		{ T_HasCover, true },
		{ T_HasLOS, true }
	};
	TMap<FGameplayTag, bool> GoalState = { { T_TargetDead, true } };
	TArray<UGOAPAction*> Plan;
	TestTrue(TEXT("Initial plan builds"), Planner->BuildPlan(OpenState, GoalState, { MoveToCover, AttackFromCover, AttackStanding }, Plan));
	TestEqual(TEXT("Initial plan picks cheaper 2-step cover route"), Plan.Num(), 2);

	// 3. After recording AttackFromCover failure, penalty (+3.0) shifts A* to [AttackStanding] (3.2 < 5.6)
	Planner->RecordActionFailure(AttackFromCover, Details, NoLosCoverState, 5.0f, 3.0f);
	TArray<UGOAPAction*> BackoffPlan;
	TestTrue(TEXT("Backoff plan builds"), Planner->BuildPlan(OpenState, GoalState, { MoveToCover, AttackFromCover, AttackStanding }, BackoffPlan));
	TestEqual(TEXT("Backoff plan switches to 1-step AttackStanding"), BackoffPlan.Num(), 1);
	if (BackoffPlan.Num() == 1)
	{
		TestEqual(TEXT("Backoff action is AttackStanding"), BackoffPlan[0]->ActionName, FName(TEXT("AttackStanding")));
	}

	// 4. Clearing penalty restores original cheapest plan
	Planner->ClearActionFailurePenalty(FName(TEXT("AttackFromCover")));
	TArray<UGOAPAction*> RestoredPlan;
	TestTrue(TEXT("Restored plan builds"), Planner->BuildPlan(OpenState, GoalState, { MoveToCover, AttackFromCover, AttackStanding }, RestoredPlan));
	TestEqual(TEXT("Restored plan returns to 2-step cover route"), RestoredPlan.Num(), 2);
	return true;
}

// =============================================================================
// Test 8: Preset Hit-Zone Multipliers, Movement Caps & Accuracy Rolls
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGOAPTest_PresetCombatConfig,
	"FPS_Ledokol_Clean.GOAP.PresetCombatConfig_HitZonesSpeedAndAccuracy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FGOAPTest_PresetCombatConfig::RunTest(const FString& Parameters)
{
	UAIAgentPreset* Preset = NewObject<UAIAgentPreset>(GetTransientPackage());
	Preset->HeadDamageMultiplier = 2.0f;
	Preset->BodyDamageMultiplier = 1.2f;
	Preset->LimbDamageMultiplier = 0.85f;
	Preset->CustomBoneDamageMultipliers.Add(FName(TEXT("Spine2")), 1.35f);

	FName ZoneName = NAME_None;
	TestEqual(TEXT("Head bone gets 2.0x"), Preset->GetDamageMultiplierForBone(FName(TEXT("Head")), ZoneName), 2.0f);
	TestEqual(TEXT("Head zone label"), ZoneName, FName(TEXT("Head")));

	TestEqual(TEXT("Neck bone gets 2.0x"), Preset->GetDamageMultiplierForBone(FName(TEXT("Neck")), ZoneName), 2.0f);
	TestEqual(TEXT("Spine1 bone gets Body 1.2x"), Preset->GetDamageMultiplierForBone(FName(TEXT("Spine1")), ZoneName), 1.2f);
	TestEqual(TEXT("Spine1 zone label"), ZoneName, FName(TEXT("Body")));

	TestEqual(TEXT("Custom override Spine2 gets 1.35x"), Preset->GetDamageMultiplierForBone(FName(TEXT("Spine2")), ZoneName), 1.35f);

	TestEqual(TEXT("LeftForeArm gets Limb 0.85x"), Preset->GetDamageMultiplierForBone(FName(TEXT("LeftForeArm")), ZoneName), 0.85f);
	TestEqual(TEXT("LeftForeArm zone label"), ZoneName, FName(TEXT("Limb")));

	TestEqual(TEXT("None bone falls back to 1.0x"), Preset->GetDamageMultiplierForBone(NAME_None, ZoneName), 1.0f);

	// Machine_Gunner movement cap: bCanRun=false strictly prevents running
	Preset->bCanRun = false;
	Preset->MaxAllowedMoveSpeed = 180.0f;
	TestTrue(TEXT("bCanRun=false caps speed to <= 180 cm/s"), Preset->ClampPresetMoveSpeed(600.0f) <= 180.0f);

	Preset->bCanRun = true;
	Preset->MaxAllowedMoveSpeed = 580.0f;
	TestEqual(TEXT("bCanRun=true allows 540 cm/s"), Preset->ClampPresetMoveSpeed(540.0f), 540.0f);

	// Repositioning fire & moving accuracy scale checks
	Preset->bCanFireWhileRepositioning = true;
	Preset->HitProbability = 0.40f;
	Preset->MinHitProbabilityAtMaxRange = 0.20f;
	Preset->RepositionAccuracyScale = 0.50f;
	FVector SupDir = FVector::ZeroVector;
	float SupSpread = 0.0f;
	Preset->ComputeSuppressiveLocationShot(FVector::ZeroVector, FVector(500.0f, 0.0f, 0.0f), SupDir, SupSpread);
	TestTrue(TEXT("Suppressive shot direction is normalized"), SupDir.IsNormalized());
	TestTrue(TEXT("Suppressive shot has wide suppressive spread"), SupSpread >= 2.8f);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
