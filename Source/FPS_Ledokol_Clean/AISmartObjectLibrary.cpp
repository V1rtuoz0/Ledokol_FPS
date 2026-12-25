#include "AISmartObjectLibrary.h"
#include "AIController.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameplayBehavior.h"
#include "GameplayBehaviorSmartObjectBehaviorDefinition.h"
#include "GameplayBehaviorSubsystem.h"
#include "GameplayTagAssetInterface.h"
#include "SmartObjectComponent.h"
#include "SmartObjectRequestTypes.h"
#include "SmartObjectSubsystem.h"
#include "SmartObjectTypes.h"

DEFINE_LOG_CATEGORY_STATIC(LogAISmartObject, Log, All);

bool UAISmartObjectLibrary::FindAndClaimNearestSmartObject(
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

bool UAISmartObjectLibrary::FindAndClaimBestSmartObject(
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

bool UAISmartObjectLibrary::ClaimSmartObjectOnActor(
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

bool UAISmartObjectLibrary::IsSmartObjectClaimValid(
	const AAIController* AIController,
	const FSmartObjectClaimHandle& ClaimHandle)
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

bool UAISmartObjectLibrary::ReleaseSmartObjectClaim(
	AAIController* AIController,
	FSmartObjectClaimHandle& ClaimHandle)
{
	if (!ClaimHandle.IsValid())
	{
		return false;
	}

	// Copy and immediately invalidate the caller's handle FIRST to guarantee re-entrancy safety
	const FSmartObjectClaimHandle LocalHandle = ClaimHandle;
	ClaimHandle.Invalidate();

	if (!IsSmartObjectClaimValid(AIController, LocalHandle))
	{
		UE_LOG(LogAISmartObject, Verbose,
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

bool UAISmartObjectLibrary::AbortAndReleaseSmartObject(
	AAIController* AIController,
	FSmartObjectClaimHandle& ClaimHandle)
{
	const FSmartObjectClaimHandle LocalHandle = ClaimHandle;
	ClaimHandle.Invalidate();

	if (!IsValid(AIController))
	{
		return false;
	}

	if (APawn* ControlledPawn = AIController->GetPawn())
	{
		StopActiveGameplayBehaviors(ControlledPawn);
	}

	FSmartObjectClaimHandle RemainingHandle = LocalHandle;
	return ReleaseSmartObjectClaim(AIController, RemainingHandle);
}

bool UAISmartObjectLibrary::GetClaimedSmartObjectSlotTransform(
	AAIController* AIController,
	const FSmartObjectClaimHandle& ClaimHandle,
	FTransform& OutSlotTransform)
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

void UAISmartObjectLibrary::StopActiveGameplayBehaviors(AActor* Avatar)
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
