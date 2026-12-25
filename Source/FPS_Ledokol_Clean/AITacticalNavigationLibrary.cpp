#include "AITacticalNavigationLibrary.h"
#include "AISquadCoordinatorSubsystem.h"
#include "AIController.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GOAPAction.h"
#include "NavigationSystem.h"

namespace
{
	void GatherNearbyAllies(AAIController* SelfController, float Radius, TArray<FVector>& OutAllyLocations)
	{
		OutAllyLocations.Reset();
		if (const UAISquadCoordinatorSubsystem* Squad = UAISquadCoordinatorSubsystem::GetForController(SelfController))
		{
			Squad->GatherNearbyAllyLocations(SelfController, Radius, OutAllyLocations);
		}
	}

	int32 GetSquadFlankSign(AAIController* SelfController)
	{
		if (const UAISquadCoordinatorSubsystem* Squad = UAISquadCoordinatorSubsystem::GetForController(SelfController))
		{
			return Squad->GetAssignedSquadFlankSign(SelfController);
		}
		return 0;
	}
}

bool UAITacticalNavigationLibrary::ResolveActionDestination(
	AAIController* AIController,
	const UGOAPAction* Action,
	const FVector& SavedCoverLocation,
	bool bHasValidCoverLocation,
	AActor* TargetActor,
	const FVector& LastKnownEnemyLocation,
	bool bHasLastKnownLocation,
	float PatrolRadius,
	FVector& OutDestination)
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

	// 1. SmartObjectLocation / CoverLocation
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

	// 2. FlankLocation
	if (LocationKey == FName(TEXT("FlankLocation")))
	{
		return FindFlankPosition(AIController, TargetActor, LastKnownEnemyLocation, bHasLastKnownLocation, 1400.0f, OutDestination);
	}

	// 2b. RetreatLocation (Rifleman)
	if (LocationKey == FName(TEXT("RetreatLocation")))
	{
		return FindRetreatPosition(AIController, TargetActor, 750.0f, 1500.0f, 1400.0f, OutDestination);
	}

	// 2c. FlankAdvanceLocation (Shotgun_Rush)
	if (LocationKey == FName(TEXT("FlankAdvanceLocation")))
	{
		return FindFlankAdvancePosition(AIController, TargetActor, LastKnownEnemyLocation, bHasLastKnownLocation, 520.0f, 1500.0f, OutDestination);
	}

	// 2d. AdvanceLocation (Machine_Gunner)
	if (LocationKey == FName(TEXT("AdvanceLocation")))
	{
		return FindSuppressAdvancePosition(AIController, TargetActor, LastKnownEnemyLocation, bHasLastKnownLocation, 360.0f, OutDestination);
	}

	// 2e. StrafeLocation
	if (LocationKey == FName(TEXT("StrafeLocation")))
	{
		const int32 PrefSign = GetSquadFlankSign(AIController);
		return FindTacticalStrafePosition(AIController, TargetActor, PrefSign, 300.0f, OutDestination);
	}

	// 3. LastKnownLocation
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

	// 4. EnemyLocation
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

	// 5. PatrolLocation (default reachable NavMesh point)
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

bool UAITacticalNavigationLibrary::FindTacticalCoverPoint(
	AAIController* AIController,
	AActor* ThreatActor,
	float SearchRadius,
	FVector& OutCoverLocation)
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
	GatherNearbyAllies(AIController, 2000.0f, AllyLocations);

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

			const FVector NavLoc = NavPoint.Location;
			const float DistToThreat = FVector::Dist2D(NavLoc, ThreatLoc);
			if (DistToThreat < 250.0f)
			{
				continue;
			}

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

			const FVector PeekEye = NavLoc + FVector(0.0f, 0.0f, 92.0f);
			FHitResult HitPeek;
			const bool bCanPeekShoot = !World->LineTraceSingleByChannel(HitPeek, PeekEye, ThreatEye, ECC_Visibility, TraceParams);
			const float PeekCoverBonus = bCanPeekShoot ? 260.0f : 0.0f;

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

bool UAITacticalNavigationLibrary::FindFlankPosition(
	AAIController* AIController,
	AActor* TargetActor,
	const FVector& LastKnownLocation,
	bool bHasLastKnownLocation,
	float SearchRadius,
	FVector& OutFlankLocation)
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
	const int32 SquadFlankSign = GetSquadFlankSign(AIController);
	TArray<FVector> AllyLocations;
	GatherNearbyAllies(AIController, 2000.0f, AllyLocations);
	bool bFoundLOSFlank = false;
	float BestLOSScore = -FLT_MAX;
	FVector BestLOSLoc = FVector::ZeroVector;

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

			const float DistToTarget = FVector::Dist2D(CandLoc, TargetRefLoc);
			if (DistToTarget < 300.0f || DistToTarget > 1800.0f)
			{
				continue;
			}

			const FVector CandEye = CandLoc + FVector(0.0f, 0.0f, 65.0f);
			FHitResult Hit;
			const bool bBlocked = World->LineTraceSingleByChannel(Hit, CandEye, TargetEye, ECC_Visibility, TraceParams);
			if (bBlocked)
			{
				continue;
			}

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

	FNavLocation ProjectedTarget;
	if (NavSys->ProjectPointToNavigation(TargetRefLoc, ProjectedTarget, FVector(250.0f, 250.0f, 250.0f)))
	{
		OutFlankLocation = ProjectedTarget.Location;
		return true;
	}

	return false;
}

bool UAITacticalNavigationLibrary::FindRetreatPosition(
	AAIController* AIController,
	AActor* ThreatActor,
	float PreferredMinRange,
	float PreferredMaxRange,
	float SearchRadius,
	FVector& OutRetreatLocation)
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
				continue;
			}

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

bool UAITacticalNavigationLibrary::FindFlankAdvancePosition(
	AAIController* AIController,
	AActor* TargetActor,
	const FVector& LastKnownLocation,
	bool bHasLastKnownLocation,
	float PreferredMaxRange,
	float SearchRadius,
	FVector& OutFlankLocation)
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
	const int32 SquadFlankSign = GetSquadFlankSign(AIController);
	TArray<FVector> AllyLocations;
	GatherNearbyAllies(AIController, 2000.0f, AllyLocations);

	bool bFound = false;
	float BestScore = -FLT_MAX;
	FVector BestLoc = FVector::ZeroVector;

	constexpr int32 NumRings = 4;
	constexpr int32 NumAngles = 16;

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

bool UAITacticalNavigationLibrary::FindSuppressAdvancePosition(
	AAIController* AIController,
	AActor* TargetActor,
	const FVector& LastKnownLocation,
	bool bHasLastKnownLocation,
	float StepDistance,
	FVector& OutAdvanceLocation)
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

bool UAITacticalNavigationLibrary::FindTacticalStrafePosition(
	AAIController* AIController,
	AActor* TargetActor,
	int32 PreferredSideSign,
	float StrafeDistance,
	FVector& OutStrafeLocation)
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
	GatherNearbyAllies(AIController, 1600.0f, AllyLocations);

	FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(GOAPStrafeTrace), true);
	TraceParams.AddIgnoredActor(ControlledPawn);
	TraceParams.AddIgnoredActor(TargetActor);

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

bool UAITacticalNavigationLibrary::FindReloadEvadePosition(
	AAIController* AIController,
	AActor* ThreatActor,
	float DesiredDistance,
	FVector& OutMoveLocation)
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
	const int32 PrefSign = GetSquadFlankSign(AIController);

	FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(GOAPReloadEvade), true);
	TraceParams.AddIgnoredActor(ControlledPawn);
	if (bHasThreat)
	{
		TraceParams.AddIgnoredActor(ThreatActor);
	}
	const FVector ThreatEye = ThreatLoc + FVector(0.0f, 0.0f, 65.0f);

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
