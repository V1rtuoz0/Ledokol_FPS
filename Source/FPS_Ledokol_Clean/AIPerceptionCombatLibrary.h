#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "AIPerceptionCombatLibrary.generated.h"

class AAIController;
class AActor;

/**
 * Modular C++ Blueprint Function Library for AI Perception, Line-of-Sight,
 * Ballistic Shot Traces, Cover Compromise Checks, Hearing Sense, and Clean Controller Teardown.
 * Extracted from UGOAPPlannerComponent to keep GOAP planning isolated and lightweight.
 */
UCLASS()
class FPS_LEDOKOL_CLEAN_API UAIPerceptionCombatLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "AI|Combat")
	static bool HasClearLineOfSight(AAIController* AIController, AActor* TargetActor);

	UFUNCTION(BlueprintCallable, Category = "AI|Combat")
	static bool HasClearLineOfSightToLocation(AAIController* AIController, const FVector& TargetLocation);

	UFUNCTION(BlueprintCallable, Category = "AI|Combat")
	static bool IsCoverPositionCompromised(
		AAIController* AIController,
		AActor* ThreatActor,
		float PointBlankRadius
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Combat")
	static bool FireLineTraceShot(
		AAIController* AIController,
		AActor* TargetActor,
		float SpreadHalfAngleDeg,
		float BulletDamage,
		float MaxRange,
		bool bDrawDebugTrace,
		FVector& OutImpactPoint
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	static void EnsureHearingSenseConfigured(AAIController* AIController, float HearingRange = 2200.0f);

	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	static void EmitCombatNoise(AActor* NoiseMaker, float Loudness = 1.0f, float MaxRange = 2200.0f);

	UFUNCTION(BlueprintCallable, Category = "AI|Combat")
	static void ShutdownAndDestroyAIController(AAIController* AIController);
};
