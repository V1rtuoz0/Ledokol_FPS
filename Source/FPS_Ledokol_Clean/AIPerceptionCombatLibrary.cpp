#include "AIPerceptionCombatLibrary.h"
#include "AISmartObjectLibrary.h"
#include "AISquadCoordinatorSubsystem.h"
#include "AIController.h"
#include "BrainComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/LatentActionManager.h"
#include "Engine/World.h"
#include "GameFramework/DamageType.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISenseConfig_Hearing.h"
#include "TimerManager.h"

bool UAIPerceptionCombatLibrary::HasClearLineOfSight(AAIController* AIController, AActor* TargetActor)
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

bool UAIPerceptionCombatLibrary::HasClearLineOfSightToLocation(AAIController* AIController, const FVector& TargetLocation)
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

	return FVector::DistSquared(Hit.ImpactPoint, End) <= FMath::Square(85.0f);
}

bool UAIPerceptionCombatLibrary::IsCoverPositionCompromised(
	AAIController* AIController,
	AActor* ThreatActor,
	float PointBlankRadius)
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
		return true;
	}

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

bool UAIPerceptionCombatLibrary::FireLineTraceShot(
	AAIController* AIController,
	AActor* TargetActor,
	float SpreadHalfAngleDeg,
	float BulletDamage,
	float MaxRange,
	bool bDrawDebugTrace,
	FVector& OutImpactPoint)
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

	const float ConeHalfAngleRad = FMath::DegreesToRadians(FMath::Max(0.0f, SpreadHalfAngleDeg));
	const FVector ShotDir = FMath::VRandCone(AimDir, ConeHalfAngleRad);
	const float EffectiveRange = FMath::Max(500.0f, MaxRange);
	const FVector TraceEnd = TraceStart + ShotDir * EffectiveRange;

	FCollisionQueryParams Params(SCENE_QUERY_STAT(GOAPBotWeaponTrace), true);
	Params.AddIgnoredActor(ControlledPawn);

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

void UAIPerceptionCombatLibrary::EnsureHearingSenseConfigured(AAIController* AIController, float HearingRange)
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

void UAIPerceptionCombatLibrary::EmitCombatNoise(AActor* NoiseMaker, float Loudness, float MaxRange)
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

void UAIPerceptionCombatLibrary::ShutdownAndDestroyAIController(AAIController* AIController)
{
	if (!IsValid(AIController))
	{
		return;
	}

	if (UAISquadCoordinatorSubsystem* Squad = UAISquadCoordinatorSubsystem::GetForController(AIController))
	{
		Squad->UnregisterSquadMember(AIController);
	}

	if (UWorld* World = AIController->GetWorld())
	{
		if (APawn* DyingPawn = AIController->GetPawn())
		{
			UAISmartObjectLibrary::StopActiveGameplayBehaviors(DyingPawn);
		}

		World->GetTimerManager().ClearAllTimersForObject(AIController);
		World->GetLatentActionManager().RemoveActionsForObject(AIController);
	}

	if (UBrainComponent* Brain = AIController->GetBrainComponent())
	{
		Brain->StopLogic(TEXT("BotDied"));
		Brain->Deactivate();
		Brain->SetComponentTickEnabled(false);
	}

	if (UAIPerceptionComponent* Perception = AIController->GetAIPerceptionComponent())
	{
		Perception->ForgetAll();
		Perception->Deactivate();
		Perception->SetComponentTickEnabled(false);
	}

	AIController->StopMovement();
	AIController->ClearFocus(EAIFocusPriority::Gameplay);
	AIController->SetActorTickEnabled(false);
	AIController->UnPossess();
	AIController->Destroy();
}
