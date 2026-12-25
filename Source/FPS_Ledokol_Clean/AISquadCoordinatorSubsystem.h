#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "AISquadCoordinatorSubsystem.generated.h"

class AAIController;
class AActor;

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
 * Per-world F.E.A.R.-style Squad Coordinator subsystem.
 * Replaces static TMap global registries with clean UWorldSubsystem lifecycle management.
 * Coordinates role distribution (Suppressor vs FlankerLeft/FlankerRight), enemy spot
 * alerts, death rebalancing, ally spacing queries, and anti-overlap radio chatter throttling.
 */
UCLASS()
class FPS_LEDOKOL_CLEAN_API UAISquadCoordinatorSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
	virtual void Deinitialize() override;

	/** Helper to fetch the coordinator for the world owning AIController (or nullptr). */
	static UAISquadCoordinatorSubsystem* GetForController(const AAIController* AIController);

	UFUNCTION(BlueprintCallable, Category = "AI|Squad")
	void RegisterSquadMember(AAIController* AIController, FName ArchetypeName);

	UFUNCTION(BlueprintCallable, Category = "AI|Squad")
	void UnregisterSquadMember(AAIController* AIController);

	UFUNCTION(BlueprintCallable, Category = "AI|Squad")
	void ReportEnemySpottedToSquad(
		AAIController* Spotter,
		AActor* TargetActor,
		const FVector& EnemyLocation,
		float AlertRadius,
		TArray<AAIController*>& OutAlertedAllies
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Squad")
	void NotifySquadMemberDied(
		AAIController* DeadController,
		float AlertRadius,
		TArray<AAIController*>& OutSurvivingAllies
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Squad")
	EGOAPSquadRole AssignAndGetSquadRole(
		AAIController* AIController,
		AActor* TargetActor,
		FName ArchetypeName,
		int32& OutFlankSign,
		int32& OutActiveSquadSize
	);

	UFUNCTION(BlueprintCallable, Category = "AI|Squad")
	bool CanEmitSquadCallout(
		AAIController* AIController,
		float BotCooldownSeconds,
		float GlobalSquadCooldownSeconds
	);

	UFUNCTION(BlueprintPure, Category = "AI|Squad")
	void GatherNearbyAllyLocations(
		AAIController* SelfController,
		float Radius,
		TArray<FVector>& OutAllyLocations
	) const;

	UFUNCTION(BlueprintPure, Category = "AI|Squad")
	int32 GetAssignedSquadFlankSign(AAIController* SelfController) const;

	UFUNCTION(BlueprintPure, Category = "AI|Squad")
	int32 GetRegisteredMemberCount() const;

private:
	struct FSquadMemberEntry
	{
		TWeakObjectPtr<AAIController> Controller;
		FName ArchetypeName = NAME_None;
		EGOAPSquadRole Role = EGOAPSquadRole::None;
		int32 FlankSign = 0; // -1 = Left, +1 = Right, 0 = Unassigned
		double LastCalloutTime = -100.0;
	};

	void PruneInvalidMembers() const;
	double GetCurrentTimeSeconds() const;

	mutable TArray<FSquadMemberEntry> Members;
	double LastGlobalCalloutTime = -100.0;
};
