#include "Misc/AutomationTest.h"
#include "AIController.h"
#include "AIPerceptionCombatLibrary.h"
#include "AISmartObjectLibrary.h"
#include "AISquadCoordinatorSubsystem.h"
#include "AITacticalNavigationLibrary.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Misc/ScopeExit.h"
#include "SmartObjectRuntime.h"
#if WITH_EDITOR
#include "Editor.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

// =============================================================================
// Test 1: Squad Coordinator Subsystem (Role Distribution, Alerts, Death Rebalance, Throttle)
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIModulesTest_SquadCoordinator,
	"FPS_Ledokol_Clean.AIModules.SquadCoordinatorSubsystem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FAIModulesTest_SquadCoordinator::RunTest(const FString& Parameters)
{
#if WITH_EDITOR
	UWorld* TestWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
#else
	UWorld* TestWorld = nullptr;
#endif
	if (!TestNotNull(TEXT("Editor test world available"), TestWorld))
	{
		return false;
	}

	UAISquadCoordinatorSubsystem* Squad = TestWorld->GetSubsystem<UAISquadCoordinatorSubsystem>();
	if (!TestNotNull(TEXT("UAISquadCoordinatorSubsystem available on world"), Squad))
	{
		return false;
	}

	TArray<AActor*> SpawnedActors;
	ON_SCOPE_EXIT
	{
		for (AActor* Actor : SpawnedActors)
		{
			if (AAIController* Ctrl = Cast<AAIController>(Actor))
			{
				Squad->UnregisterSquadMember(Ctrl);
				Ctrl->UnPossess();
			}
		}
		for (AActor* Actor : SpawnedActors)
		{
			if (IsValid(Actor))
			{
				Actor->Destroy();
			}
		}
	};

	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags = RF_Transient;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	auto SpawnBotPair = [&](const FVector& Loc) -> AAIController*
	{
		APawn* P = TestWorld->SpawnActor<APawn>(APawn::StaticClass(), Loc, FRotator::ZeroRotator, SpawnParams);
		AAIController* C = TestWorld->SpawnActor<AAIController>(AAIController::StaticClass(), Loc, FRotator::ZeroRotator, SpawnParams);
		if (P) SpawnedActors.Add(P);
		if (C) SpawnedActors.Add(C);
		if (P && C)
		{
			C->Possess(P);
		}
		return C;
	};

	AAIController* MG = SpawnBotPair(FVector(0.f, 0.f, 0.f));
	AAIController* Shotgun1 = SpawnBotPair(FVector(250.f, 100.f, 0.f));
	AAIController* Rifle = SpawnBotPair(FVector(-220.f, 150.f, 0.f));
	APawn* Target = TestWorld->SpawnActor<APawn>(APawn::StaticClass(), FVector(900.f, 0.f, 0.f), FRotator::ZeroRotator, SpawnParams);
	if (Target) SpawnedActors.Add(Target);

	Squad->RegisterSquadMember(MG, FName(TEXT("Machine_Gunner")));
	Squad->RegisterSquadMember(Shotgun1, FName(TEXT("Shotgun_Rush")));
	Squad->RegisterSquadMember(Rifle, FName(TEXT("Rifleman")));
	TestEqual(TEXT("Three squad members registered"), Squad->GetRegisteredMemberCount(), 3);

	int32 FlankMG = 99, SquadSize = 0;
	const EGOAPSquadRole RoleMG = Squad->AssignAndGetSquadRole(MG, Target, FName(TEXT("Machine_Gunner")), FlankMG, SquadSize);
	TestEqual(TEXT("Squad size is 3"), SquadSize, 3);
	TestEqual(TEXT("Machine_Gunner assigned Suppressor"), RoleMG, EGOAPSquadRole::Suppressor);
	TestEqual(TEXT("Suppressor flank sign is 0"), FlankMG, 0);

	int32 FlankSG = 0, SizeSG = 0;
	const EGOAPSquadRole RoleSG = Squad->AssignAndGetSquadRole(Shotgun1, Target, FName(TEXT("Shotgun_Rush")), FlankSG, SizeSG);
	TestTrue(TEXT("Shotgunner assigned Flanker"), RoleSG == EGOAPSquadRole::FlankerLeft || RoleSG == EGOAPSquadRole::FlankerRight);
	TestTrue(TEXT("Shotgunner has non-zero flank sign"), FlankSG != 0);

	// Alert propagation
	TArray<AAIController*> Alerted;
	Squad->ReportEnemySpottedToSquad(MG, Target, Target->GetActorLocation(), 1500.f, Alerted);
	TestEqual(TEXT("Alerted both living allies"), Alerted.Num(), 2);

	// Anti-overlap radio chatter throttle
	TestTrue(TEXT("First callout permitted"), Squad->CanEmitSquadCallout(MG, 3.0f, 1.5f));
	TestFalse(TEXT("Immediate overlapping ally callout throttled"), Squad->CanEmitSquadCallout(Shotgun1, 3.0f, 1.5f));

	// Death rebalance
	TArray<AAIController*> Survivors;
	Squad->NotifySquadMemberDied(MG, 1500.f, Survivors);
	TestEqual(TEXT("Two survivors notified after MG death"), Survivors.Num(), 2);
	TestEqual(TEXT("Registered count dropped to 2"), Squad->GetRegisteredMemberCount(), 2);

	// Rifleman now promoted to Suppressor while Shotgunner stays Flanker
	int32 FlankRifle = 99, SizeAfter = 0;
	const EGOAPSquadRole NewRoleRifle = Squad->AssignAndGetSquadRole(Rifle, Target, FName(TEXT("Rifleman")), FlankRifle, SizeAfter);
	TestEqual(TEXT("Squad size now 2"), SizeAfter, 2);
	TestEqual(TEXT("Rifleman promoted to Suppressor"), NewRoleRifle, EGOAPSquadRole::Suppressor);

	return true;
}

// =============================================================================
// Test 2: SmartObject & Perception/Navigation Modular Libraries Null/Invalid Handle Safety
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIModulesTest_ModularSafety,
	"FPS_Ledokol_Clean.AIModules.ModularLibrariesNullAndHandleSafety",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FAIModulesTest_ModularSafety::RunTest(const FString& Parameters)
{
	// Invalid Smart Object handle must safely no-op and stay invalid
	FSmartObjectClaimHandle InvalidHandle;
	TestFalse(TEXT("Invalid handle reports not valid"), UAISmartObjectLibrary::IsSmartObjectClaimValid(nullptr, InvalidHandle));
	TestFalse(TEXT("ReleaseSmartObjectClaim safely ignores invalid handle"), UAISmartObjectLibrary::ReleaseSmartObjectClaim(nullptr, InvalidHandle));
	TestFalse(TEXT("AbortAndReleaseSmartObject safely ignores invalid handle"), UAISmartObjectLibrary::AbortAndReleaseSmartObject(nullptr, InvalidHandle));
	TestFalse(TEXT("Handle stays invalid"), InvalidHandle.IsValid());

	// Null controller safety across Perception/Combat and Tactical Navigation libraries
	FVector Impact = FVector(1.f, 2.f, 3.f);
	TestFalse(TEXT("HasClearLineOfSight handles null"), UAIPerceptionCombatLibrary::HasClearLineOfSight(nullptr, nullptr));
	TestFalse(TEXT("HasClearLineOfSightToLocation handles null"), UAIPerceptionCombatLibrary::HasClearLineOfSightToLocation(nullptr, FVector::ZeroVector));
	TestFalse(TEXT("IsCoverPositionCompromised handles null"), UAIPerceptionCombatLibrary::IsCoverPositionCompromised(nullptr, nullptr, 250.f));
	TestFalse(TEXT("FireLineTraceShot handles null"), UAIPerceptionCombatLibrary::FireLineTraceShot(nullptr, nullptr, 3.f, 10.f, 2000.f, false, Impact));

	FVector OutPos = FVector(1.f, 2.f, 3.f);
	TestFalse(TEXT("FindTacticalCoverPoint handles null"), UAITacticalNavigationLibrary::FindTacticalCoverPoint(nullptr, nullptr, 1000.f, OutPos));
	TestFalse(TEXT("FindFlankPosition handles null"), UAITacticalNavigationLibrary::FindFlankPosition(nullptr, nullptr, FVector::ZeroVector, false, 1000.f, OutPos));
	TestFalse(TEXT("FindReloadEvadePosition handles null"), UAITacticalNavigationLibrary::FindReloadEvadePosition(nullptr, nullptr, 300.f, OutPos));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
