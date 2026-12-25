// Fill out your copyright notice in the Description page of Project Settings.

#include "GOAPPlannerComponent.h"
#include "AIController.h"
#include "BrainComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISenseConfig_Hearing.h"
#include "NavigationSystem.h"
#include "Engine/World.h"
#include "Engine/LatentActionManager.h"
#include "TimerManager.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/DamageType.h"
#include "Kismet/GameplayStatics.h"
#include "DrawDebugHelpers.h"
#include "GameplayTagAssetInterface.h"
#include "SmartObjectComponent.h"
#include "SmartObjectRequestTypes.h"
#include "SmartObjectSubsystem.h"
#include "SmartObjectTypes.h"
#include "GameplayBehavior.h"
#include "GameplayBehaviorSubsystem.h"
#include "GameplayBehaviorSmartObjectBehaviorDefinition.h"

DEFINE_LOG_CATEGORY_STATIC(LogGOAPPlanner, Log, All);

namespace
{
	struct FGOAPSearchNode
	{
		// Full set of world-state facts that must hold immediately BEFORE executing
		// the action suffix rooted at this node (never drop already-satisfied facts,
		// otherwise earlier actions could clobber preconditions or goal conditions!).
		TMap<FGameplayTag, bool> RequiredConditions;
		float GCost = 0.0f;
		float HCost = 0.0f;
		int32 ParentIndex = INDEX_NONE;
		UGOAPAction* Action = nullptr;

		float GetFCost() const { return GCost + HCost; }
	};

	// =========================================================================
	// Per-World F.E.A.R. Global Squad Coordinator State
	// =========================================================================
	struct FGOAPSquadMemberEntry
	{
		TWeakObjectPtr<AAIController> Controller;
		FName ArchetypeName = NAME_None;
		EGOAPSquadRole Role = EGOAPSquadRole::None;
		int32 FlankSign = 0; // -1 = Left, +1 = Right, 0 = Unassigned
		double LastCalloutTime = -100.0;
	};

	struct FGOAPWorldSquadState
	{
		TArray<FGOAPSquadMemberEntry> Members;
		double LastGlobalCalloutTime = -100.0;
	};

	TMap<TWeakObjectPtr<UWorld>, FGOAPWorldSquadState>& GetWorldSquadRegistry()
	{
		static TMap<TWeakObjectPtr<UWorld>, FGOAPWorldSquadState> Registry;
		return Registry;
	}

	FGOAPWorldSquadState* FindOrCreateSquadState(UWorld* World)
	{
		if (!IsValid(World))
		{
			return nullptr;
		}

		TMap<TWeakObjectPtr<UWorld>, FGOAPWorldSquadState>& Reg = GetWorldSquadRegistry();
		// Prune stale worlds (e.g. closed PIE worlds)
		for (auto It = Reg.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid())
			{
				It.RemoveCurrent();
			}
		}

		FGOAPWorldSquadState& State = Reg.FindOrAdd(World);
		State.Members.RemoveAll([](const FGOAPSquadMemberEntry& E)
		{
			if (!E.Controller.IsValid())
			{
				return true;
			}
			APawn* P = E.Controller->GetPawn();
			return !IsValid(P);
		});
		return &State;
	}

	void GatherNearbyAllyLocations(AAIController* SelfController, float Radius, TArray<FVector>& OutAllyLocations)
	{
		OutAllyLocations.Reset();
		if (!IsValid(SelfController))
		{
			return;
		}
		APawn* SelfPawn = SelfController->GetPawn();
		UWorld* World = SelfController->GetWorld();
		if (!IsValid(SelfPawn) || !IsValid(World))
		{
			return;
		}
		FGOAPWorldSquadState* State = FindOrCreateSquadState(World);
		if (!State)
		{
			return;
		}
		const FVector SelfLoc = SelfPawn->GetActorLocation();
		const float RadiusSq = FMath::Square(Radius);
		for (const FGOAPSquadMemberEntry& E : State->Members)
		{
			AAIController* OtherCtrl = E.Controller.Get();
			if (!IsValid(OtherCtrl) || OtherCtrl == SelfController)
			{
				continue;
			}
			if (APawn* OtherPawn = OtherCtrl->GetPawn())
			{
				const FVector OtherLoc = OtherPawn->GetActorLocation();
				if (FVector::DistSquared2D(SelfLoc, OtherLoc) <= RadiusSq)
				{
					OutAllyLocations.Add(OtherLoc);
				}
			}
		}
	}

	int32 GetAssignedSquadFlankSign(AAIController* SelfController)
	{
		if (!IsValid(SelfController))
		{
			return 0;
		}
		FGOAPWorldSquadState* State = FindOrCreateSquadState(SelfController->GetWorld());
		if (!State)
		{
			return 0;
		}
		for (const FGOAPSquadMemberEntry& E : State->Members)
		{
			if (E.Controller.Get() == SelfController)
			{
				return E.FlankSign;
			}
		}
		return 0;
	}
}

UGOAPPlannerComponent::UGOAPPlannerComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UGOAPPlannerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (AAIController* OwnerController = Cast<AAIController>(GetOwner()))
	{
		UnregisterSquadMember(OwnerController);
	}
	ActiveActionPenalties.Empty();
	Super::EndPlay(EndPlayReason);
}

double UGOAPPlannerComponent::GetDiagnosticTimeSeconds() const
{
	if (const UWorld* World = GetWorld())
	{
		return World->GetTimeSeconds();
	}
	return FPlatformTime::Seconds();
}

float UGOAPPlannerComponent::GetActiveActionFailurePenalty(FName ActionName) const
{
	if (ActionName.IsNone())
	{
		return 0.0f;
	}

	const FGOAPActionFailurePenalty* Entry = ActiveActionPenalties.Find(ActionName);
	if (!Entry)
	{
		return 0.0f;
	}

	if (GetDiagnosticTimeSeconds() >= Entry->ExpireTime)
	{
		return 0.0f;
	}

	return FMath::Clamp(Entry->PenaltyCost, 0.0f, 10.0f);
}

bool UGOAPPlannerComponent::DoesWorldStateMatchEntry(
	const TMap<FGameplayTag, bool>& WorldState,
	const FGameplayTag& Tag,
	bool ExpectedValue)
{
	const bool* Found = WorldState.Find(Tag);
	const bool ActualValue = Found ? *Found : false;
	return ActualValue == ExpectedValue;
}

FString UGOAPPlannerComponent::MakeStateKey(const TMap<FGameplayTag, bool>& State)
{
	TArray<FGameplayTag> Keys;
	State.GetKeys(Keys);
	Keys.Sort([](const FGameplayTag& A, const FGameplayTag& B)
	{
		return A.GetTagName().LexicalLess(B.GetTagName());
	});

	FString KeyString;
	for (const FGameplayTag& Tag : Keys)
	{
		const bool Val = State[Tag];
		KeyString += FString::Printf(TEXT("%s=%d;"), *Tag.ToString(), Val ? 1 : 0);
	}
	return KeyString;
}

FString UGOAPPlannerComponent::MakeFactKey(const FGameplayTag& Tag, bool Value)
{
	return FString::Printf(TEXT("%s=%d"), *Tag.ToString(), Value ? 1 : 0);
}

bool UGOAPPlannerComponent::ComputeAdmissibleHeuristic(
	const TMap<FGameplayTag, bool>& RequiredConditions,
	const TMap<FGameplayTag, bool>& CurrentWorldState,
	const TMap<FString, float>& MinCostPerFact,
	float MinActionCost,
	int32 MaxEffectsPerAction,
	float& OutHCost)
{
	int32 UnsatisfiedCount = 0;
	float MaxSingleFactCost = 0.0f;

	for (const TPair<FGameplayTag, bool>& ReqPair : RequiredConditions)
	{
		if (DoesWorldStateMatchEntry(CurrentWorldState, ReqPair.Key, ReqPair.Value))
		{
			continue;
		}

		++UnsatisfiedCount;
		const float* FactMinCost = MinCostPerFact.Find(MakeFactKey(ReqPair.Key, ReqPair.Value));
		if (!FactMinCost)
		{
			// No available action can ever produce this unsatisfied fact -> dead end.
			OutHCost = FLT_MAX;
			return false;
		}

		MaxSingleFactCost = FMath::Max(MaxSingleFactCost, *FactMinCost);
	}

	if (UnsatisfiedCount == 0)
	{
		OutHCost = 0.0f;
		return true;
	}

	// Admissible lower bound 1: any valid plan must include at least one action
	// producing the most expensive unsatisfied fact (cost >= MaxSingleFactCost).
	// Admissible lower bound 2: each action can satisfy at most MaxEffectsPerAction
	// unsatisfied facts, so at least ceil(UnsatisfiedCount / MaxEffectsPerAction)
	// actions of cost >= MinActionCost are required.
	// The maximum of two admissible lower bounds is strictly admissible (h <= h*).
	const int32 MinActionSteps = FMath::DivideAndRoundUp(UnsatisfiedCount, FMath::Max(1, MaxEffectsPerAction));
	const float MinStepsCost = static_cast<float>(MinActionSteps) * MinActionCost;
	OutHCost = FMath::Max(MaxSingleFactCost, MinStepsCost);
	return true;
}

bool UGOAPPlannerComponent::PassesProceduralCheck(
	const UGOAPAction* Action,
	const TMap<FGameplayTag, bool>& CurrentWorldState) const
{
	if (!IsValid(Action))
	{
		return false;
	}

	if (!Action->ProceduralConditionClass)
	{
		return true;
	}

	const UGOAPProceduralCheck* CheckCDO = Action->ProceduralConditionClass->GetDefaultObject<UGOAPProceduralCheck>();
	if (!IsValid(CheckCDO))
	{
		return true;
	}

	AAIController* OwnerController = Cast<AAIController>(GetOwner());
	return CheckCDO->CheckProceduralPrecondition(OwnerController, CurrentWorldState);
}

bool UGOAPPlannerComponent::IsWorldStateSatisfied(
	const TMap<FGameplayTag, bool>& CurrentWorldState,
	const TMap<FGameplayTag, bool>& RequiredState) const
{
	for (const TPair<FGameplayTag, bool>& Pair : RequiredState)
	{
		if (!DoesWorldStateMatchEntry(CurrentWorldState, Pair.Key, Pair.Value))
		{
			return false;
		}
	}
	return true;
}

bool UGOAPPlannerComponent::AreActionPreconditionsMet(
	const TMap<FGameplayTag, bool>& CurrentWorldState,
	const UGOAPAction* Action) const
{
	if (!IsValid(Action))
	{
		return false;
	}

	if (!IsWorldStateSatisfied(CurrentWorldState, Action->Preconditions))
	{
		return false;
	}

	return PassesProceduralCheck(Action, CurrentWorldState);
}

FString UGOAPPlannerComponent::FormatWorldStateDebugString(const TMap<FGameplayTag, bool>& CurrentWorldState)
{
	TArray<FString> TrueTags;
	for (const TPair<FGameplayTag, bool>& Pair : CurrentWorldState)
	{
		if (Pair.Value && Pair.Key.IsValid())
		{
			TrueTags.Add(Pair.Key.ToString());
		}
	}
	TrueTags.Sort();
	return TrueTags.Num() > 0 ? FString::Join(TrueTags, TEXT(", ")) : TEXT("<none>");
}

bool UGOAPPlannerComponent::AreActionPreconditionsMetDetailed(
	const TMap<FGameplayTag, bool>& CurrentWorldState,
	const UGOAPAction* Action,
	FString& OutFailureDetails) const
{
	OutFailureDetails.Reset();

	if (!IsValid(Action))
	{
		OutFailureDetails = TEXT("Action is null/invalid");
		return false;
	}

	const FString ActionLabel = Action->ActionName.IsNone() ? Action->GetName() : Action->ActionName.ToString();
	TArray<FString> FailedReasons;

	for (const TPair<FGameplayTag, bool>& Precond : Action->Preconditions)
	{
		const bool* Found = CurrentWorldState.Find(Precond.Key);
		const bool ActualValue = Found ? *Found : false;
		if (ActualValue != Precond.Value)
		{
			FailedReasons.Add(FString::Printf(
				TEXT("%s (expected=%s, actual=%s%s)"),
				*Precond.Key.ToString(),
				Precond.Value ? TEXT("true") : TEXT("false"),
				ActualValue ? TEXT("true") : TEXT("false"),
				Found ? TEXT("") : TEXT("/missing")));
		}
	}

	if (FailedReasons.Num() == 0 && !PassesProceduralCheck(Action, CurrentWorldState))
	{
		const FString CheckName = Action->ProceduralConditionClass
			? Action->ProceduralConditionClass->GetName()
			: TEXT("UnknownProceduralCheck");
		FailedReasons.Add(FString::Printf(TEXT("ProceduralCheck(%s) returned false"), *CheckName));
	}

	if (FailedReasons.Num() > 0)
	{
		OutFailureDetails = FString::Join(FailedReasons, TEXT("; "));
		const FString OwnerLabel = GetOwner() ? GetOwner()->GetName() : TEXT("NoOwner");
		UE_LOG(LogGOAPPlanner, Warning,
			TEXT("[GOAP Precond FAIL] Bot=%s Action=%s Unmet=[%s] WorldTrue=[%s]"),
			*OwnerLabel,
			*ActionLabel,
			*OutFailureDetails,
			*FormatWorldStateDebugString(CurrentWorldState));
		return false;
	}

	return true;
}

void UGOAPPlannerComponent::RecordActionFailure(
	const UGOAPAction* FailedAction,
	const FString& FailureReason,
	const TMap<FGameplayTag, bool>& CurrentWorldState,
	float CooldownSeconds,
	float CostPenalty)
{
	const FName ActName = IsValid(FailedAction)
		? (FailedAction->ActionName.IsNone() ? FailedAction->GetFName() : FailedAction->ActionName)
		: FName(TEXT("None"));
	const double Now = GetDiagnosticTimeSeconds();

	LastFailedActionName = ActName;
	LastFailureReason = FailureReason;

	int32 FailCount = 1;
	float AppliedPenalty = 0.0f;

	if (!ActName.IsNone() && ActName != FName(TEXT("None")) && CooldownSeconds > 0.0f && CostPenalty > 0.0f)
	{
		FGOAPActionFailurePenalty& Entry = ActiveActionPenalties.FindOrAdd(ActName);
		if (Now < Entry.ExpireTime)
		{
			Entry.ConsecutiveFailures += 1;
			Entry.PenaltyCost = FMath::Min(10.0f, Entry.PenaltyCost + CostPenalty);
		}
		else
		{
			Entry.ConsecutiveFailures = 1;
			Entry.PenaltyCost = FMath::Min(10.0f, CostPenalty);
		}
		Entry.ExpireTime = Now + FMath::Max(0.25f, CooldownSeconds);
		FailCount = Entry.ConsecutiveFailures;
		AppliedPenalty = Entry.PenaltyCost;
	}

	const FString OwnerLabel = GetOwner() ? GetOwner()->GetName() : TEXT("NoOwner");
	UE_LOG(LogGOAPPlanner, Warning,
		TEXT("[GOAP ActionFail] Bot=%s Action=%s Reason=[%s] Consecutive=%d Penalty=+%.2f WorldTrue=[%s]"),
		*OwnerLabel,
		*ActName.ToString(),
		*FailureReason,
		FailCount,
		AppliedPenalty,
		*FormatWorldStateDebugString(CurrentWorldState));
}

void UGOAPPlannerComponent::ClearActionFailurePenalty(FName ActionName)
{
	if (!ActionName.IsNone())
	{
		ActiveActionPenalties.Remove(ActionName);
	}
	if (ActionName == LastFailedActionName)
	{
		LastFailedActionName = NAME_None;
		LastFailureReason.Reset();
	}
}

void UGOAPPlannerComponent::RecordPlanCommitted(
	const UGOAPGoal* SelectedGoal,
	const TArray<UGOAPAction*>& Plan,
	const TMap<FGameplayTag, bool>& CurrentWorldState)
{
	const FString GoalLabel = IsValid(SelectedGoal)
		? (SelectedGoal->GoalName.IsNone() ? SelectedGoal->GetName() : SelectedGoal->GoalName.ToString())
		: TEXT("<NoGoal>");
	const FString PlanStr = FormatPlanDebugString(Plan);
	const FString Signature = FString::Printf(TEXT("%s: %s"), *GoalLabel, *PlanStr);
	const double Now = GetDiagnosticTimeSeconds();

	if (Signature == LastCommittedPlanSignature && (Now - LastCommittedPlanTime) <= 8.0)
	{
		++ConsecutiveSamePlanCount;
		const FString OwnerLabel = GetOwner() ? GetOwner()->GetName() : TEXT("NoOwner");
		UE_LOG(LogGOAPPlanner, Warning,
			TEXT("[GOAP RepeatPlan x%d] Bot=%s Plan=[%s] LastFail=%s:[%s] WorldTrue=[%s]"),
			ConsecutiveSamePlanCount,
			*OwnerLabel,
			*Signature,
			*LastFailedActionName.ToString(),
			*LastFailureReason,
			*FormatWorldStateDebugString(CurrentWorldState));
	}
	else
	{
		LastCommittedPlanSignature = Signature;
		ConsecutiveSamePlanCount = 1;
	}

	LastCommittedPlanTime = Now;
}

void UGOAPPlannerComponent::ApplyActionEffects(
	TMap<FGameplayTag, bool>& CurrentWorldState,
	const UGOAPAction* Action)
{
	if (!IsValid(Action))
	{
		return;
	}

	for (const TPair<FGameplayTag, bool>& Effect : Action->Effects)
	{
		CurrentWorldState.Add(Effect.Key, Effect.Value);
	}
}

void UGOAPPlannerComponent::GetRankedEligibleGoals(
	const TMap<FGameplayTag, bool>& CurrentWorldState,
	const TArray<UGOAPGoal*>& GoalSet,
	TArray<UGOAPGoal*>& OutRankedGoals) const
{
	OutRankedGoals.Reset();

	for (UGOAPGoal* Goal : GoalSet)
	{
		if (!IsValid(Goal) || Goal->GoalState.Num() == 0)
		{
			continue;
		}

		// Must satisfy activation conditions
		if (!IsWorldStateSatisfied(CurrentWorldState, Goal->ActivationConditions))
		{
			continue;
		}

		// Skip goals whose desired state is already achieved
		if (IsWorldStateSatisfied(CurrentWorldState, Goal->GoalState))
		{
			continue;
		}

		OutRankedGoals.Add(Goal);
	}

	OutRankedGoals.StableSort([](const UGOAPGoal& A, const UGOAPGoal& B)
	{
		return A.Priority > B.Priority;
	});
}

UGOAPGoal* UGOAPPlannerComponent::EvaluateGoals(
	const TMap<FGameplayTag, bool>& CurrentWorldState,
	const TArray<UGOAPGoal*>& GoalSet) const
{
	TArray<UGOAPGoal*> RankedGoals;
	GetRankedEligibleGoals(CurrentWorldState, GoalSet, RankedGoals);
	return RankedGoals.Num() > 0 ? RankedGoals[0] : nullptr;
}

bool UGOAPPlannerComponent::ValidatePlan(
	const TMap<FGameplayTag, bool>& CurrentWorldState,
	const TMap<FGameplayTag, bool>& GoalState,
	const TArray<UGOAPAction*>& Plan,
	FString& OutFailureReason) const
{
	OutFailureReason.Reset();

	if (GoalState.Num() == 0)
	{
		OutFailureReason = TEXT("GoalState is empty.");
		return false;
	}

	if (Plan.Num() == 0)
	{
		OutFailureReason = TEXT("Plan is empty.");
		return false;
	}

	TMap<FGameplayTag, bool> SimulatedState = CurrentWorldState;

	for (int32 StepIdx = 0; StepIdx < Plan.Num(); ++StepIdx)
	{
		const UGOAPAction* Action = Plan[StepIdx];
		if (!IsValid(Action))
		{
			OutFailureReason = FString::Printf(TEXT("Step %d contains a null/invalid action."), StepIdx);
			return false;
		}

		const FString ActionLabel = Action->ActionName.IsNone() ? Action->GetName() : Action->ActionName.ToString();

		for (const TPair<FGameplayTag, bool>& Precond : Action->Preconditions)
		{
			if (!DoesWorldStateMatchEntry(SimulatedState, Precond.Key, Precond.Value))
			{
				OutFailureReason = FString::Printf(
					TEXT("Step %d (%s) precondition unmet: %s expected %s."),
					StepIdx,
					*ActionLabel,
					*Precond.Key.ToString(),
					Precond.Value ? TEXT("true") : TEXT("false"));
				return false;
			}
		}

		if (!PassesProceduralCheck(Action, SimulatedState))
		{
			OutFailureReason = FString::Printf(
				TEXT("Step %d (%s) failed procedural precondition check."),
				StepIdx,
				*ActionLabel);
			return false;
		}

		for (const TPair<FGameplayTag, bool>& Effect : Action->Effects)
		{
			SimulatedState.Add(Effect.Key, Effect.Value);
		}
	}

	for (const TPair<FGameplayTag, bool>& GoalPair : GoalState)
	{
		if (!DoesWorldStateMatchEntry(SimulatedState, GoalPair.Key, GoalPair.Value))
		{
			OutFailureReason = FString::Printf(
				TEXT("Goal condition unmet after executing plan: %s expected %s."),
				*GoalPair.Key.ToString(),
				GoalPair.Value ? TEXT("true") : TEXT("false"));
			return false;
		}
	}

	return true;
}

bool UGOAPPlannerComponent::SelectBestAchievableGoalAndPlan(
	const TMap<FGameplayTag, bool>& CurrentWorldState,
	const TArray<UGOAPGoal*>& GoalSet,
	const TArray<UGOAPAction*>& AvailableActions,
	UGOAPGoal*& OutSelectedGoal,
	TArray<UGOAPAction*>& OutPlan)
{
	OutSelectedGoal = nullptr;
	OutPlan.Empty();

	TArray<UGOAPGoal*> RankedGoals;
	GetRankedEligibleGoals(CurrentWorldState, GoalSet, RankedGoals);

	for (int32 GoalIdx = 0; GoalIdx < RankedGoals.Num(); ++GoalIdx)
	{
		UGOAPGoal* CandidateGoal = RankedGoals[GoalIdx];
		TArray<UGOAPAction*> CandidatePlan;
		if (BuildPlan(CurrentWorldState, CandidateGoal->GoalState, AvailableActions, CandidatePlan))
		{
			if (GoalIdx > 0)
			{
				const FString FallbackName = CandidateGoal->GoalName.IsNone()
					? CandidateGoal->GetName()
					: CandidateGoal->GoalName.ToString();
				UE_LOG(LogGOAPPlanner, Verbose, TEXT("Fallback goal selected: %s (Priority=%d) -> %s"),
					*FallbackName, CandidateGoal->Priority, *FormatPlanDebugString(CandidatePlan));
			}
			OutSelectedGoal = CandidateGoal;
			OutPlan = MoveTemp(CandidatePlan);
			return true;
		}
	}

	return false;
}

FString UGOAPPlannerComponent::FormatPlanDebugString(const TArray<UGOAPAction*>& Plan)
{
	if (Plan.Num() == 0)
	{
		return TEXT("<Empty Plan>");
	}

	TArray<FString> Names;
	Names.Reserve(Plan.Num());
	for (const UGOAPAction* Action : Plan)
	{
		if (IsValid(Action))
		{
			Names.Add(Action->ActionName.IsNone() ? Action->GetName() : Action->ActionName.ToString());
		}
	}
	return FString::Join(Names, TEXT(" -> "));
}

bool UGOAPPlannerComponent::ResolveActionDestination(
	AAIController* AIController,
	const UGOAPAction* Action,
	const FVector& SavedCoverLocation,
	bool bHasValidCoverLocation,
	AActor* TargetActor,
	const FVector& LastKnownEnemyLocation,
	bool bHasLastKnownLocation,
	float PatrolRadius,
	FVector& OutDestination) const
{
	OutDestination = FVector::ZeroVector;

	if (!IsValid(AIController) || !IsValid(Action))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!IsValid(NavSys))
	{
		return false;
	}

	const FVector PawnLocation = ControlledPawn->GetActorLocation();
	const FName LocationKey = Action->ActionPayload.TargetLocationKey;

	// 1. SmartObjectLocation / CoverLocation: use claimed Smart Object slot coordinate or compute tactical cover behind walls
	if (LocationKey == FName(TEXT("SmartObjectLocation")) || LocationKey == FName(TEXT("CoverLocation")))
	{
		FVector CoverTarget = SavedCoverLocation;
		bool bUseCover = bHasValidCoverLocation;

		if (!bUseCover && LocationKey == FName(TEXT("CoverLocation")) && IsValid(TargetActor))
		{
			bUseCover = FindTacticalCoverPoint(AIController, TargetActor, 1400.0f, CoverTarget);
		}

		if (!bUseCover)
		{
			return false;
		}

		FNavLocation ProjectedCover;
		if (NavSys->ProjectPointToNavigation(CoverTarget, ProjectedCover, FVector(180.0f, 180.0f, 250.0f)))
		{
			OutDestination = ProjectedCover.Location;
			return true;
		}
		return false;
	}

	// 2. FlankLocation: find a lateral / advancing NavMesh position that regains clear line of sight to the enemy
	if (LocationKey == FName(TEXT("FlankLocation")))
	{
		return FindFlankPosition(AIController, TargetActor, LastKnownEnemyLocation, bHasLastKnownLocation, 1400.0f, OutDestination);
	}

	// 2b. RetreatLocation: increase distance away from ThreatActor while maintaining tactical awareness (Rifleman)
	if (LocationKey == FName(TEXT("RetreatLocation")))
	{
		return FindRetreatPosition(AIController, TargetActor, 750.0f, 1500.0f, 1400.0f, OutDestination);
	}

	// 2c. FlankAdvanceLocation: close distance laterally while avoiding the player's direct forward cone (Shotgun_Rush)
	if (LocationKey == FName(TEXT("FlankAdvanceLocation")))
	{
		return FindFlankAdvancePosition(AIController, TargetActor, LastKnownEnemyLocation, bHasLastKnownLocation, 520.0f, 1500.0f, OutDestination);
	}

	// 2d. AdvanceLocation: steadily march forward along a firing lane toward enemy / last known pos (Machine_Gunner)
	if (LocationKey == FName(TEXT("AdvanceLocation")))
	{
		return FindSuppressAdvancePosition(AIController, TargetActor, LastKnownEnemyLocation, bHasLastKnownLocation, 360.0f, OutDestination);
	}

	// 2e. StrafeLocation: short lateral combat juke/reposition keeping LOS to prevent static turret feel
	if (LocationKey == FName(TEXT("StrafeLocation")))
	{
		const int32 PrefSign = GetAssignedSquadFlankSign(AIController);
		return FindTacticalStrafePosition(AIController, TargetActor, PrefSign, 300.0f, OutDestination);
	}

	// 3. LastKnownLocation: advance directly to where the enemy was last seen or heard
	if (LocationKey == FName(TEXT("LastKnownLocation")))
	{
		FVector SearchAnchor = LastKnownEnemyLocation;
		bool bHasAnchor = bHasLastKnownLocation;
		if (!bHasAnchor && IsValid(TargetActor))
		{
			SearchAnchor = TargetActor->GetActorLocation();
			bHasAnchor = true;
		}

		if (!bHasAnchor)
		{
			return false;
		}

		FNavLocation ProjectedAnchor;
		if (NavSys->ProjectPointToNavigation(SearchAnchor, ProjectedAnchor, FVector(250.0f, 250.0f, 250.0f)))
		{
			// If already standing right on the last known spot, pick a nearby search sweep point around it
			if (FVector::DistSquared2D(PawnLocation, ProjectedAnchor.Location) < FMath::Square(160.0f))
			{
				FNavLocation SweepPoint;
				if (NavSys->GetRandomReachablePointInRadius(ProjectedAnchor.Location, 550.0f, SweepPoint))
				{
					OutDestination = SweepPoint.Location;
					return true;
				}
			}
			OutDestination = ProjectedAnchor.Location;
			return true;
		}
		return false;
	}

	// 4. EnemyLocation: move toward perceived target actor
	if (LocationKey == FName(TEXT("EnemyLocation")))
	{
		if (!IsValid(TargetActor))
		{
			return false;
		}

		FNavLocation ProjectedEnemy;
		if (NavSys->ProjectPointToNavigation(TargetActor->GetActorLocation(), ProjectedEnemy, FVector(200.0f, 200.0f, 250.0f)))
		{
			OutDestination = ProjectedEnemy.Location;
			return true;
		}
		return false;
	}

	// 5. PatrolLocation (or unspecified Goto key): pick a reachable random NavMesh point away from current position
	const float EffectiveRadius = FMath::Max(300.0f, PatrolRadius);
	const float MinTravelDistSq = FMath::Square(250.0f);

	FNavLocation BestCandidate;
	bool bFoundAny = false;

	for (int32 Attempt = 0; Attempt < 12; ++Attempt)
	{
		FNavLocation RandomPoint;
		if (NavSys->GetRandomReachablePointInRadius(PawnLocation, EffectiveRadius, RandomPoint))
		{
			bFoundAny = true;
			BestCandidate = RandomPoint;
			if (FVector::DistSquared2D(PawnLocation, RandomPoint.Location) >= MinTravelDistSq)
			{
				OutDestination = RandomPoint.Location;
				return true;
			}
		}
	}

	if (bFoundAny)
	{
		OutDestination = BestCandidate.Location;
		return true;
	}

	return false;
}

bool UGOAPPlannerComponent::FindTacticalCoverPoint(
	AAIController* AIController,
	AActor* ThreatActor,
	float SearchRadius,
	FVector& OutCoverLocation) const
{
	OutCoverLocation = FVector::ZeroVector;

	if (!IsValid(AIController) || !IsValid(ThreatActor))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!IsValid(NavSys))
	{
		return false;
	}

	const FVector PawnLoc = ControlledPawn->GetActorLocation();
	const FVector ThreatLoc = ThreatActor->GetActorLocation();
	const FVector ThreatEye = ThreatLoc + FVector(0.0f, 0.0f, 70.0f);
	const float MaxRadius = FMath::Max(400.0f, SearchRadius);

	FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(GOAPCoverTrace), true);
	TraceParams.AddIgnoredActor(ControlledPawn);
	TraceParams.AddIgnoredActor(ThreatActor);

	TArray<FVector> AllyLocations;
	GatherNearbyAllyLocations(AIController, 2000.0f, AllyLocations);

	bool bFoundCover = false;
	float BestScore = -FLT_MAX;
	FVector BestLocation = FVector::ZeroVector;

	constexpr int32 NumRings = 4;
	constexpr int32 NumAngles = 16;

	for (int32 Ring = 1; Ring <= NumRings; ++Ring)
	{
		const float RingRadius = (MaxRadius * static_cast<float>(Ring)) / static_cast<float>(NumRings);
		for (int32 AngleIdx = 0; AngleIdx < NumAngles; ++AngleIdx)
		{
			const float AngleRad = (2.0f * PI * static_cast<float>(AngleIdx)) / static_cast<float>(NumAngles);
			const FVector SamplePoint = PawnLoc + FVector(FMath::Cos(AngleRad) * RingRadius, FMath::Sin(AngleRad) * RingRadius, 0.0f);

			FNavLocation NavPoint;
			if (!NavSys->ProjectPointToNavigation(SamplePoint, NavPoint, FVector(120.0f, 120.0f, 200.0f)))
			{
				continue;
			}

			// Verify path from pawn to candidate cover is actually reachable
			FVector NavLoc = NavPoint.Location;
			const float DistToThreat = FVector::Dist2D(NavLoc, ThreatLoc);
			if (DistToThreat < 250.0f)
			{
				continue; // Too close to threat
			}

			// Check crouch/chest-height line of sight from Threat to Candidate:
			// A blocking hit at Z+45 (crouch cover) or Z+70 means this spot shields the bot behind cover!
			const FVector CrouchEye = NavLoc + FVector(0.0f, 0.0f, 45.0f);
			const FVector CoverEye = NavLoc + FVector(0.0f, 0.0f, 70.0f);
			FHitResult HitLow;
			const bool bBlockedLow = World->LineTraceSingleByChannel(HitLow, ThreatEye, CrouchEye, ECC_Visibility, TraceParams);
			FHitResult HitMid;
			const bool bBlockedMid = World->LineTraceSingleByChannel(HitMid, ThreatEye, CoverEye, ECC_Visibility, TraceParams);
			if (!bBlockedLow && !bBlockedMid)
			{
				continue;
			}

			// Check if the bot can peek over waist-high cover (Z+92) to return fire with AttackFromCover
			// instead of hiding behind a completely blind wall!
			const FVector PeekEye = NavLoc + FVector(0.0f, 0.0f, 92.0f);
			FHitResult HitPeek;
			const bool bCanPeekShoot = !World->LineTraceSingleByChannel(HitPeek, PeekEye, ThreatEye, ECC_Visibility, TraceParams);
			const float PeekCoverBonus = bCanPeekShoot ? 260.0f : 0.0f;

			// Anti-crowding: penalize cover spots already occupied/crowded by squadmates
			float AllyCrowdPenalty = 0.0f;
			for (const FVector& AllyLoc : AllyLocations)
			{
				const float AllyDist = FVector::Dist2D(NavLoc, AllyLoc);
				if (AllyDist < 190.0f)
				{
					AllyCrowdPenalty += (190.0f - AllyDist) * 4.5f;
				}
			}

			const float DistFromPawn = FVector::Dist2D(PawnLoc, NavLoc);
			// Prefer close, shootable cover that keeps healthy separation from the threat and spreads the squad out
			const float Score = (DistToThreat * 0.35f) + PeekCoverBonus - DistFromPawn - AllyCrowdPenalty;
			if (Score > BestScore)
			{
				BestScore = Score;
				BestLocation = NavLoc;
				bFoundCover = true;
			}
		}
	}

	if (bFoundCover)
	{
		OutCoverLocation = BestLocation;
		return true;
	}

	return false;
}

bool UGOAPPlannerComponent::HasClearLineOfSight(
	AAIController* AIController,
	AActor* TargetActor) const
{
	if (!IsValid(AIController) || !IsValid(TargetActor))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	const FVector Start = ControlledPawn->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f);
	const FVector End = TargetActor->GetActorLocation() + FVector(0.0f, 0.0f, 45.0f);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(GOAPLineOfSight), true);
	Params.AddIgnoredActor(ControlledPawn);

	FHitResult Hit;
	const bool bHit = World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params);
	if (!bHit || Hit.GetActor() == TargetActor)
	{
		return true;
	}

	// Allow honest standing/peek sightline over low waist-high cover (Z+92 -> Target Z+50);
	// tall walls still block this trace so bots never fire through solid obstacles.
	const FVector PeekStart = ControlledPawn->GetActorLocation() + FVector(0.0f, 0.0f, 92.0f);
	const FVector PeekEnd = TargetActor->GetActorLocation() + FVector(0.0f, 0.0f, 50.0f);
	FHitResult PeekHit;
	const bool bPeekHit = World->LineTraceSingleByChannel(PeekHit, PeekStart, PeekEnd, ECC_Visibility, Params);
	return !bPeekHit || PeekHit.GetActor() == TargetActor;
}

bool UGOAPPlannerComponent::FindFlankPosition(
	AAIController* AIController,
	AActor* TargetActor,
	const FVector& LastKnownLocation,
	bool bHasLastKnownLocation,
	float SearchRadius,
	FVector& OutFlankLocation) const
{
	OutFlankLocation = FVector::ZeroVector;

	if (!IsValid(AIController))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!IsValid(NavSys))
	{
		return false;
	}

	FVector TargetRefLoc = LastKnownLocation;
	const bool bHaveLiveTarget = IsValid(TargetActor);
	if (bHaveLiveTarget)
	{
		TargetRefLoc = TargetActor->GetActorLocation();
	}
	else if (!bHasLastKnownLocation)
	{
		return false;
	}

	const FVector PawnLoc = ControlledPawn->GetActorLocation();
	const FVector TargetEye = TargetRefLoc + FVector(0.0f, 0.0f, 50.0f);
	const FVector ToTarget2D = FVector(TargetRefLoc.X - PawnLoc.X, TargetRefLoc.Y - PawnLoc.Y, 0.0f).GetSafeNormal();
	const FVector RightDir = FVector(-ToTarget2D.Y, ToTarget2D.X, 0.0f);

	FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(GOAPFlankTrace), true);
	TraceParams.AddIgnoredActor(ControlledPawn);
	if (bHaveLiveTarget)
	{
		TraceParams.AddIgnoredActor(TargetActor);
	}

	const float MaxRadius = FMath::Max(500.0f, SearchRadius);
	const int32 SquadFlankSign = GetAssignedSquadFlankSign(AIController);
	TArray<FVector> AllyLocations;
	GatherNearbyAllyLocations(AIController, 2000.0f, AllyLocations);
	bool bFoundLOSFlank = false;
	float BestLOSScore = -FLT_MAX;
	FVector BestLOSLoc = FVector::ZeroVector;

	// Sample lateral & advancing arcs around the target/pawn to find a position with unobstructed LOS to target
	constexpr int32 NumRings = 4;
	constexpr int32 NumAngles = 16;

	for (int32 Ring = 1; Ring <= NumRings; ++Ring)
	{
		const float Dist = (MaxRadius * static_cast<float>(Ring)) / static_cast<float>(NumRings);
		for (int32 AngleIdx = 0; AngleIdx < NumAngles; ++AngleIdx)
		{
			const float AngleRad = (2.0f * PI * static_cast<float>(AngleIdx)) / static_cast<float>(NumAngles);
			const FVector Sample = PawnLoc + FVector(FMath::Cos(AngleRad) * Dist, FMath::Sin(AngleRad) * Dist, 0.0f);

			FNavLocation NavPt;
			if (!NavSys->ProjectPointToNavigation(Sample, NavPt, FVector(120.0f, 120.0f, 200.0f)))
			{
				continue;
			}

			const FVector CandLoc = NavPt.Location;
			const float MoveDist = FVector::Dist2D(PawnLoc, CandLoc);
			if (MoveDist < 220.0f)
			{
				continue; // Must actually reposition
			}

			const float DistToTarget = FVector::Dist2D(CandLoc, TargetRefLoc);
			if (DistToTarget < 300.0f || DistToTarget > 1800.0f)
			{
				continue; // Keep rifle engagement spacing
			}

			// Verify clear line of sight from candidate flank spot to target
			const FVector CandEye = CandLoc + FVector(0.0f, 0.0f, 65.0f);
			FHitResult Hit;
			const bool bBlocked = World->LineTraceSingleByChannel(Hit, CandEye, TargetEye, ECC_Visibility, TraceParams);
			if (bBlocked)
			{
				continue;
			}

			// Reward lateral flanking movement (perpendicular to current sightline), assigned squad side, and ideal rifle range (~700cm)
			const FVector MoveDir = FVector(CandLoc.X - PawnLoc.X, CandLoc.Y - PawnLoc.Y, 0.0f).GetSafeNormal();
			const float SignedLateral = FVector::DotProduct(MoveDir, RightDir);
			const float LateralBonus = FMath::Abs(SignedLateral) * 350.0f;
			const float SquadSideBonus = (SquadFlankSign != 0) ? (SignedLateral * static_cast<float>(SquadFlankSign) * 260.0f) : 0.0f;
			float AllyCrowdPenalty = 0.0f;
			for (const FVector& AllyLoc : AllyLocations)
			{
				const float AllyDist = FVector::Dist2D(CandLoc, AllyLoc);
				if (AllyDist < 200.0f)
				{
					AllyCrowdPenalty += (200.0f - AllyDist) * 3.5f;
				}
			}
			const float RangePenalty = FMath::Abs(DistToTarget - 700.0f) * 0.5f;
			const float TravelPenalty = MoveDist * 0.35f;
			const float Score = LateralBonus + SquadSideBonus - RangePenalty - TravelPenalty - AllyCrowdPenalty;

			if (Score > BestLOSScore)
			{
				BestLOSScore = Score;
				BestLOSLoc = CandLoc;
				bFoundLOSFlank = true;
			}
		}
	}

	if (bFoundLOSFlank)
	{
		OutFlankLocation = BestLOSLoc;
		return true;
	}

	// Fallback: aggressively push toward TargetRefLoc / LastKnownLocation on NavMesh
	FNavLocation ProjectedTarget;
	if (NavSys->ProjectPointToNavigation(TargetRefLoc, ProjectedTarget, FVector(250.0f, 250.0f, 250.0f)))
	{
		OutFlankLocation = ProjectedTarget.Location;
		return true;
	}

	return false;
}

bool UGOAPPlannerComponent::FindRetreatPosition(
	AAIController* AIController,
	AActor* ThreatActor,
	float PreferredMinRange,
	float PreferredMaxRange,
	float SearchRadius,
	FVector& OutRetreatLocation) const
{
	OutRetreatLocation = FVector::ZeroVector;

	if (!IsValid(AIController) || !IsValid(ThreatActor))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!IsValid(NavSys))
	{
		return false;
	}

	const FVector PawnLoc = ControlledPawn->GetActorLocation();
	const FVector ThreatLoc = ThreatActor->GetActorLocation();
	const FVector ThreatEye = ThreatLoc + FVector(0.0f, 0.0f, 65.0f);
	const float CurrentDist = FVector::Dist2D(PawnLoc, ThreatLoc);
	const float IdealDist = FMath::Clamp((PreferredMinRange + PreferredMaxRange) * 0.5f, 700.0f, 1600.0f);
	const float MaxRadius = FMath::Max(600.0f, SearchRadius);

	FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(GOAPRetreatTrace), true);
	TraceParams.AddIgnoredActor(ControlledPawn);
	TraceParams.AddIgnoredActor(ThreatActor);

	bool bFound = false;
	float BestScore = -FLT_MAX;
	FVector BestLoc = FVector::ZeroVector;

	constexpr int32 NumRings = 4;
	constexpr int32 NumAngles = 16;

	for (int32 Ring = 1; Ring <= NumRings; ++Ring)
	{
		const float Dist = (MaxRadius * static_cast<float>(Ring)) / static_cast<float>(NumRings);
		for (int32 AngleIdx = 0; AngleIdx < NumAngles; ++AngleIdx)
		{
			const float AngleRad = (2.0f * PI * static_cast<float>(AngleIdx)) / static_cast<float>(NumAngles);
			const FVector Sample = PawnLoc + FVector(FMath::Cos(AngleRad) * Dist, FMath::Sin(AngleRad) * Dist, 0.0f);

			FNavLocation NavPt;
			if (!NavSys->ProjectPointToNavigation(Sample, NavPt, FVector(120.0f, 120.0f, 200.0f)))
			{
				continue;
			}

			const FVector CandLoc = NavPt.Location;
			const float MoveDist = FVector::Dist2D(PawnLoc, CandLoc);
			if (MoveDist < 220.0f)
			{
				continue;
			}

			const float DistToThreat = FVector::Dist2D(CandLoc, ThreatLoc);
			if (DistToThreat <= CurrentDist + 140.0f)
			{
				continue; // Must actually increase separation from threat
			}

			// Reward getting back into preferred rifle distance band + slight cover bonus
			const FVector CandEye = CandLoc + FVector(0.0f, 0.0f, 65.0f);
			FHitResult Hit;
			const bool bHasCoverOcclusion = World->LineTraceSingleByChannel(Hit, ThreatEye, CandEye, ECC_Visibility, TraceParams);

			const float DistGain = (DistToThreat - CurrentDist) * 0.75f;
			const float IdealPenalty = FMath::Abs(DistToThreat - IdealDist) * 0.45f;
			const float CoverBonus = bHasCoverOcclusion ? 220.0f : 80.0f;
			const float TravelPenalty = MoveDist * 0.25f;
			const float Score = DistGain + CoverBonus - IdealPenalty - TravelPenalty;

			if (Score > BestScore)
			{
				BestScore = Score;
				BestLoc = CandLoc;
				bFound = true;
			}
		}
	}

	if (bFound)
	{
		OutRetreatLocation = BestLoc;
		return true;
	}

	// Fallback: push directly away from threat on NavMesh
	const FVector AwayDir = FVector(PawnLoc.X - ThreatLoc.X, PawnLoc.Y - ThreatLoc.Y, 0.0f).GetSafeNormal();
	if (!AwayDir.IsNearlyZero())
	{
		FNavLocation ProjectedAway;
		if (NavSys->ProjectPointToNavigation(PawnLoc + AwayDir * 650.0f, ProjectedAway, FVector(250.0f, 250.0f, 250.0f)))
		{
			OutRetreatLocation = ProjectedAway.Location;
			return true;
		}
	}

	return false;
}

bool UGOAPPlannerComponent::FindFlankAdvancePosition(
	AAIController* AIController,
	AActor* TargetActor,
	const FVector& LastKnownLocation,
	bool bHasLastKnownLocation,
	float PreferredMaxRange,
	float SearchRadius,
	FVector& OutFlankLocation) const
{
	OutFlankLocation = FVector::ZeroVector;

	if (!IsValid(AIController))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!IsValid(NavSys))
	{
		return false;
	}

	const bool bHaveLiveTarget = IsValid(TargetActor);
	FVector TargetRefLoc = LastKnownLocation;
	FVector TargetForward2D = FVector::ForwardVector;
	if (bHaveLiveTarget)
	{
		TargetRefLoc = TargetActor->GetActorLocation();
		TargetForward2D = TargetActor->GetActorForwardVector();
		TargetForward2D.Z = 0.0f;
		TargetForward2D = TargetForward2D.GetSafeNormal();
	}
	else if (!bHasLastKnownLocation)
	{
		return false;
	}

	const FVector PawnLoc = ControlledPawn->GetActorLocation();
	const FVector TargetEye = TargetRefLoc + FVector(0.0f, 0.0f, 55.0f);
	const float CurrentDist = FVector::Dist2D(PawnLoc, TargetRefLoc);
	const FVector ToTarget2D = FVector(TargetRefLoc.X - PawnLoc.X, TargetRefLoc.Y - PawnLoc.Y, 0.0f).GetSafeNormal();
	const FVector RightDir = FVector(-ToTarget2D.Y, ToTarget2D.X, 0.0f);

	FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(GOAPFlankAdvanceTrace), true);
	TraceParams.AddIgnoredActor(ControlledPawn);
	if (bHaveLiveTarget)
	{
		TraceParams.AddIgnoredActor(TargetActor);
	}

	const float MaxRadius = FMath::Max(600.0f, SearchRadius);
	const float IdealShotgunRange = FMath::Clamp(PreferredMaxRange * 0.72f, 260.0f, 520.0f);
	const int32 SquadFlankSign = GetAssignedSquadFlankSign(AIController);
	TArray<FVector> AllyLocations;
	GatherNearbyAllyLocations(AIController, 2000.0f, AllyLocations);

	bool bFound = false;
	float BestScore = -FLT_MAX;
	FVector BestLoc = FVector::ZeroVector;

	constexpr int32 NumRings = 4;
	constexpr int32 NumAngles = 16;

	// Sample around both the pawn AND around the target so the rusher finds off-axis side pockets
	const FVector Anchors[2] = { PawnLoc, TargetRefLoc };
	const float AnchorRadii[2] = { MaxRadius, FMath::Clamp(PreferredMaxRange * 1.15f, 450.0f, 900.0f) };

	for (int32 AnchorIdx = 0; AnchorIdx < 2; ++AnchorIdx)
	{
		for (int32 Ring = 1; Ring <= NumRings; ++Ring)
		{
			const float Dist = (AnchorRadii[AnchorIdx] * static_cast<float>(Ring)) / static_cast<float>(NumRings);
			for (int32 AngleIdx = 0; AngleIdx < NumAngles; ++AngleIdx)
			{
				const float AngleRad = (2.0f * PI * static_cast<float>(AngleIdx)) / static_cast<float>(NumAngles);
				const FVector Sample = Anchors[AnchorIdx] + FVector(FMath::Cos(AngleRad) * Dist, FMath::Sin(AngleRad) * Dist, 0.0f);

				FNavLocation NavPt;
				if (!NavSys->ProjectPointToNavigation(Sample, NavPt, FVector(120.0f, 120.0f, 200.0f)))
				{
					continue;
				}

				const FVector CandLoc = NavPt.Location;
				const float MoveDist = FVector::Dist2D(PawnLoc, CandLoc);
				if (MoveDist < 200.0f || MoveDist > MaxRadius * 1.25f)
				{
					continue;
				}

				const float DistToTarget = FVector::Dist2D(CandLoc, TargetRefLoc);
				if (DistToTarget < 180.0f)
				{
					continue;
				}

				// Strongly penalize head-on lane: points directly in front of the player's aim AND along the straight-in ray!
				const FVector TargetToCand = FVector(CandLoc.X - TargetRefLoc.X, CandLoc.Y - TargetRefLoc.Y, 0.0f).GetSafeNormal();
				const float InPlayerFrontCone = bHaveLiveTarget ? FVector::DotProduct(TargetForward2D, TargetToCand) : 0.0f;
				const FVector MoveDir = FVector(CandLoc.X - PawnLoc.X, CandLoc.Y - PawnLoc.Y, 0.0f).GetSafeNormal();
				const float StraightChargeAlignment = FMath::Max(0.0f, FVector::DotProduct(MoveDir, ToTarget2D));
				const float LateralFactor = FMath::Abs(FVector::DotProduct(MoveDir, RightDir));

				float FrontConePenalty = 0.0f;
				if (InPlayerFrontCone > 0.65f)
				{
					FrontConePenalty = (InPlayerFrontCone - 0.65f) * 1400.0f;
				}
				const float HeadOnChargePenalty = (StraightChargeAlignment > 0.85f && CurrentDist > 500.0f) ? 450.0f : 0.0f;

				// Reward lateral flanking angles, squad pincer side assignment, and closing toward shotgun range
				const float SignedLateral = FVector::DotProduct(MoveDir, RightDir);
				const float SquadSideBonus = (SquadFlankSign != 0) ? (SignedLateral * static_cast<float>(SquadFlankSign) * 280.0f) : 0.0f;
				float AllyCrowdPenalty = 0.0f;
				for (const FVector& AllyLoc : AllyLocations)
				{
					const float AllyDist = FVector::Dist2D(CandLoc, AllyLoc);
					if (AllyDist < 200.0f)
					{
						AllyCrowdPenalty += (200.0f - AllyDist) * 3.5f;
					}
				}
				const float SideArcBonus = (1.0f - FMath::Abs(InPlayerFrontCone)) * 420.0f + LateralFactor * 380.0f + SquadSideBonus;
				const float CloseGain = FMath::Clamp(CurrentDist - DistToTarget, -250.0f, 800.0f) * 0.75f;
				const float IdealRangePenalty = FMath::Abs(DistToTarget - IdealShotgunRange) * 0.45f;

				const FVector CandEye = CandLoc + FVector(0.0f, 0.0f, 65.0f);
				FHitResult Hit;
				const bool bOccluded = World->LineTraceSingleByChannel(Hit, CandEye, TargetEye, ECC_Visibility, TraceParams);

				// When already within striking distance of shotgun range, strongly prioritize spots that land
				// inside PreferredMaxRange WITH clear LOS so AttackCloseRange preconditions succeed immediately;
				// when still far away, prefer occluded side-cover stepping stones!
				float SightBonus = 0.0f;
				if (CurrentDist <= PreferredMaxRange + 350.0f)
				{
					const bool bWithinShotgunBand = (DistToTarget <= PreferredMaxRange && DistToTarget >= 180.0f);
					if (!bOccluded && bWithinShotgunBand)
					{
						SightBonus = 520.0f;
					}
					else if (!bOccluded)
					{
						SightBonus = 220.0f;
					}
					else
					{
						SightBonus = -260.0f;
					}
				}
				else if (DistToTarget <= PreferredMaxRange + 120.0f)
				{
					SightBonus = bOccluded ? -220.0f : 320.0f;
				}
				else
				{
					SightBonus = bOccluded ? 260.0f : 0.0f;
				}

				const float TravelPenalty = MoveDist * 0.28f;
				const float Score = SideArcBonus + CloseGain + SightBonus - IdealRangePenalty - FrontConePenalty - HeadOnChargePenalty - TravelPenalty - AllyCrowdPenalty;

				if (Score > BestScore)
				{
					BestScore = Score;
					BestLoc = CandLoc;
					bFound = true;
				}
			}
		}
	}

	if (bFound)
	{
		OutFlankLocation = BestLoc;
		return true;
	}

	return FindFlankPosition(AIController, TargetActor, LastKnownLocation, bHasLastKnownLocation, SearchRadius, OutFlankLocation);
}

bool UGOAPPlannerComponent::FindSuppressAdvancePosition(
	AAIController* AIController,
	AActor* TargetActor,
	const FVector& LastKnownLocation,
	bool bHasLastKnownLocation,
	float StepDistance,
	FVector& OutAdvanceLocation) const
{
	OutAdvanceLocation = FVector::ZeroVector;

	if (!IsValid(AIController))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!IsValid(NavSys))
	{
		return false;
	}

	const bool bHaveLiveTarget = IsValid(TargetActor);
	FVector TargetRefLoc = LastKnownLocation;
	if (bHaveLiveTarget)
	{
		TargetRefLoc = TargetActor->GetActorLocation();
	}
	else if (!bHasLastKnownLocation)
	{
		return false;
	}

	const FVector PawnLoc = ControlledPawn->GetActorLocation();
	const FVector ToTarget = FVector(TargetRefLoc.X - PawnLoc.X, TargetRefLoc.Y - PawnLoc.Y, 0.0f);
	const float CurrentDist = ToTarget.Size();
	const FVector ForwardDir = (CurrentDist > KINDA_SMALL_NUMBER) ? (ToTarget / CurrentDist) : ControlledPawn->GetActorForwardVector();
	const FVector RightDir = FVector(-ForwardDir.Y, ForwardDir.X, 0.0f);

	const float DesiredAdvance = FMath::Clamp(StepDistance, 220.0f, FMath::Max(220.0f, CurrentDist - 260.0f));
	const float LateralOffsets[3] = { 0.0f, 160.0f, -160.0f };

	for (float Lat : LateralOffsets)
	{
		const FVector Candidate = PawnLoc + ForwardDir * DesiredAdvance + RightDir * Lat;
		FNavLocation Projected;
		if (NavSys->ProjectPointToNavigation(Candidate, Projected, FVector(160.0f, 160.0f, 250.0f)))
		{
			if (FVector::Dist2D(PawnLoc, Projected.Location) >= 120.0f)
			{
				OutAdvanceLocation = Projected.Location;
				return true;
			}
		}
	}

	FNavLocation ProjectedTarget;
	if (NavSys->ProjectPointToNavigation(TargetRefLoc, ProjectedTarget, FVector(250.0f, 250.0f, 250.0f)))
	{
		OutAdvanceLocation = ProjectedTarget.Location;
		return true;
	}

	return false;
}

bool UGOAPPlannerComponent::FireLineTraceShot(
	AAIController* AIController,
	AActor* TargetActor,
	float SpreadHalfAngleDeg,
	float BulletDamage,
	float MaxRange,
	bool bDrawDebugTrace,
	FVector& OutImpactPoint) const
{
	OutImpactPoint = FVector::ZeroVector;

	if (!IsValid(AIController))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	const FVector PawnForward = ControlledPawn->GetActorForwardVector();
	const FVector TraceStart = ControlledPawn->GetActorLocation() + FVector(0.0f, 0.0f, 55.0f) + PawnForward * 45.0f;

	FVector AimDir = PawnForward;
	if (IsValid(TargetActor))
	{
		const FVector AimTarget = TargetActor->GetActorLocation() + FVector(0.0f, 0.0f, 40.0f);
		AimDir = (AimTarget - TraceStart).GetSafeNormal();
	}

	// Apply realistic angular weapon spread so the bot can miss shots
	const float ConeHalfAngleRad = FMath::DegreesToRadians(FMath::Max(0.0f, SpreadHalfAngleDeg));
	const FVector ShotDir = FMath::VRandCone(AimDir, ConeHalfAngleRad);
	const float EffectiveRange = FMath::Max(500.0f, MaxRange);
	const FVector TraceEnd = TraceStart + ShotDir * EffectiveRange;

	FCollisionQueryParams Params(SCENE_QUERY_STAT(GOAPBotWeaponTrace), true);
	Params.AddIgnoredActor(ControlledPawn);

	// Trace against WorldStatic, WorldDynamic (walls/cover crates), AND Pawn (player capsule)
	// so bullets are stopped by cover AND reliably hit BP_PlayerCharacter's Pawn capsule
	FCollisionObjectQueryParams ObjParams;
	ObjParams.AddObjectTypesToQuery(ECC_WorldStatic);
	ObjParams.AddObjectTypesToQuery(ECC_WorldDynamic);
	ObjParams.AddObjectTypesToQuery(ECC_Pawn);

	FHitResult Hit;
	const bool bHit = World->LineTraceSingleByObjectType(Hit, TraceStart, TraceEnd, ObjParams, Params);
	OutImpactPoint = bHit ? Hit.ImpactPoint : TraceEnd;

	const bool bHitTarget = bHit && IsValid(Hit.GetActor()) && (Hit.GetActor() == TargetActor);

	if (bDrawDebugTrace)
	{
		const FColor LineColor = bHitTarget ? FColor::Red : FColor::Orange;
		DrawDebugLine(World, TraceStart, OutImpactPoint, LineColor, false, 0.45f, 0, 1.5f);
		if (bHit)
		{
			DrawDebugPoint(World, OutImpactPoint, 8.0f, LineColor, false, 0.45f);
		}
	}

	// Reuse the existing character damage system via UGameplayStatics::ApplyDamage (triggers EventAnyDamage)
	if (bHit && IsValid(Hit.GetActor()) && BulletDamage > 0.0f)
	{
		UGameplayStatics::ApplyDamage(
			Hit.GetActor(),
			BulletDamage,
			AIController,
			ControlledPawn,
			UDamageType::StaticClass()
		);
	}

	return bHitTarget;
}

void UGOAPPlannerComponent::ShutdownAndDestroyAIController(AAIController* AIController)
{
	if (!IsValid(AIController))
	{
		return;
	}

	// Remove from global squad coordinator before teardown
	UnregisterSquadMember(AIController);

	if (UWorld* World = AIController->GetWorld())
	{
		// 1. Abort any active GameplayBehaviors on the dying pawn so Smart Object tasks release their slots cleanly
		if (APawn* DyingPawn = AIController->GetPawn())
		{
			StopActiveGameplayBehaviors(DyingPawn);
		}

		// 2. Wipe all active timers & latent actions (Delay, AIMoveTo, etc.) owned by this controller
		World->GetTimerManager().ClearAllTimersForObject(AIController);
		World->GetLatentActionManager().RemoveActionsForObject(AIController);
	}

	// 3. Stop BrainComponent (StateTree / BehaviorTree) if running
	if (UBrainComponent* Brain = AIController->GetBrainComponent())
	{
		Brain->StopLogic(TEXT("BotDied"));
		Brain->Deactivate();
		Brain->SetComponentTickEnabled(false);
	}

	// 4. Forget all perception stimuli & deactivate AIPerceptionComponent
	if (UAIPerceptionComponent* Perception = AIController->GetAIPerceptionComponent())
	{
		Perception->ForgetAll();
		Perception->Deactivate();
		Perception->SetComponentTickEnabled(false);
	}

	// 5. Stop movement, clear focus, disable tick, unpossess ragdoll pawn, and ACTUALLY destroy in C++
	// (Note: Blueprint K2_DestroyActor is an intentional no-op on AController, whereas C++ Destroy() removes it!)
	AIController->StopMovement();
	AIController->ClearFocus(EAIFocusPriority::Gameplay);
	AIController->SetActorTickEnabled(false);
	AIController->UnPossess();
	AIController->Destroy();
}

bool UGOAPPlannerComponent::FindAndClaimNearestSmartObject(
	AAIController* AIController,
	float SearchRadius,
	FGameplayTagQuery ActivityRequirements,
	FSmartObjectClaimHandle& OutClaimHandle,
	FTransform& OutSlotTransform,
	AActor*& OutSmartObjectOwner)
{
	return FindAndClaimBestSmartObject(
		AIController,
		SearchRadius,
		ActivityRequirements,
		nullptr,
		nullptr,
		0.0f,
		OutClaimHandle,
		OutSlotTransform,
		OutSmartObjectOwner);
}

bool UGOAPPlannerComponent::FindAndClaimBestSmartObject(
	AAIController* AIController,
	float SearchRadius,
	FGameplayTagQuery ActivityRequirements,
	AActor* ExcludedSmartObjectOwner,
	AActor* ThreatActor,
	float MinPreferredDistFromThreat,
	FSmartObjectClaimHandle& OutClaimHandle,
	FTransform& OutSlotTransform,
	AActor*& OutSmartObjectOwner)
{
	OutClaimHandle.Invalidate();
	OutSlotTransform = FTransform::Identity;
	OutSmartObjectOwner = nullptr;

	if (!IsValid(AIController))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	USmartObjectSubsystem* SmartObjectSubsystem = USmartObjectSubsystem::GetCurrent(World);
	if (!IsValid(SmartObjectSubsystem))
	{
		return false;
	}

	const float EffectiveRadius = FMath::Max(150.0f, SearchRadius);
	const FVector PawnLocation = ControlledPawn->GetActorLocation();
	const FVector SearchExtent(EffectiveRadius, EffectiveRadius, FMath::Min(EffectiveRadius, 600.0f));

	FSmartObjectRequestFilter Filter;
	Filter.ClaimPriority = ESmartObjectClaimPriority::Normal;
	Filter.BehaviorDefinitionClasses = { UGameplayBehaviorSmartObjectBehaviorDefinition::StaticClass() };
	Filter.ActivityRequirements = ActivityRequirements;
	if (const IGameplayTagAssetInterface* TagAsset = Cast<const IGameplayTagAssetInterface>(ControlledPawn))
	{
		TagAsset->GetOwnedGameplayTags(Filter.UserTags);
	}

	const FSmartObjectRequest Request(FBox::BuildAABB(PawnLocation, SearchExtent), Filter);
	const FSmartObjectActorUserData ActorUserData(ControlledPawn);
	const FConstStructView UserDataView = FConstStructView::Make(ActorUserData);

	TArray<FSmartObjectRequestResult> Results;
	if (!SmartObjectSubsystem->FindSmartObjects(Request, Results, UserDataView) || Results.IsEmpty())
	{
		return false;
	}

	struct FCandidateSlot
	{
		FSmartObjectRequestResult Result;
		FTransform SlotTransform;
		AActor* OwnerActor = nullptr;
		double ScoreCost = DBL_MAX;
	};

	const bool bHasThreat = IsValid(ThreatActor);
	const FVector ThreatLocation = bHasThreat ? ThreatActor->GetActorLocation() : FVector::ZeroVector;

	TArray<FCandidateSlot> Candidates;
	Candidates.Reserve(Results.Num());
	for (const FSmartObjectRequestResult& Res : Results)
	{
		if (!Res.IsValid())
		{
			continue;
		}
		if (SmartObjectSubsystem->GetSlotState(Res.SlotHandle) != ESmartObjectSlotState::Free)
		{
			continue;
		}
		const TOptional<FTransform> OptXf = SmartObjectSubsystem->GetSlotTransform(Res);
		if (!OptXf.IsSet())
		{
			continue;
		}
		const USmartObjectComponent* Comp = SmartObjectSubsystem->GetSmartObjectComponentByRequestResult(Res);
		AActor* OwnerActor = Comp ? Comp->GetOwner() : nullptr;

		// Skip recently vacated Smart Object so bots actually relocate instead of gluing to the same cover
		if (IsValid(ExcludedSmartObjectOwner) && OwnerActor == ExcludedSmartObjectOwner)
		{
			continue;
		}

		FTransform CleanXf = OptXf.GetValue();
		CleanXf.SetScale3D(FVector::OneVector);

		double Cost = FVector::Dist(PawnLocation, CleanXf.GetLocation());
		if (bHasThreat && MinPreferredDistFromThreat > 0.0f)
		{
			const double DistToThreat = FVector::Dist2D(CleanXf.GetLocation(), ThreatLocation);
			if (DistToThreat < MinPreferredDistFromThreat)
			{
				// Penalize cover slots that are closer than preferred engagement range
				Cost += (MinPreferredDistFromThreat - DistToThreat) * 2.5;
			}
		}

		Candidates.Add({ Res, CleanXf, OwnerActor, Cost });
	}

	Candidates.Sort([](const FCandidateSlot& A, const FCandidateSlot& B)
	{
		return A.ScoreCost < B.ScoreCost;
	});

	for (const FCandidateSlot& Cand : Candidates)
	{
		const FSmartObjectClaimHandle ClaimHandle = SmartObjectSubsystem->MarkSlotAsClaimed(
			Cand.Result.SlotHandle,
			ESmartObjectClaimPriority::Normal,
			UserDataView
		);
		if (ClaimHandle.IsValid())
		{
			OutClaimHandle = ClaimHandle;
			OutSlotTransform = Cand.SlotTransform;
			OutSmartObjectOwner = Cand.OwnerActor;
			return true;
		}
	}

	return false;
}

bool UGOAPPlannerComponent::ClaimSmartObjectOnActor(
	AAIController* AIController,
	AActor* SmartObjectActor,
	FSmartObjectClaimHandle& OutClaimHandle,
	FTransform& OutSlotTransform)
{
	OutClaimHandle.Invalidate();
	OutSlotTransform = FTransform::Identity;

	if (!IsValid(AIController) || !IsValid(SmartObjectActor))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	USmartObjectComponent* SOComp = SmartObjectActor->FindComponentByClass<USmartObjectComponent>();
	if (!IsValid(SOComp) || !SOComp->GetRegisteredHandle().IsValid())
	{
		return false;
	}

	USmartObjectSubsystem* SmartObjectSubsystem = USmartObjectSubsystem::GetCurrent(World);
	if (!IsValid(SmartObjectSubsystem))
	{
		return false;
	}

	FSmartObjectRequestFilter Filter;
	Filter.ClaimPriority = ESmartObjectClaimPriority::Normal;
	Filter.BehaviorDefinitionClasses = { UGameplayBehaviorSmartObjectBehaviorDefinition::StaticClass() };
	if (const IGameplayTagAssetInterface* TagAsset = Cast<const IGameplayTagAssetInterface>(ControlledPawn))
	{
		TagAsset->GetOwnedGameplayTags(Filter.UserTags);
	}

	const FSmartObjectActorUserData ActorUserData(ControlledPawn);
	const FConstStructView UserDataView = FConstStructView::Make(ActorUserData);

	TArray<FSmartObjectSlotHandle> SlotHandles;
	SmartObjectSubsystem->FindSlots(SOComp->GetRegisteredHandle(), Filter, SlotHandles, UserDataView);
	if (SlotHandles.IsEmpty())
	{
		return false;
	}

	const FVector PawnLocation = ControlledPawn->GetActorLocation();
	FSmartObjectSlotHandle BestSlot;
	FTransform BestXf = FTransform::Identity;
	double BestDistSq = DBL_MAX;

	for (const FSmartObjectSlotHandle& Slot : SlotHandles)
	{
		if (SmartObjectSubsystem->GetSlotState(Slot) != ESmartObjectSlotState::Free)
		{
			continue;
		}
		const TOptional<FTransform> OptXf = SmartObjectSubsystem->GetSlotTransform(Slot);
		if (!OptXf.IsSet())
		{
			continue;
		}
		FTransform CleanXf = OptXf.GetValue();
		CleanXf.SetScale3D(FVector::OneVector);
		const double DistSq = FVector::DistSquared(PawnLocation, CleanXf.GetLocation());
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			BestSlot = Slot;
			BestXf = CleanXf;
		}
	}

	if (!BestSlot.IsValid())
	{
		return false;
	}

	const FSmartObjectClaimHandle ClaimHandle = SmartObjectSubsystem->MarkSlotAsClaimed(
		BestSlot,
		ESmartObjectClaimPriority::Normal,
		UserDataView
	);
	if (!ClaimHandle.IsValid())
	{
		return false;
	}

	OutClaimHandle = ClaimHandle;
	OutSlotTransform = BestXf;
	return true;
}

bool UGOAPPlannerComponent::IsClaimStillActiveAndOwned(
	const AAIController* AIController,
	const FSmartObjectClaimHandle& ClaimHandle) const
{
	if (!ClaimHandle.IsValid() || !IsValid(AIController))
	{
		return false;
	}

	UWorld* World = AIController->GetWorld();
	if (!IsValid(World) || World->bIsTearingDown || World->IsUnreachable())
	{
		return false;
	}

	USmartObjectSubsystem* SmartObjectSubsystem = USmartObjectSubsystem::GetCurrent(World);
	if (!IsValid(SmartObjectSubsystem))
	{
		return false;
	}

	if (!SmartObjectSubsystem->IsClaimedSmartObjectValid(ClaimHandle) ||
		!SmartObjectSubsystem->IsSmartObjectSlotValid(ClaimHandle.SlotHandle))
	{
		return false;
	}

	const ESmartObjectSlotState SlotState = SmartObjectSubsystem->GetSlotState(ClaimHandle.SlotHandle);
	if (SlotState != ESmartObjectSlotState::Claimed && SlotState != ESmartObjectSlotState::Occupied)
	{
		return false;
	}

	// Verify ownership via slot UserData so a stale handle can never touch a slot reclaimed by another bot!
	const APawn* ControlledPawn = AIController->GetPawn();
	bool bOwnershipMatches = true;
	const bool bReadOk = SmartObjectSubsystem->ReadSlotData(
		ClaimHandle.SlotHandle,
		[ControlledPawn, &bOwnershipMatches](FConstSmartObjectSlotView SlotView)
		{
			if (!SlotView.IsValid())
			{
				bOwnershipMatches = false;
				return;
			}
			const ESmartObjectSlotState ViewState = SlotView.GetState();
			if (ViewState != ESmartObjectSlotState::Claimed && ViewState != ESmartObjectSlotState::Occupied)
			{
				bOwnershipMatches = false;
				return;
			}
			if (IsValid(ControlledPawn))
			{
				if (const FSmartObjectActorUserData* ActorUser = SlotView.GetUserData().GetPtr<FSmartObjectActorUserData>())
				{
					if (ActorUser->UserActor.IsValid() && ActorUser->UserActor.Get() != ControlledPawn)
					{
						bOwnershipMatches = false;
					}
				}
			}
		});

	return bReadOk && bOwnershipMatches;
}

bool UGOAPPlannerComponent::ReleaseSmartObjectClaim(
	AAIController* AIController,
	FSmartObjectClaimHandle& ClaimHandle)
{
	if (!ClaimHandle.IsValid())
	{
		return false;
	}

	// Copy and immediately invalidate the caller's handle FIRST to guarantee re-entrancy safety!
	const FSmartObjectClaimHandle LocalHandle = ClaimHandle;
	ClaimHandle.Invalidate();

	if (!IsClaimStillActiveAndOwned(AIController, LocalHandle))
	{
		UE_LOG(LogGOAPPlanner, Verbose,
			TEXT("[SmartObject] Skipped redundant MarkSlotAsFree on already-free/unowned/tearing-down handle for %s"),
			IsValid(AIController) ? *AIController->GetName() : TEXT("NullController"));
		return false;
	}

	UWorld* World = AIController->GetWorld();
	USmartObjectSubsystem* SmartObjectSubsystem = IsValid(World) ? USmartObjectSubsystem::GetCurrent(World) : nullptr;
	if (!IsValid(SmartObjectSubsystem))
	{
		return false;
	}

	return SmartObjectSubsystem->MarkSlotAsFree(LocalHandle);
}

bool UGOAPPlannerComponent::AbortAndReleaseSmartObject(
	AAIController* AIController,
	FSmartObjectClaimHandle& ClaimHandle)
{
	// 1. Copy and invalidate caller's handle BEFORE stopping behaviors so any synchronous
	//    OnSmartObjectTaskFinished callback cannot re-enter and double-release!
	const FSmartObjectClaimHandle LocalHandle = ClaimHandle;
	ClaimHandle.Invalidate();

	if (!IsValid(AIController))
	{
		return false;
	}

	// 2. Abort active GameplayBehavior first: if UAITask_UseGameplayBehaviorSmartObject was running,
	//    its OnDestroy() cleanly calls MarkSlotAsFree() exactly once!
	if (APawn* ControlledPawn = AIController->GetPawn())
	{
		StopActiveGameplayBehaviors(ControlledPawn);
	}

	// 3. Only if the slot is STILL claimed and owned by us (e.g. bot aborted/died during approach
	//    before UAITask started), release it cleanly here.
	FSmartObjectClaimHandle RemainingHandle = LocalHandle;
	return ReleaseSmartObjectClaim(AIController, RemainingHandle);
}

bool UGOAPPlannerComponent::IsSmartObjectClaimValid(
	AAIController* AIController,
	const FSmartObjectClaimHandle& ClaimHandle) const
{
	return IsClaimStillActiveAndOwned(AIController, ClaimHandle);
}

bool UGOAPPlannerComponent::GetClaimedSmartObjectSlotTransform(
	AAIController* AIController,
	const FSmartObjectClaimHandle& ClaimHandle,
	FTransform& OutSlotTransform) const
{
	OutSlotTransform = FTransform::Identity;
	if (!ClaimHandle.IsValid() || !IsValid(AIController))
	{
		return false;
	}

	UWorld* World = AIController->GetWorld();
	if (!IsValid(World))
	{
		return false;
	}

	USmartObjectSubsystem* SmartObjectSubsystem = USmartObjectSubsystem::GetCurrent(World);
	if (!IsValid(SmartObjectSubsystem))
	{
		return false;
	}

	const TOptional<FTransform> OptXf = SmartObjectSubsystem->GetSlotTransform(ClaimHandle);
	if (!OptXf.IsSet())
	{
		return false;
	}

	OutSlotTransform = OptXf.GetValue();
	OutSlotTransform.SetScale3D(FVector::OneVector);
	return true;
}

void UGOAPPlannerComponent::StopActiveGameplayBehaviors(AActor* Avatar)
{
	if (!IsValid(Avatar))
	{
		return;
	}

	UWorld* World = Avatar->GetWorld();
	if (!IsValid(World))
	{
		return;
	}

	if (UGameplayBehaviorSubsystem* BehaviorSubsystem = UGameplayBehaviorSubsystem::GetCurrent(World))
	{
		BehaviorSubsystem->StopBehavior(*Avatar, nullptr);
	}
}

// =============================================================================
// F.E.A.R. Global Squad Coordinator, Liveliness & Dynamic Awareness
// =============================================================================

void UGOAPPlannerComponent::RegisterSquadMember(AAIController* AIController, FName ArchetypeName)
{
	if (!IsValid(AIController))
	{
		return;
	}

	FGOAPWorldSquadState* State = FindOrCreateSquadState(AIController->GetWorld());
	if (!State)
	{
		return;
	}

	for (FGOAPSquadMemberEntry& Entry : State->Members)
	{
		if (Entry.Controller.Get() == AIController)
		{
			if (!ArchetypeName.IsNone())
			{
				Entry.ArchetypeName = ArchetypeName;
			}
			return;
		}
	}

	FGOAPSquadMemberEntry NewEntry;
	NewEntry.Controller = AIController;
	NewEntry.ArchetypeName = ArchetypeName;
	State->Members.Add(NewEntry);
}

void UGOAPPlannerComponent::UnregisterSquadMember(AAIController* AIController)
{
	if (!IsValid(AIController))
	{
		return;
	}

	UWorld* World = AIController->GetWorld();
	if (!IsValid(World))
	{
		return;
	}

	if (FGOAPWorldSquadState* State = GetWorldSquadRegistry().Find(World))
	{
		State->Members.RemoveAll([AIController](const FGOAPSquadMemberEntry& E)
		{
			return !E.Controller.IsValid() || E.Controller.Get() == AIController;
		});
	}
}

void UGOAPPlannerComponent::ReportEnemySpottedToSquad(
	AAIController* Spotter,
	AActor* TargetActor,
	const FVector& EnemyLocation,
	float AlertRadius,
	TArray<AAIController*>& OutAlertedAllies)
{
	OutAlertedAllies.Reset();
	if (!IsValid(Spotter) || !IsValid(TargetActor))
	{
		return;
	}

	APawn* SpotterPawn = Spotter->GetPawn();
	UWorld* World = Spotter->GetWorld();
	if (!IsValid(SpotterPawn) || !IsValid(World))
	{
		return;
	}

	FGOAPWorldSquadState* State = FindOrCreateSquadState(World);
	if (!State)
	{
		return;
	}

	const FVector SpotterLoc = SpotterPawn->GetActorLocation();
	const float MaxDistSq = FMath::Square(FMath::Max(300.0f, AlertRadius));

	for (const FGOAPSquadMemberEntry& Entry : State->Members)
	{
		AAIController* AllyCtrl = Entry.Controller.Get();
		if (!IsValid(AllyCtrl) || AllyCtrl == Spotter)
		{
			continue;
		}

		APawn* AllyPawn = AllyCtrl->GetPawn();
		if (!IsValid(AllyPawn))
		{
			continue;
		}

		if (FVector::DistSquared2D(SpotterLoc, AllyPawn->GetActorLocation()) <= MaxDistSq)
		{
			OutAlertedAllies.Add(AllyCtrl);
		}
	}
}

void UGOAPPlannerComponent::NotifySquadMemberDied(
	AAIController* DeadController,
	float AlertRadius,
	TArray<AAIController*>& OutSurvivingAllies)
{
	OutSurvivingAllies.Reset();
	if (!IsValid(DeadController))
	{
		return;
	}

	UWorld* World = DeadController->GetWorld();
	APawn* DeadPawn = DeadController->GetPawn();
	const bool bHasDeadLoc = IsValid(DeadPawn);
	const FVector DeadLoc = bHasDeadLoc ? DeadPawn->GetActorLocation() : FVector::ZeroVector;

	UnregisterSquadMember(DeadController);

	FGOAPWorldSquadState* State = FindOrCreateSquadState(World);
	if (!State)
	{
		return;
	}

	const float MaxDistSq = FMath::Square(FMath::Max(300.0f, AlertRadius));
	for (FGOAPSquadMemberEntry& Entry : State->Members)
	{
		AAIController* AllyCtrl = Entry.Controller.Get();
		if (!IsValid(AllyCtrl))
		{
			continue;
		}
		// Reset role so surviving squad dynamically re-balances on next tick!
		Entry.Role = EGOAPSquadRole::None;
		Entry.FlankSign = 0;

		if (APawn* AllyPawn = AllyCtrl->GetPawn())
		{
			if (!bHasDeadLoc || FVector::DistSquared2D(DeadLoc, AllyPawn->GetActorLocation()) <= MaxDistSq)
			{
				OutSurvivingAllies.Add(AllyCtrl);
			}
		}
	}
}

EGOAPSquadRole UGOAPPlannerComponent::AssignAndGetSquadRole(
	AAIController* AIController,
	AActor* TargetActor,
	FName ArchetypeName,
	int32& OutFlankSign,
	int32& OutActiveSquadSize)
{
	OutFlankSign = 0;
	OutActiveSquadSize = 1;

	if (!IsValid(AIController))
	{
		return EGOAPSquadRole::None;
	}

	RegisterSquadMember(AIController, ArchetypeName);

	APawn* SelfPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	FGOAPWorldSquadState* State = FindOrCreateSquadState(World);
	if (!IsValid(SelfPawn) || !State)
	{
		return EGOAPSquadRole::Assault;
	}

	// Cluster nearby living squadmates within 2000 cm into an active tactical squad
	const FVector SelfLoc = SelfPawn->GetActorLocation();
	const float ClusterRadiusSq = FMath::Square(2000.0f);
	TArray<int32> SquadIndices;
	for (int32 i = 0; i < State->Members.Num(); ++i)
	{
		AAIController* Ctrl = State->Members[i].Controller.Get();
		APawn* P = IsValid(Ctrl) ? Ctrl->GetPawn() : nullptr;
		if (IsValid(P) && FVector::DistSquared2D(SelfLoc, P->GetActorLocation()) <= ClusterRadiusSq)
		{
			SquadIndices.Add(i);
		}
	}

	OutActiveSquadSize = FMath::Max(1, SquadIndices.Num());
	if (SquadIndices.Num() <= 1)
	{
		for (FGOAPSquadMemberEntry& E : State->Members)
		{
			if (E.Controller.Get() == AIController)
			{
				const FString ArchStr = E.ArchetypeName.ToString().ToLower();
				E.Role = ArchStr.Contains(TEXT("machine")) ? EGOAPSquadRole::Suppressor : EGOAPSquadRole::Assault;
				E.FlankSign = (E.FlankSign != 0) ? E.FlankSign : (FMath::RandBool() ? 1 : -1);
				OutFlankSign = E.FlankSign;
				return E.Role;
			}
		}
		return EGOAPSquadRole::Assault;
	}

	// Choose the best Suppressor in the cluster (prefer Machine_Gunner, else Rifleman, else closest to threat)
	int32 BestSuppressorMemberIdx = INDEX_NONE;
	float BestSuppressorScore = -FLT_MAX;
	const FVector TargetLoc = IsValid(TargetActor) ? TargetActor->GetActorLocation() : SelfLoc;

	for (int32 MemberIdx : SquadIndices)
	{
		const FGOAPSquadMemberEntry& E = State->Members[MemberIdx];
		APawn* P = E.Controller->GetPawn();
		const FString ArchLower = E.ArchetypeName.ToString().ToLower();
		float Score = 0.0f;
		if (ArchLower.Contains(TEXT("machine")))
		{
			Score += 1000.0f;
		}
		else if (ArchLower.Contains(TEXT("rifle")))
		{
			Score += 400.0f;
		}
		else if (ArchLower.Contains(TEXT("shotgun")))
		{
			Score -= 300.0f; // Shotgunners strongly prefer Flanking over Suppressing
		}
		if (IsValid(P))
		{
			Score -= FVector::Dist2D(P->GetActorLocation(), TargetLoc) * 0.15f;
		}
		if (Score > BestSuppressorScore)
		{
			BestSuppressorScore = Score;
			BestSuppressorMemberIdx = MemberIdx;
		}
	}

	// Assign roles across the cluster: 1 Suppressor + alternating FlankerLeft (-1) / FlankerRight (+1)
	int32 NextFlankToggle = -1;
	for (int32 MemberIdx : SquadIndices)
	{
		FGOAPSquadMemberEntry& E = State->Members[MemberIdx];
		if (MemberIdx == BestSuppressorMemberIdx)
		{
			E.Role = EGOAPSquadRole::Suppressor;
			E.FlankSign = 0;
		}
		else
		{
			E.FlankSign = NextFlankToggle;
			E.Role = (NextFlankToggle < 0) ? EGOAPSquadRole::FlankerLeft : EGOAPSquadRole::FlankerRight;
			NextFlankToggle = -NextFlankToggle;
		}
	}

	for (const FGOAPSquadMemberEntry& E : State->Members)
	{
		if (E.Controller.Get() == AIController)
		{
			OutFlankSign = E.FlankSign;
			return E.Role;
		}
	}

	return EGOAPSquadRole::Assault;
}

bool UGOAPPlannerComponent::CanEmitSquadCallout(
	AAIController* AIController,
	float BotCooldownSeconds,
	float GlobalSquadCooldownSeconds)
{
	if (!IsValid(AIController))
	{
		return false;
	}

	UWorld* World = AIController->GetWorld();
	FGOAPWorldSquadState* State = FindOrCreateSquadState(World);
	if (!IsValid(World) || !State)
	{
		return false;
	}

	const double Now = World->GetTimeSeconds();
	const double GlobalCd = FMath::Max(0.25f, GlobalSquadCooldownSeconds);
	if ((Now - State->LastGlobalCalloutTime) < GlobalCd)
	{
		return false;
	}

	FGOAPSquadMemberEntry* SelfEntry = nullptr;
	for (FGOAPSquadMemberEntry& E : State->Members)
	{
		if (E.Controller.Get() == AIController)
		{
			SelfEntry = &E;
			break;
		}
	}

	if (!SelfEntry)
	{
		RegisterSquadMember(AIController, NAME_None);
		SelfEntry = State->Members.Num() > 0 ? &State->Members.Last() : nullptr;
	}

	if (!SelfEntry)
	{
		return false;
	}

	const double BotCd = FMath::Max(0.5f, BotCooldownSeconds);
	if ((Now - SelfEntry->LastCalloutTime) < BotCd)
	{
		return false;
	}

	SelfEntry->LastCalloutTime = Now;
	State->LastGlobalCalloutTime = Now;
	return true;
}

bool UGOAPPlannerComponent::IsCoverPositionCompromised(
	AAIController* AIController,
	AActor* ThreatActor,
	float PointBlankRadius) const
{
	if (!IsValid(AIController) || !IsValid(ThreatActor))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	const FVector PawnLoc = ControlledPawn->GetActorLocation();
	const FVector ThreatLoc = ThreatActor->GetActorLocation();
	const float Dist2D = FVector::Dist2D(PawnLoc, ThreatLoc);
	if (Dist2D <= FMath::Max(150.0f, PointBlankRadius))
	{
		return true; // Threat rushed straight into our cover
	}

	// Check crouch-height occlusion from Threat eye to our crouched body (Z + 45 cm):
	// If the threat has a clear unobstructed line of sight to our cover body, our cover has been flanked!
	const FVector ThreatEye = ThreatLoc + FVector(0.0f, 0.0f, 65.0f);
	const FVector BotBody = PawnLoc + FVector(0.0f, 0.0f, 45.0f);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(GOAPCoverCompromisedTrace), true);
	Params.AddIgnoredActor(ThreatActor);

	FHitResult Hit;
	const bool bHit = World->LineTraceSingleByChannel(Hit, ThreatEye, BotBody, ECC_Visibility, Params);
	if (!bHit)
	{
		return true;
	}

	return Hit.GetActor() == ControlledPawn;
}

bool UGOAPPlannerComponent::HasClearLineOfSightToLocation(
	AAIController* AIController,
	const FVector& TargetLocation) const
{
	if (!IsValid(AIController))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	const FVector Start = ControlledPawn->GetActorLocation() + FVector(0.0f, 0.0f, 60.0f);
	const FVector End = TargetLocation + FVector(0.0f, 0.0f, 55.0f);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(GOAPLocationLOSTrace), true);
	Params.AddIgnoredActor(ControlledPawn);

	FHitResult Hit;
	const bool bHit = World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params);
	if (!bHit)
	{
		return true;
	}

	// Consider unobstructed if trace gets within 85 cm of the corner/last-known spot
	return FVector::DistSquared(Hit.ImpactPoint, End) <= FMath::Square(85.0f);
}

bool UGOAPPlannerComponent::FindTacticalStrafePosition(
	AAIController* AIController,
	AActor* TargetActor,
	int32 PreferredSideSign,
	float StrafeDistance,
	FVector& OutStrafeLocation) const
{
	OutStrafeLocation = FVector::ZeroVector;
	if (!IsValid(AIController) || !IsValid(TargetActor))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!IsValid(NavSys))
	{
		return false;
	}

	const FVector PawnLoc = ControlledPawn->GetActorLocation();
	const FVector TargetLoc = TargetActor->GetActorLocation();
	const FVector TargetEye = TargetLoc + FVector(0.0f, 0.0f, 50.0f);
	const FVector ToTarget2D = FVector(TargetLoc.X - PawnLoc.X, TargetLoc.Y - PawnLoc.Y, 0.0f).GetSafeNormal();
	if (ToTarget2D.IsNearlyZero())
	{
		return false;
	}
	const FVector RightDir = FVector(-ToTarget2D.Y, ToTarget2D.X, 0.0f);

	const float PrimarySign = (PreferredSideSign != 0)
		? static_cast<float>(FMath::Sign(PreferredSideSign))
		: (FMath::RandBool() ? 1.0f : -1.0f);
	const float Step = FMath::Clamp(StrafeDistance, 200.0f, 450.0f);

	TArray<FVector> AllyLocations;
	GatherNearbyAllyLocations(AIController, 1600.0f, AllyLocations);

	FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(GOAPStrafeTrace), true);
	TraceParams.AddIgnoredActor(ControlledPawn);
	TraceParams.AddIgnoredActor(TargetActor);

	// Try lateral & diagonal strafe offsets: preferred side first, then opposite side
	const FVector CandidateOffsets[6] = {
		RightDir * (PrimarySign * Step),
		RightDir * (PrimarySign * Step * 0.85f) - ToTarget2D * (Step * 0.35f),
		RightDir * (PrimarySign * Step * 0.85f) + ToTarget2D * (Step * 0.25f),
		RightDir * (-PrimarySign * Step),
		RightDir * (-PrimarySign * Step * 0.85f) - ToTarget2D * (Step * 0.35f),
		RightDir * (-PrimarySign * Step * 0.85f) + ToTarget2D * (Step * 0.25f),
	};

	bool bFound = false;
	float BestScore = -FLT_MAX;
	FVector BestLoc = FVector::ZeroVector;

	for (int32 i = 0; i < 6; ++i)
	{
		FNavLocation NavPt;
		if (!NavSys->ProjectPointToNavigation(PawnLoc + CandidateOffsets[i], NavPt, FVector(120.0f, 120.0f, 200.0f)))
		{
			continue;
		}
		const FVector Cand = NavPt.Location;
		if (FVector::Dist2D(PawnLoc, Cand) < 150.0f)
		{
			continue;
		}
		const float DistToTarget = FVector::Dist2D(Cand, TargetLoc);
		if (DistToTarget < 220.0f)
		{
			continue;
		}

		FHitResult Hit;
		const bool bBlocked = World->LineTraceSingleByChannel(Hit, Cand + FVector(0.0f, 0.0f, 60.0f), TargetEye, ECC_Visibility, TraceParams);
		float Score = bBlocked ? -150.0f : 350.0f;
		Score -= static_cast<float>(i) * 35.0f;

		for (const FVector& AllyLoc : AllyLocations)
		{
			const float AllyDist = FVector::Dist2D(Cand, AllyLoc);
			if (AllyDist < 180.0f)
			{
				Score -= (180.0f - AllyDist) * 4.0f;
			}
		}

		if (Score > BestScore)
		{
			BestScore = Score;
			BestLoc = Cand;
			bFound = true;
		}
	}

	if (bFound)
	{
		OutStrafeLocation = BestLoc;
		return true;
	}
	return false;
}

void UGOAPPlannerComponent::EnsureHearingSenseConfigured(AAIController* AIController, float HearingRange)
{
	if (!IsValid(AIController))
	{
		return;
	}

	UAIPerceptionComponent* Perception = AIController->FindComponentByClass<UAIPerceptionComponent>();
	if (!IsValid(Perception))
	{
		return;
	}

	const FAISenseID HearingID = UAISense::GetSenseID<UAISense_Hearing>();
	if (Perception->GetSenseConfig(HearingID) != nullptr)
	{
		return;
	}

	UAISenseConfig_Hearing* HearingCfg = NewObject<UAISenseConfig_Hearing>(Perception);
	if (!IsValid(HearingCfg))
	{
		return;
	}

	HearingCfg->HearingRange = FMath::Max(600.0f, HearingRange);
	HearingCfg->SetMaxAge(5.0f);
	HearingCfg->DetectionByAffiliation.bDetectEnemies = true;
	HearingCfg->DetectionByAffiliation.bDetectNeutrals = true;
	HearingCfg->DetectionByAffiliation.bDetectFriendlies = true;

	Perception->ConfigureSense(*HearingCfg);
	Perception->RequestStimuliListenerUpdate();
}

void UGOAPPlannerComponent::EmitCombatNoise(AActor* NoiseMaker, float Loudness, float MaxRange)
{
	if (!IsValid(NoiseMaker))
	{
		return;
	}

	UWorld* World = NoiseMaker->GetWorld();
	if (!IsValid(World))
	{
		return;
	}

	UAISense_Hearing::ReportNoiseEvent(
		World,
		NoiseMaker->GetActorLocation(),
		FMath::Clamp(Loudness, 0.1f, 3.0f),
		NoiseMaker,
		FMath::Max(400.0f, MaxRange),
		FName(TEXT("Gunshot"))
	);
}

bool UGOAPPlannerComponent::FindReloadEvadePosition(
	AAIController* AIController,
	AActor* ThreatActor,
	float DesiredDistance,
	FVector& OutMoveLocation) const
{
	OutMoveLocation = FVector::ZeroVector;
	if (!IsValid(AIController))
	{
		return false;
	}

	APawn* ControlledPawn = AIController->GetPawn();
	UWorld* World = AIController->GetWorld();
	if (!IsValid(ControlledPawn) || !IsValid(World))
	{
		return false;
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!IsValid(NavSys))
	{
		return false;
	}

	const FVector PawnLoc = ControlledPawn->GetActorLocation();
	const bool bHasThreat = IsValid(ThreatActor);
	const FVector ThreatLoc = bHasThreat ? ThreatActor->GetActorLocation() : (PawnLoc + ControlledPawn->GetActorForwardVector() * 400.0f);
	const FVector AwayDir = FVector(PawnLoc.X - ThreatLoc.X, PawnLoc.Y - ThreatLoc.Y, 0.0f).GetSafeNormal();
	const FVector RightDir = FVector(-AwayDir.Y, AwayDir.X, 0.0f);
	const float StepDist = FMath::Clamp(DesiredDistance, 220.0f, 460.0f);
	const int32 PrefSign = GetAssignedSquadFlankSign(AIController);

	FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(GOAPReloadEvade), true);
	TraceParams.AddIgnoredActor(ControlledPawn);
	if (bHasThreat)
	{
		TraceParams.AddIgnoredActor(ThreatActor);
	}
	const FVector ThreatEye = ThreatLoc + FVector(0.0f, 0.0f, 65.0f);

	// Candidate short evasive angles: back-diagonal, pure lateral strafe, and pure backpedal
	const FVector CandidateDirs[] = {
		(AwayDir * 0.7f + RightDir * 0.7f).GetSafeNormal(),
		(AwayDir * 0.7f - RightDir * 0.7f).GetSafeNormal(),
		RightDir,
		-RightDir,
		AwayDir
	};

	bool bFound = false;
	float BestScore = -FLT_MAX;
	FVector BestLoc = FVector::ZeroVector;

	for (const FVector& Dir : CandidateDirs)
	{
		for (const float Scale : { 1.0f, 0.7f })
		{
			const FVector Sample = PawnLoc + Dir * (StepDist * Scale);
			FNavLocation NavPt;
			if (!NavSys->ProjectPointToNavigation(Sample, NavPt, FVector(100.0f, 100.0f, 180.0f)))
			{
				continue;
			}

			const FVector Cand = NavPt.Location;
			const float MoveDist = FVector::Dist2D(PawnLoc, Cand);
			if (MoveDist < 140.0f)
			{
				continue;
			}

			const float NewDist = FVector::Dist2D(Cand, ThreatLoc);
			const float OldDist = FVector::Dist2D(PawnLoc, ThreatLoc);
			const float DistGain = FMath::Clamp(NewDist - OldDist, -150.0f, 350.0f);
			const float SideMatch = (PrefSign != 0) ? (FVector::DotProduct(Dir, RightDir) * static_cast<float>(PrefSign) * 90.0f) : 0.0f;

			FHitResult Hit;
			const bool bOccluded = bHasThreat && World->LineTraceSingleByChannel(Hit, ThreatEye, Cand + FVector(0.0f, 0.0f, 65.0f), ECC_Visibility, TraceParams);
			const float CoverBonus = bOccluded ? 180.0f : 0.0f;

			const float Score = DistGain * 0.9f + CoverBonus + SideMatch + MoveDist * 0.15f;
			if (Score > BestScore)
			{
				BestScore = Score;
				BestLoc = Cand;
				bFound = true;
			}
		}
	}

	if (bFound)
	{
		OutMoveLocation = BestLoc;
		return true;
	}
	return false;
}

bool UGOAPPlannerComponent::BuildPlan(
	const TMap<FGameplayTag, bool>& CurrentWorldState,
	const TMap<FGameplayTag, bool>& GoalState,
	const TArray<UGOAPAction*>& AvailableActions,
	TArray<UGOAPAction*>& OutPlan)
{
	OutPlan.Empty();

	if (GoalState.Num() == 0 || AvailableActions.Num() == 0)
	{
		return false;
	}

	// Goal is already satisfied in CurrentWorldState; no action plan needed.
	if (IsWorldStateSatisfied(CurrentWorldState, GoalState))
	{
		return false;
	}

	// Pre-filter valid actions, evaluate procedural checks, and build admissible heuristic tables
	// using effective costs (BaseCost + temporary failure penalty backoff).
	TArray<UGOAPAction*> ValidActions;
	TArray<float> ValidActionCosts;
	ValidActions.Reserve(AvailableActions.Num());
	ValidActionCosts.Reserve(AvailableActions.Num());

	TMap<FString, float> MinCostPerFact;
	float MinActionCost = FLT_MAX;
	int32 MaxEffectsPerAction = 1;

	for (UGOAPAction* Action : AvailableActions)
	{
		if (!IsValid(Action) || Action->Effects.Num() == 0)
		{
			continue;
		}

		// Actions with procedural checks are still allowed if they can become valid later in the plan,
		// EXCEPT if their procedural check is purely world-independent/static on current state.
		// Keep evaluating procedural check up front AND re-verify on simulated state in ValidatePlan().
		if (!PassesProceduralCheck(Action, CurrentWorldState))
		{
			continue;
		}

		const FName ActName = Action->ActionName.IsNone() ? Action->GetFName() : Action->ActionName;
		const float Penalty = GetActiveActionFailurePenalty(ActName);
		const float StepCost = FMath::Max(0.01f, Action->BaseCost + Penalty);
		MinActionCost = FMath::Min(MinActionCost, StepCost);
		MaxEffectsPerAction = FMath::Max(MaxEffectsPerAction, Action->Effects.Num());

		for (const TPair<FGameplayTag, bool>& Effect : Action->Effects)
		{
			const FString FactKey = MakeFactKey(Effect.Key, Effect.Value);
			if (float* ExistingMin = MinCostPerFact.Find(FactKey))
			{
				*ExistingMin = FMath::Min(*ExistingMin, StepCost);
			}
			else
			{
				MinCostPerFact.Add(FactKey, StepCost);
			}
		}

		ValidActions.Add(Action);
		ValidActionCosts.Add(StepCost);
	}

	if (ValidActions.Num() == 0)
	{
		return false;
	}

	// Start backward regression with ALL GoalState entries (including entries already satisfied
	// in CurrentWorldState) so no earlier action can silently clobber an already-met goal condition!
	float StartHCost = 0.0f;
	if (!ComputeAdmissibleHeuristic(
		GoalState,
		CurrentWorldState,
		MinCostPerFact,
		MinActionCost,
		MaxEffectsPerAction,
		StartHCost))
	{
		return false;
	}

	// Node arena (indices stay stable as we append).
	TArray<FGOAPSearchNode> Nodes;
	Nodes.Reserve(64);

	FGOAPSearchNode StartNode;
	StartNode.RequiredConditions = GoalState;
	StartNode.GCost = 0.0f;
	StartNode.HCost = StartHCost;
	StartNode.ParentIndex = INDEX_NONE;
	StartNode.Action = nullptr;
	Nodes.Add(MoveTemp(StartNode));

	TArray<int32> OpenList;
	OpenList.Add(0);

	TMap<FString, float> BestCostPerState;
	BestCostPerState.Add(MakeStateKey(Nodes[0].RequiredConditions), 0.0f);

	int32 Iterations = 0;

	while (OpenList.Num() > 0 && Iterations < MaxSearchIterations)
	{
		++Iterations;

		// Pick node in OpenList with lowest F = G + H (tie-break by lower H, then lower G).
		int32 BestOpenIdx = 0;
		for (int32 i = 1; i < OpenList.Num(); ++i)
		{
			const FGOAPSearchNode& Cand = Nodes[OpenList[i]];
			const FGOAPSearchNode& Best = Nodes[OpenList[BestOpenIdx]];
			const float CandF = Cand.GetFCost();
			const float BestF = Best.GetFCost();
			if (CandF < BestF - KINDA_SMALL_NUMBER ||
				(FMath::IsNearlyEqual(CandF, BestF, KINDA_SMALL_NUMBER) &&
					(Cand.HCost < Best.HCost - KINDA_SMALL_NUMBER ||
						(FMath::IsNearlyEqual(Cand.HCost, Best.HCost, KINDA_SMALL_NUMBER) && Cand.GCost < Best.GCost))))
			{
				BestOpenIdx = i;
			}
		}

		const int32 CurrentNodeIdx = OpenList[BestOpenIdx];
		OpenList.RemoveAtSwap(BestOpenIdx);

		const FString CurrentStateKey = MakeStateKey(Nodes[CurrentNodeIdx].RequiredConditions);
		const float CurrentG = Nodes[CurrentNodeIdx].GCost;

		// Skip stale OpenList entries superseded by a strictly cheaper path to the same regression state.
		if (const float* KnownBestG = BestCostPerState.Find(CurrentStateKey))
		{
			if (CurrentG > *KnownBestG + KINDA_SMALL_NUMBER)
			{
				continue;
			}
		}

		// Goal reached when EVERY required condition (both originally unmet and preserved) holds in CurrentWorldState.
		if (IsWorldStateSatisfied(CurrentWorldState, Nodes[CurrentNodeIdx].RequiredConditions))
		{
			TArray<UGOAPAction*> CandidatePlan;
			int32 TraceIdx = CurrentNodeIdx;
			while (TraceIdx != INDEX_NONE)
			{
				if (Nodes[TraceIdx].Action != nullptr)
				{
					// Walking backward-search chain from leaf (closest to CurrentWorldState)
					// up to root (closest to GoalState) produces forward execution order.
					CandidatePlan.Add(Nodes[TraceIdx].Action);
				}
				TraceIdx = Nodes[TraceIdx].ParentIndex;
			}

			if (CandidatePlan.Num() > 0)
			{
				FString FailureReason;
				if (ValidatePlan(CurrentWorldState, GoalState, CandidatePlan, FailureReason))
				{
					OutPlan = MoveTemp(CandidatePlan);
					return true;
				}

				UE_LOG(LogGOAPPlanner, Warning, TEXT("Discarded invalid candidate plan [%s]: %s"),
					*FormatPlanDebugString(CandidatePlan), *FailureReason);
			}
			continue;
		}

		// Copy current required conditions before Nodes potentially reallocates.
		const TMap<FGameplayTag, bool> CurrentRequired = Nodes[CurrentNodeIdx].RequiredConditions;

		for (int32 ActionIdx = 0; ActionIdx < ValidActions.Num(); ++ActionIdx)
		{
			UGOAPAction* Action = ValidActions[ActionIdx];
			// 1. Relevance & clobber-conflict check against ALL CurrentRequired conditions.
			//    Checking against the full CurrentRequired set guarantees an earlier action
			//    cannot silently destroy an already-satisfied precondition or goal condition!
			bool bSatisfiesAny = false;
			bool bHasConflict = false;

			for (const TPair<FGameplayTag, bool>& Effect : Action->Effects)
			{
				if (const bool* RequiredVal = CurrentRequired.Find(Effect.Key))
				{
					if (*RequiredVal == Effect.Value)
					{
						bSatisfiesAny = true;
					}
					else
					{
						bHasConflict = true;
						break;
					}
				}
			}

			if (!bSatisfiesAny || bHasConflict)
			{
				continue;
			}

			// 2. Full STRIPS backward regression:
			//    NextRequired = (CurrentRequired \ Action.Effects) U Action.Preconditions
			//    Keep ALL preconditions (including those already true in CurrentWorldState)
			//    so no earlier action in the plan can clobber them!
			TMap<FGameplayTag, bool> NextRequired = CurrentRequired;
			for (const TPair<FGameplayTag, bool>& Effect : Action->Effects)
			{
				NextRequired.Remove(Effect.Key);
			}

			bool bPreconditionConflict = false;
			for (const TPair<FGameplayTag, bool>& Precond : Action->Preconditions)
			{
				if (const bool* ExistingReq = NextRequired.Find(Precond.Key))
				{
					if (*ExistingReq != Precond.Value)
					{
						bPreconditionConflict = true;
						break;
					}
				}
				else
				{
					NextRequired.Add(Precond.Key, Precond.Value);
				}
			}

			if (bPreconditionConflict)
			{
				continue;
			}

			const FString NextStateKey = MakeStateKey(NextRequired);
			if (NextStateKey == CurrentStateKey)
			{
				// Zero-progress self-loop.
				continue;
			}

			const float StepCost = ValidActionCosts[ActionIdx];
			const float NewG = CurrentG + StepCost;

			if (const float* PrevBestG = BestCostPerState.Find(NextStateKey))
			{
				if (NewG >= *PrevBestG - KINDA_SMALL_NUMBER)
				{
					continue;
				}
			}

			float NextHCost = 0.0f;
			if (!ComputeAdmissibleHeuristic(
				NextRequired,
				CurrentWorldState,
				MinCostPerFact,
				MinActionCost,
				MaxEffectsPerAction,
				NextHCost))
			{
				// At least one required precondition cannot be produced by any available action.
				continue;
			}

			BestCostPerState.Add(NextStateKey, NewG);

			FGOAPSearchNode NextNode;
			NextNode.RequiredConditions = MoveTemp(NextRequired);
			NextNode.GCost = NewG;
			NextNode.HCost = NextHCost;
			NextNode.ParentIndex = CurrentNodeIdx;
			NextNode.Action = Action;

			const int32 NewNodeIdx = Nodes.Add(MoveTemp(NextNode));
			OpenList.Add(NewNodeIdx);
		}
	}

	return false;
}
