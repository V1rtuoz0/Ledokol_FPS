#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "SmartObjectRuntime.h"
#include "AISmartObjectLibrary.generated.h"

class AAIController;
class AActor;

/**
 * Modular C++ Blueprint Function Library encapsulating all UE5 Smart Object
 * slot querying, claiming, ownership-verified release, atomic abort-and-release,
 * and GameplayBehavior cleanup. Extracted from UGOAPPlannerComponent.
 */
UCLASS()
class FPS_LEDOKOL_CLEAN_API UAISmartObjectLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "AI|SmartObject")
	static bool FindAndClaimNearestSmartObject(
		AAIController* AIController,
		float SearchRadius,
		FGameplayTagQuery ActivityRequirements,
		FSmartObjectClaimHandle& OutClaimHandle,
		FTransform& OutSlotTransform,
		AActor*& OutSmartObjectOwner
	);

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "AI|SmartObject")
	static bool FindAndClaimBestSmartObject(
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

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "AI|SmartObject")
	static bool ClaimSmartObjectOnActor(
		AAIController* AIController,
		AActor* SmartObjectActor,
		FSmartObjectClaimHandle& OutClaimHandle,
		FTransform& OutSlotTransform
	);

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "AI|SmartObject")
	static bool ReleaseSmartObjectClaim(
		AAIController* AIController,
		UPARAM(ref) FSmartObjectClaimHandle& ClaimHandle
	);

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "AI|SmartObject")
	static bool AbortAndReleaseSmartObject(
		AAIController* AIController,
		UPARAM(ref) FSmartObjectClaimHandle& ClaimHandle
	);

	UFUNCTION(BlueprintPure, Category = "AI|SmartObject")
	static bool IsSmartObjectClaimValid(
		const AAIController* AIController,
		const FSmartObjectClaimHandle& ClaimHandle
	);

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "AI|SmartObject")
	static bool GetClaimedSmartObjectSlotTransform(
		AAIController* AIController,
		const FSmartObjectClaimHandle& ClaimHandle,
		FTransform& OutSlotTransform
	);

	UFUNCTION(BlueprintCallable, Category = "AI|SmartObject")
	static void StopActiveGameplayBehaviors(AActor* Avatar);
};
