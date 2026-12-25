#include "AISquadCoordinatorSubsystem.h"
#include "AIController.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"

bool UAISquadCoordinatorSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE || WorldType == EWorldType::Editor;
}

void UAISquadCoordinatorSubsystem::Deinitialize()
{
	Members.Reset();
	LastGlobalCalloutTime = -100.0;
	Super::Deinitialize();
}

UAISquadCoordinatorSubsystem* UAISquadCoordinatorSubsystem::GetForController(const AAIController* AIController)
{
	if (!IsValid(AIController))
	{
		return nullptr;
	}
	UWorld* World = AIController->GetWorld();
	return IsValid(World) ? World->GetSubsystem<UAISquadCoordinatorSubsystem>() : nullptr;
}

double UAISquadCoordinatorSubsystem::GetCurrentTimeSeconds() const
{
	if (const UWorld* World = GetWorld())
	{
		return World->GetTimeSeconds();
	}
	return FPlatformTime::Seconds();
}

void UAISquadCoordinatorSubsystem::PruneInvalidMembers() const
{
	Members.RemoveAll([](const FSquadMemberEntry& E)
	{
		if (!E.Controller.IsValid())
		{
			return true;
		}
		APawn* P = E.Controller->GetPawn();
		return !IsValid(P);
	});
}

void UAISquadCoordinatorSubsystem::RegisterSquadMember(AAIController* AIController, FName ArchetypeName)
{
	if (!IsValid(AIController))
	{
		return;
	}

	PruneInvalidMembers();

	for (FSquadMemberEntry& Entry : Members)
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

	FSquadMemberEntry NewEntry;
	NewEntry.Controller = AIController;
	NewEntry.ArchetypeName = ArchetypeName;
	Members.Add(NewEntry);
}

void UAISquadCoordinatorSubsystem::UnregisterSquadMember(AAIController* AIController)
{
	if (!IsValid(AIController))
	{
		return;
	}

	Members.RemoveAll([AIController](const FSquadMemberEntry& E)
	{
		return !E.Controller.IsValid() || E.Controller.Get() == AIController;
	});
}

void UAISquadCoordinatorSubsystem::ReportEnemySpottedToSquad(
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
	if (!IsValid(SpotterPawn))
	{
		return;
	}

	PruneInvalidMembers();

	const FVector SpotterLoc = SpotterPawn->GetActorLocation();
	const float MaxDistSq = FMath::Square(FMath::Max(300.0f, AlertRadius));

	for (const FSquadMemberEntry& Entry : Members)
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

void UAISquadCoordinatorSubsystem::NotifySquadMemberDied(
	AAIController* DeadController,
	float AlertRadius,
	TArray<AAIController*>& OutSurvivingAllies)
{
	OutSurvivingAllies.Reset();
	if (!IsValid(DeadController))
	{
		return;
	}

	APawn* DeadPawn = DeadController->GetPawn();
	const bool bHasDeadLoc = IsValid(DeadPawn);
	const FVector DeadLoc = bHasDeadLoc ? DeadPawn->GetActorLocation() : FVector::ZeroVector;

	UnregisterSquadMember(DeadController);
	PruneInvalidMembers();

	const float MaxDistSq = FMath::Square(FMath::Max(300.0f, AlertRadius));
	for (FSquadMemberEntry& Entry : Members)
	{
		AAIController* AllyCtrl = Entry.Controller.Get();
		if (!IsValid(AllyCtrl))
		{
			continue;
		}

		// Reset role so surviving squad dynamically re-balances on next tick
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

EGOAPSquadRole UAISquadCoordinatorSubsystem::AssignAndGetSquadRole(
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
	if (!IsValid(SelfPawn))
	{
		return EGOAPSquadRole::Assault;
	}

	// Cluster nearby living squadmates within 2000 cm into an active tactical squad
	const FVector SelfLoc = SelfPawn->GetActorLocation();
	const float ClusterRadiusSq = FMath::Square(2000.0f);
	TArray<int32> SquadIndices;
	for (int32 i = 0; i < Members.Num(); ++i)
	{
		AAIController* Ctrl = Members[i].Controller.Get();
		APawn* P = IsValid(Ctrl) ? Ctrl->GetPawn() : nullptr;
		if (IsValid(P) && FVector::DistSquared2D(SelfLoc, P->GetActorLocation()) <= ClusterRadiusSq)
		{
			SquadIndices.Add(i);
		}
	}

	OutActiveSquadSize = FMath::Max(1, SquadIndices.Num());
	if (SquadIndices.Num() <= 1)
	{
		for (FSquadMemberEntry& E : Members)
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
		const FSquadMemberEntry& E = Members[MemberIdx];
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
		FSquadMemberEntry& E = Members[MemberIdx];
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

	for (const FSquadMemberEntry& E : Members)
	{
		if (E.Controller.Get() == AIController)
		{
			OutFlankSign = E.FlankSign;
			return E.Role;
		}
	}

	return EGOAPSquadRole::Assault;
}

bool UAISquadCoordinatorSubsystem::CanEmitSquadCallout(
	AAIController* AIController,
	float BotCooldownSeconds,
	float GlobalSquadCooldownSeconds)
{
	if (!IsValid(AIController))
	{
		return false;
	}

	PruneInvalidMembers();

	const double Now = GetCurrentTimeSeconds();
	const double GlobalCd = FMath::Max(0.25f, GlobalSquadCooldownSeconds);
	if ((Now - LastGlobalCalloutTime) < GlobalCd)
	{
		return false;
	}

	FSquadMemberEntry* SelfEntry = nullptr;
	for (FSquadMemberEntry& E : Members)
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
		SelfEntry = Members.Num() > 0 ? &Members.Last() : nullptr;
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
	LastGlobalCalloutTime = Now;
	return true;
}

void UAISquadCoordinatorSubsystem::GatherNearbyAllyLocations(
	AAIController* SelfController,
	float Radius,
	TArray<FVector>& OutAllyLocations) const
{
	OutAllyLocations.Reset();
	if (!IsValid(SelfController))
	{
		return;
	}
	APawn* SelfPawn = SelfController->GetPawn();
	if (!IsValid(SelfPawn))
	{
		return;
	}

	PruneInvalidMembers();

	const FVector SelfLoc = SelfPawn->GetActorLocation();
	const float RadiusSq = FMath::Square(Radius);
	for (const FSquadMemberEntry& E : Members)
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

int32 UAISquadCoordinatorSubsystem::GetAssignedSquadFlankSign(AAIController* SelfController) const
{
	if (!IsValid(SelfController))
	{
		return 0;
	}
	PruneInvalidMembers();
	for (const FSquadMemberEntry& E : Members)
	{
		if (E.Controller.Get() == SelfController)
		{
			return E.FlankSign;
		}
	}
	return 0;
}

int32 UAISquadCoordinatorSubsystem::GetRegisteredMemberCount() const
{
	PruneInvalidMembers();
	return Members.Num();
}
