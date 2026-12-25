#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "AITacticalNavigationLibrary.generated.h"

class AAIController;
class AActor;
class UGOAPAction;

/**
 * Modular C++ Blueprint Function Library for Tactical NavMesh Positioning:
 * destination resolution, occluded cover sampling, flanking, retreat, shotgun flank-advance,
 * suppressive advance, combat strafing, and reload evasion.
 * Extracted from UGOAPPlannerComponent.
 */
UCLASS()
class FPS_LEDOKOL_CLEAN_API UAITacticalNavigationLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "AI|Navigation")
	static bool ResolveActionDestination(
		AAIController* AIController,
		const UGOAPAction* Action,
		const FVector& SavedCoverLocation,
		bool bHasValidCoverLocation,
		AActor* TargetActor,
		const FVector& LastKnownEnemyLocation,
		bool bHasLastKnownLocation,
		float PatrolRadius,
		FVector& OutDestination
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Navigation")
	static bool FindTacticalCoverPoint(
		AAIController* AIController,
		AActor* ThreatActor,
		float SearchRadius,
		FVector& OutCoverLocation
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Navigation")
	static bool FindFlankPosition(
		AAIController* AIController,
		AActor* TargetActor,
		const FVector& LastKnownLocation,
		bool bHasLastKnownLocation,
		float SearchRadius,
		FVector& OutFlankLocation
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Navigation")
	static bool FindRetreatPosition(
		AAIController* AIController,
		AActor* ThreatActor,
		float PreferredMinRange,
		float PreferredMaxRange,
		float SearchRadius,
		FVector& OutRetreatLocation
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Navigation")
	static bool FindFlankAdvancePosition(
		AAIController* AIController,
		AActor* TargetActor,
		const FVector& LastKnownLocation,
		bool bHasLastKnownLocation,
		float PreferredMaxRange,
		float SearchRadius,
		FVector& OutFlankLocation
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Navigation")
	static bool FindSuppressAdvancePosition(
		AAIController* AIController,
		AActor* TargetActor,
		const FVector& LastKnownLocation,
		bool bHasLastKnownLocation,
		float StepDistance,
		FVector& OutAdvanceLocation
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Navigation")
	static bool FindTacticalStrafePosition(
		AAIController* AIController,
		AActor* TargetActor,
		int32 PreferredSideSign,
		float StrafeDistance,
		FVector& OutStrafeLocation
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Navigation")
	static bool FindReloadEvadePosition(
		AAIController* AIController,
		AActor* ThreatActor,
		float DesiredDistance,
		FVector& OutMoveLocation
	);
};
