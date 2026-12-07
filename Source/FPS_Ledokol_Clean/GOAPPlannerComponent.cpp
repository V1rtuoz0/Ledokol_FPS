// Fill out your copyright notice in the Description page of Project Settings.

#include "GOAPPlannerComponent.h"
#include "AIController.h"
#include "BrainComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "NavigationSystem.h"
#include "Engine/World.h"
#include "Engine/LatentActionManager.h"
#include "TimerManager.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/DamageType.h"
#include "Kismet/GameplayStatics.h"
#include "DrawDebugHelpers.h"

namespace
{
	struct FGOAPSearchNode
	{
		TMap<FGameplayTag, bool> UnsatisfiedConditions;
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

UGOAPGoal* UGOAPPlannerComponent::EvaluateGoals(
	const TMap<FGameplayTag, bool>& CurrentWorldState,
	const TArray<UGOAPGoal*>& GoalSet) const
{
	UGOAPGoal* BestGoal = nullptr;
	int32 BestPriority = MIN_int32;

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

		if (Goal->Priority > BestPriority)
		{
			BestPriority = Goal->Priority;
			BestGoal = Goal;
		}
	}

	return BestGoal;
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

	// 1. CoverLocation: require a valid cover coordinate or dynamically compute tactical cover behind walls
	if (LocationKey == FName(TEXT("CoverLocation")))
	{
		FVector CoverTarget = SavedCoverLocation;
		bool bUseCover = bHasValidCoverLocation;

		if (!bUseCover && IsValid(TargetActor))
		{
			bUseCover = FindTacticalCoverPoint(AIController, TargetActor, 1400.0f, CoverTarget);
		}

		if (!bUseCover)
		{
			return false;
		}

		FNavLocation ProjectedCover;
		if (NavSys->ProjectPointToNavigation(CoverTarget, ProjectedCover, FVector(150.0f, 150.0f, 250.0f)))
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
			// A blocking hit against world geometry means this spot is behind cover!
			const FVector CoverEye = NavLoc + FVector(0.0f, 0.0f, 70.0f);
			FHitResult Hit;
			const bool bBlocked = World->LineTraceSingleByChannel(Hit, ThreatEye, CoverEye, ECC_Visibility, TraceParams);
			if (!bBlocked)
			{
				continue;
			}

			const float DistFromPawn = FVector::Dist2D(PawnLoc, NavLoc);
			// Prefer close cover that still keeps healthy separation from the threat
			const float Score = (DistToThreat * 0.35f) - DistFromPawn;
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
	if (!bHit)
	{
		return true;
	}

	return Hit.GetActor() == TargetActor;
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

			// Reward lateral flanking movement (perpendicular to current sightline) and ideal rifle range (~700cm)
			const FVector MoveDir = FVector(CandLoc.X - PawnLoc.X, CandLoc.Y - PawnLoc.Y, 0.0f).GetSafeNormal();
			const float LateralBonus = FMath::Abs(FVector::DotProduct(MoveDir, RightDir)) * 350.0f;
			const float RangePenalty = FMath::Abs(DistToTarget - 700.0f) * 0.5f;
			const float TravelPenalty = MoveDist * 0.35f;
			const float Score = LateralBonus - RangePenalty - TravelPenalty;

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

	if (UWorld* World = AIController->GetWorld())
	{
		// 1. Wipe all active timers & latent actions (Delay, AIMoveTo, etc.) owned by this controller
		World->GetTimerManager().ClearAllTimersForObject(AIController);
		World->GetLatentActionManager().RemoveActionsForObject(AIController);
	}

	// 2. Stop BrainComponent (StateTree / BehaviorTree) if running
	if (UBrainComponent* Brain = AIController->GetBrainComponent())
	{
		Brain->StopLogic(TEXT("BotDied"));
		Brain->Deactivate();
		Brain->SetComponentTickEnabled(false);
	}

	// 3. Forget all perception stimuli & deactivate AIPerceptionComponent
	if (UAIPerceptionComponent* Perception = AIController->GetAIPerceptionComponent())
	{
		Perception->ForgetAll();
		Perception->Deactivate();
		Perception->SetComponentTickEnabled(false);
	}

	// 4. Stop movement, clear focus, disable tick, unpossess ragdoll pawn, and ACTUALLY destroy in C++
	// (Note: Blueprint K2_DestroyActor is an intentional no-op on AController, whereas C++ Destroy() removes it!)
	AIController->StopMovement();
	AIController->ClearFocus(EAIFocusPriority::Gameplay);
	AIController->SetActorTickEnabled(false);
	AIController->UnPossess();
	AIController->Destroy();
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

	// Build initial unsatisfied conditions from GoalState relative to CurrentWorldState.
	TMap<FGameplayTag, bool> InitialUnsatisfied;
	for (const TPair<FGameplayTag, bool>& GoalPair : GoalState)
	{
		if (!DoesWorldStateMatchEntry(CurrentWorldState, GoalPair.Key, GoalPair.Value))
		{
			InitialUnsatisfied.Add(GoalPair.Key, GoalPair.Value);
		}
	}

	// Goal is already satisfied in CurrentWorldState.
	if (InitialUnsatisfied.Num() == 0)
	{
		return false;
	}

	// Pre-filter valid actions and evaluate procedural checks once per planning call.
	TArray<UGOAPAction*> ValidActions;
	ValidActions.Reserve(AvailableActions.Num());
	for (UGOAPAction* Action : AvailableActions)
	{
		if (IsValid(Action) && Action->Effects.Num() > 0 && PassesProceduralCheck(Action, CurrentWorldState))
		{
			ValidActions.Add(Action);
		}
	}

	if (ValidActions.Num() == 0)
	{
		return false;
	}

	// Node arena (indices stay stable as we append).
	TArray<FGOAPSearchNode> Nodes;
	Nodes.Reserve(64);

	FGOAPSearchNode StartNode;
	StartNode.UnsatisfiedConditions = MoveTemp(InitialUnsatisfied);
	StartNode.GCost = 0.0f;
	StartNode.HCost = static_cast<float>(StartNode.UnsatisfiedConditions.Num());
	StartNode.ParentIndex = INDEX_NONE;
	StartNode.Action = nullptr;
	Nodes.Add(MoveTemp(StartNode));

	TArray<int32> OpenList;
	OpenList.Add(0);

	TMap<FString, float> BestCostPerState;
	BestCostPerState.Add(MakeStateKey(Nodes[0].UnsatisfiedConditions), 0.0f);

	int32 Iterations = 0;

	while (OpenList.Num() > 0 && Iterations < MaxSearchIterations)
	{
		++Iterations;

		// Pick node in OpenList with lowest F = G + H (tie-break by lower H).
		int32 BestOpenIdx = 0;
		for (int32 i = 1; i < OpenList.Num(); ++i)
		{
			const FGOAPSearchNode& Cand = Nodes[OpenList[i]];
			const FGOAPSearchNode& Best = Nodes[OpenList[BestOpenIdx]];
			if (Cand.GetFCost() < Best.GetFCost() ||
				(FMath::IsNearlyEqual(Cand.GetFCost(), Best.GetFCost()) && Cand.HCost < Best.HCost))
			{
				BestOpenIdx = i;
			}
		}

		const int32 CurrentNodeIdx = OpenList[BestOpenIdx];
		OpenList.RemoveAtSwap(BestOpenIdx);

		// Goal reached: all required conditions are satisfied by CurrentWorldState.
		if (Nodes[CurrentNodeIdx].UnsatisfiedConditions.Num() == 0)
		{
			int32 TraceIdx = CurrentNodeIdx;
			while (TraceIdx != INDEX_NONE)
			{
				if (Nodes[TraceIdx].Action != nullptr)
				{
					// Walking backward-search chain from leaf (closest to CurrentWorldState)
					// up to root (closest to GoalState) produces forward execution order!
					OutPlan.Add(Nodes[TraceIdx].Action);
				}
				TraceIdx = Nodes[TraceIdx].ParentIndex;
			}
			return OutPlan.Num() > 0;
		}

		// Copy current unsatisfied conditions and GCost before Nodes potentially reallocates.
		const TMap<FGameplayTag, bool> CurrentUnsatisfied = Nodes[CurrentNodeIdx].UnsatisfiedConditions;
		const float CurrentG = Nodes[CurrentNodeIdx].GCost;

		for (UGOAPAction* Action : ValidActions)
		{
			// 1. Relevance & conflict check against CurrentUnsatisfied.
			bool bSatisfiesAny = false;
			bool bHasConflict = false;

			for (const TPair<FGameplayTag, bool>& Effect : Action->Effects)
			{
				if (const bool* RequiredVal = CurrentUnsatisfied.Find(Effect.Key))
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

			// 2. Build next unsatisfied condition set.
			TMap<FGameplayTag, bool> NextUnsatisfied = CurrentUnsatisfied;
			for (const TPair<FGameplayTag, bool>& Effect : Action->Effects)
			{
				NextUnsatisfied.Remove(Effect.Key);
			}

			bool bPreconditionConflict = false;
			for (const TPair<FGameplayTag, bool>& Precond : Action->Preconditions)
			{
				if (const bool* ExistingReq = NextUnsatisfied.Find(Precond.Key))
				{
					if (*ExistingReq != Precond.Value)
					{
						bPreconditionConflict = true;
						break;
					}
				}
				else if (!DoesWorldStateMatchEntry(CurrentWorldState, Precond.Key, Precond.Value))
				{
					NextUnsatisfied.Add(Precond.Key, Precond.Value);
				}
			}

			if (bPreconditionConflict)
			{
				continue;
			}

			const float StepCost = FMath::Max(0.01f, Action->BaseCost);
			const float NewG = CurrentG + StepCost;
			const FString StateKey = MakeStateKey(NextUnsatisfied);

			if (const float* PrevBestG = BestCostPerState.Find(StateKey))
			{
				if (NewG >= *PrevBestG)
				{
					continue;
				}
			}

			BestCostPerState.Add(StateKey, NewG);

			FGOAPSearchNode NextNode;
			NextNode.UnsatisfiedConditions = MoveTemp(NextUnsatisfied);
			NextNode.GCost = NewG;
			NextNode.HCost = static_cast<float>(NextNode.UnsatisfiedConditions.Num());
			NextNode.ParentIndex = CurrentNodeIdx;
			NextNode.Action = Action;

			const int32 NewNodeIdx = Nodes.Add(MoveTemp(NextNode));
			OpenList.Add(NewNodeIdx);
		}
	}

	return false;
}
