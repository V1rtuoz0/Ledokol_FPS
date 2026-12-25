// Fill out your copyright notice in the Description page of Project Settings.

#include "GOAPPlannerComponent.h"
#include "AIController.h"
#include "AIPerceptionCombatLibrary.h"
#include "AISmartObjectLibrary.h"
#include "AISquadCoordinatorSubsystem.h"
#include "AITacticalNavigationLibrary.h"
#include "Engine/World.h"

DEFINE_LOG_CATEGORY_STATIC(LogGOAPPlanner, Log, All);

namespace
{
	struct FGOAPSearchNode
	{
		// Full set of world-state facts that must hold immediately BEFORE executing
		// the action suffix rooted at this node (never drop already-satisfied facts,
		// otherwise earlier actions could clobber preconditions or goal conditions).
		TMap<FGameplayTag, bool> RequiredConditions;
		float GCost = 0.0f;
		float HCost = 0.0f;
		int32 ParentIndex = INDEX_NONE;
		UGOAPAction* Action = nullptr;

		float GetFCost() const { return GCost + HCost; }
	};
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
		if (!IsWorldStateSatisfied(CurrentWorldState, Goal->ActivationConditions))
		{
			continue;
		}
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

	if (IsWorldStateSatisfied(CurrentWorldState, GoalState))
	{
		return false;
	}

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

		if (const float* KnownBestG = BestCostPerState.Find(CurrentStateKey))
		{
			if (CurrentG > *KnownBestG + KINDA_SMALL_NUMBER)
			{
				continue;
			}
		}

		if (IsWorldStateSatisfied(CurrentWorldState, Nodes[CurrentNodeIdx].RequiredConditions))
		{
			TArray<UGOAPAction*> CandidatePlan;
			int32 TraceIdx = CurrentNodeIdx;
			while (TraceIdx != INDEX_NONE)
			{
				if (Nodes[TraceIdx].Action != nullptr)
				{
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

		const TMap<FGameplayTag, bool> CurrentRequired = Nodes[CurrentNodeIdx].RequiredConditions;

		for (int32 ActionIdx = 0; ActionIdx < ValidActions.Num(); ++ActionIdx)
		{
			UGOAPAction* Action = ValidActions[ActionIdx];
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

// =============================================================================
// Thin Blueprint-Compatible Forwarders -> Specialized Modular AI Classes
// =============================================================================

bool UGOAPPlannerComponent::ResolveActionDestination(
	AAIController* AIController, const UGOAPAction* Action, const FVector& SavedCoverLocation,
	bool bHasValidCoverLocation, AActor* TargetActor, const FVector& LastKnownEnemyLocation,
	bool bHasLastKnownLocation, float PatrolRadius, FVector& OutDestination) const
{
	return UAITacticalNavigationLibrary::ResolveActionDestination(
		AIController, Action, SavedCoverLocation, bHasValidCoverLocation,
		TargetActor, LastKnownEnemyLocation, bHasLastKnownLocation, PatrolRadius, OutDestination);
}

bool UGOAPPlannerComponent::FindTacticalCoverPoint(
	AAIController* AIController, AActor* ThreatActor, float SearchRadius, FVector& OutCoverLocation) const
{
	return UAITacticalNavigationLibrary::FindTacticalCoverPoint(AIController, ThreatActor, SearchRadius, OutCoverLocation);
}

bool UGOAPPlannerComponent::FindFlankPosition(
	AAIController* AIController, AActor* TargetActor, const FVector& LastKnownLocation,
	bool bHasLastKnownLocation, float SearchRadius, FVector& OutFlankLocation) const
{
	return UAITacticalNavigationLibrary::FindFlankPosition(
		AIController, TargetActor, LastKnownLocation, bHasLastKnownLocation, SearchRadius, OutFlankLocation);
}

bool UGOAPPlannerComponent::FindRetreatPosition(
	AAIController* AIController, AActor* ThreatActor, float PreferredMinRange,
	float PreferredMaxRange, float SearchRadius, FVector& OutRetreatLocation) const
{
	return UAITacticalNavigationLibrary::FindRetreatPosition(
		AIController, ThreatActor, PreferredMinRange, PreferredMaxRange, SearchRadius, OutRetreatLocation);
}

bool UGOAPPlannerComponent::FindFlankAdvancePosition(
	AAIController* AIController, AActor* TargetActor, const FVector& LastKnownLocation,
	bool bHasLastKnownLocation, float PreferredMaxRange, float SearchRadius, FVector& OutFlankLocation) const
{
	return UAITacticalNavigationLibrary::FindFlankAdvancePosition(
		AIController, TargetActor, LastKnownLocation, bHasLastKnownLocation, PreferredMaxRange, SearchRadius, OutFlankLocation);
}

bool UGOAPPlannerComponent::FindSuppressAdvancePosition(
	AAIController* AIController, AActor* TargetActor, const FVector& LastKnownLocation,
	bool bHasLastKnownLocation, float StepDistance, FVector& OutAdvanceLocation) const
{
	return UAITacticalNavigationLibrary::FindSuppressAdvancePosition(
		AIController, TargetActor, LastKnownLocation, bHasLastKnownLocation, StepDistance, OutAdvanceLocation);
}

bool UGOAPPlannerComponent::FindTacticalStrafePosition(
	AAIController* AIController, AActor* TargetActor, int32 PreferredSideSign,
	float StrafeDistance, FVector& OutStrafeLocation) const
{
	return UAITacticalNavigationLibrary::FindTacticalStrafePosition(
		AIController, TargetActor, PreferredSideSign, StrafeDistance, OutStrafeLocation);
}

bool UGOAPPlannerComponent::FindReloadEvadePosition(
	AAIController* AIController, AActor* ThreatActor, float DesiredDistance, FVector& OutMoveLocation) const
{
	return UAITacticalNavigationLibrary::FindReloadEvadePosition(AIController, ThreatActor, DesiredDistance, OutMoveLocation);
}

bool UGOAPPlannerComponent::HasClearLineOfSight(AAIController* AIController, AActor* TargetActor) const
{
	return UAIPerceptionCombatLibrary::HasClearLineOfSight(AIController, TargetActor);
}

bool UGOAPPlannerComponent::HasClearLineOfSightToLocation(AAIController* AIController, const FVector& TargetLocation) const
{
	return UAIPerceptionCombatLibrary::HasClearLineOfSightToLocation(AIController, TargetLocation);
}

bool UGOAPPlannerComponent::IsCoverPositionCompromised(AAIController* AIController, AActor* ThreatActor, float PointBlankRadius) const
{
	return UAIPerceptionCombatLibrary::IsCoverPositionCompromised(AIController, ThreatActor, PointBlankRadius);
}

bool UGOAPPlannerComponent::FireLineTraceShot(
	AAIController* AIController, AActor* TargetActor, float SpreadHalfAngleDeg,
	float BulletDamage, float MaxRange, bool bDrawDebugTrace, FVector& OutImpactPoint) const
{
	return UAIPerceptionCombatLibrary::FireLineTraceShot(
		AIController, TargetActor, SpreadHalfAngleDeg, BulletDamage, MaxRange, bDrawDebugTrace, OutImpactPoint);
}

void UGOAPPlannerComponent::ShutdownAndDestroyAIController(AAIController* AIController)
{
	UAIPerceptionCombatLibrary::ShutdownAndDestroyAIController(AIController);
}

void UGOAPPlannerComponent::EnsureHearingSenseConfigured(AAIController* AIController, float HearingRange)
{
	UAIPerceptionCombatLibrary::EnsureHearingSenseConfigured(AIController, HearingRange);
}

void UGOAPPlannerComponent::EmitCombatNoise(AActor* NoiseMaker, float Loudness, float MaxRange)
{
	UAIPerceptionCombatLibrary::EmitCombatNoise(NoiseMaker, Loudness, MaxRange);
}

bool UGOAPPlannerComponent::FindAndClaimNearestSmartObject(
	AAIController* AIController, float SearchRadius, FGameplayTagQuery ActivityRequirements,
	FSmartObjectClaimHandle& OutClaimHandle, FTransform& OutSlotTransform, AActor*& OutSmartObjectOwner)
{
	return UAISmartObjectLibrary::FindAndClaimNearestSmartObject(
		AIController, SearchRadius, ActivityRequirements, OutClaimHandle, OutSlotTransform, OutSmartObjectOwner);
}

bool UGOAPPlannerComponent::FindAndClaimBestSmartObject(
	AAIController* AIController, float SearchRadius, FGameplayTagQuery ActivityRequirements,
	AActor* ExcludedSmartObjectOwner, AActor* ThreatActor, float MinPreferredDistFromThreat,
	FSmartObjectClaimHandle& OutClaimHandle, FTransform& OutSlotTransform, AActor*& OutSmartObjectOwner)
{
	return UAISmartObjectLibrary::FindAndClaimBestSmartObject(
		AIController, SearchRadius, ActivityRequirements, ExcludedSmartObjectOwner,
		ThreatActor, MinPreferredDistFromThreat, OutClaimHandle, OutSlotTransform, OutSmartObjectOwner);
}

bool UGOAPPlannerComponent::ClaimSmartObjectOnActor(
	AAIController* AIController, AActor* SmartObjectActor,
	FSmartObjectClaimHandle& OutClaimHandle, FTransform& OutSlotTransform)
{
	return UAISmartObjectLibrary::ClaimSmartObjectOnActor(AIController, SmartObjectActor, OutClaimHandle, OutSlotTransform);
}

bool UGOAPPlannerComponent::ReleaseSmartObjectClaim(AAIController* AIController, FSmartObjectClaimHandle& ClaimHandle)
{
	return UAISmartObjectLibrary::ReleaseSmartObjectClaim(AIController, ClaimHandle);
}

bool UGOAPPlannerComponent::AbortAndReleaseSmartObject(AAIController* AIController, FSmartObjectClaimHandle& ClaimHandle)
{
	return UAISmartObjectLibrary::AbortAndReleaseSmartObject(AIController, ClaimHandle);
}

bool UGOAPPlannerComponent::IsSmartObjectClaimValid(AAIController* AIController, const FSmartObjectClaimHandle& ClaimHandle) const
{
	return UAISmartObjectLibrary::IsSmartObjectClaimValid(AIController, ClaimHandle);
}

bool UGOAPPlannerComponent::GetClaimedSmartObjectSlotTransform(
	AAIController* AIController, const FSmartObjectClaimHandle& ClaimHandle, FTransform& OutSlotTransform) const
{
	return UAISmartObjectLibrary::GetClaimedSmartObjectSlotTransform(AIController, ClaimHandle, OutSlotTransform);
}

void UGOAPPlannerComponent::StopActiveGameplayBehaviors(AActor* Avatar)
{
	UAISmartObjectLibrary::StopActiveGameplayBehaviors(Avatar);
}

void UGOAPPlannerComponent::RegisterSquadMember(AAIController* AIController, FName ArchetypeName)
{
	if (UAISquadCoordinatorSubsystem* Squad = UAISquadCoordinatorSubsystem::GetForController(AIController))
	{
		Squad->RegisterSquadMember(AIController, ArchetypeName);
	}
}

void UGOAPPlannerComponent::UnregisterSquadMember(AAIController* AIController)
{
	if (UAISquadCoordinatorSubsystem* Squad = UAISquadCoordinatorSubsystem::GetForController(AIController))
	{
		Squad->UnregisterSquadMember(AIController);
	}
}

void UGOAPPlannerComponent::ReportEnemySpottedToSquad(
	AAIController* Spotter, AActor* TargetActor, const FVector& EnemyLocation,
	float AlertRadius, TArray<AAIController*>& OutAlertedAllies)
{
	OutAlertedAllies.Reset();
	if (UAISquadCoordinatorSubsystem* Squad = UAISquadCoordinatorSubsystem::GetForController(Spotter))
	{
		Squad->ReportEnemySpottedToSquad(Spotter, TargetActor, EnemyLocation, AlertRadius, OutAlertedAllies);
	}
}

void UGOAPPlannerComponent::NotifySquadMemberDied(
	AAIController* DeadController, float AlertRadius, TArray<AAIController*>& OutSurvivingAllies)
{
	OutSurvivingAllies.Reset();
	if (UAISquadCoordinatorSubsystem* Squad = UAISquadCoordinatorSubsystem::GetForController(DeadController))
	{
		Squad->NotifySquadMemberDied(DeadController, AlertRadius, OutSurvivingAllies);
	}
}

EGOAPSquadRole UGOAPPlannerComponent::AssignAndGetSquadRole(
	AAIController* AIController, AActor* TargetActor, FName ArchetypeName,
	int32& OutFlankSign, int32& OutActiveSquadSize)
{
	if (UAISquadCoordinatorSubsystem* Squad = UAISquadCoordinatorSubsystem::GetForController(AIController))
	{
		return Squad->AssignAndGetSquadRole(AIController, TargetActor, ArchetypeName, OutFlankSign, OutActiveSquadSize);
	}
	OutFlankSign = 0;
	OutActiveSquadSize = 1;
	return EGOAPSquadRole::Assault;
}

bool UGOAPPlannerComponent::CanEmitSquadCallout(
	AAIController* AIController, float BotCooldownSeconds, float GlobalSquadCooldownSeconds)
{
	if (UAISquadCoordinatorSubsystem* Squad = UAISquadCoordinatorSubsystem::GetForController(AIController))
	{
		return Squad->CanEmitSquadCallout(AIController, BotCooldownSeconds, GlobalSquadCooldownSeconds);
	}
	return false;
}
