#include "Misc/AutomationTest.h"
#include "ArktikaSaveGame.h"
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

// =============================================================================
// Test 1: Version Migration & Compatibility Validation
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FArktikaSaveTest_VersionMigration,
	"FPS_Ledokol_Clean.SaveGame.VersionMigrationAndValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FArktikaSaveTest_VersionMigration::RunTest(const FString& Parameters)
{
	UArktikaSaveGame* LegacySave = NewObject<UArktikaSaveGame>(GetTransientPackage());
	LegacySave->SaveFormatVersion = 0;
	LegacySave->SlotName.Empty();
	LegacySave->CheckpointData.Health = -25.0f;
	LegacySave->CheckpointData.Armor = -10.0f;
	LegacySave->CheckpointData.LevelName = FName(TEXT("L_LvL_Na_Kubah"));
	LegacySave->bHasCheckpoint = true;

	TestTrue(TEXT("Legacy v0 save migrates cleanly"), LegacySave->MigrateIfNeeded());
	TestEqual(TEXT("Format upgraded to current version"), LegacySave->SaveFormatVersion, UArktikaSaveGame::CurrentSaveFormatVersion);
	TestFalse(TEXT("Default slot name assigned"), LegacySave->SlotName.IsEmpty());
	TestTrue(TEXT("Negative health clamped"), LegacySave->CheckpointData.Health >= 0.0f);
	TestTrue(TEXT("Negative armor clamped"), LegacySave->CheckpointData.Armor >= 0.0f);

	UArktikaSaveGame* FutureSave = NewObject<UArktikaSaveGame>(GetTransientPackage());
	FutureSave->SaveFormatVersion = UArktikaSaveGame::CurrentSaveFormatVersion + 99;
	TestFalse(TEXT("Unsupported future save version rejected"), FutureSave->MigrateIfNeeded());

	return true;
}

// =============================================================================
// Test 2: Multi-Slot Save, Cold Reload from Disk, List, Switch & Delete
// =============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FArktikaSaveTest_MultiSlotPersistence,
	"FPS_Ledokol_Clean.SaveGame.MultiSlotPersistenceAndColdReload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FArktikaSaveTest_MultiSlotPersistence::RunTest(const FString& Parameters)
{
	UGameInstance* DummyGI = NewObject<UGameInstance>(GetTransientPackage());
	UArktikaSaveSubsystem* SaveSub = NewObject<UArktikaSaveSubsystem>(DummyGI);

	const FString TestPrefix = TEXT("UnitTest_ArktikaSave_");
	const FString Slot0 = UArktikaSaveSubsystem::MakeNumberedSlotName(0);
	const FString Slot1 = UArktikaSaveSubsystem::MakeLevelSlotName(FName(TEXT("L_MedOtsek_new")));

	ON_SCOPE_EXIT
	{
		UGameplayStatics::DeleteGameInSlot(TestPrefix + Slot0, UArktikaSaveSubsystem::DefaultUserIndex);
		UGameplayStatics::DeleteGameInSlot(TestPrefix + Slot1, UArktikaSaveSubsystem::DefaultUserIndex);
		UGameplayStatics::DeleteGameInSlot(TestPrefix + UArktikaSaveSubsystem::DefaultIndexSlotName, UArktikaSaveSubsystem::DefaultUserIndex);
	};

	SaveSub->SetStorageNamespaceForTests(TestPrefix);
	TestFalse(TEXT("Fresh test namespace has no checkpoint"), SaveSub->HasCheckpoint());

	// Save Slot 0 (Level 1)
	FArktikaCheckpointData Cp0;
	Cp0.CheckpointID = 2;
	Cp0.LevelName = FName(TEXT("L_LvL_Na_Kubah"));
	Cp0.SpawnTransform = FTransform(FRotator(0.0f, 90.0f, 0.0f), FVector(120.0f, -340.0f, 100.0f));
	Cp0.Health = 78.5f;
	Cp0.Armor = 45.0f;
	Cp0.Infection = 18.0f;
	Cp0.MedKitCount = 2;
	Cp0.SlowMoEnergy = 64.0f;
	Cp0.ActiveSlotIndex = 1;

	FArktikaWeaponSaveData W0;
	W0.WeaponConfigPath = FSoftObjectPath(TEXT("/Game/Root/Assets/Weapons/KIPARIS/DA_Kiparis.DA_Kiparis"));
	W0.CurrentAmmo = 17;
	W0.CurrentReserveAmmo = 60;
	W0.SlotIndex = 1;
	Cp0.SavedWeapons.Add(W0);

	FArktikaWorldSnapshotData World0;
	World0.DefeatedEnemyIDs.Add(TEXT("BP_AICharacter_1"));
	World0.OpenDoorIDs.Add(TEXT("BP_Door_2"));

	TestTrue(TEXT("Save Slot 0 succeeds"), SaveSub->SaveCheckpointToSlot(Slot0, Cp0, World0, TEXT("Level 1 CP2")));
	TestTrue(TEXT("HasCheckpoint true after save"), SaveSub->HasCheckpoint());
	TestEqual(TEXT("CheckpointMapPath resolves Level 1"), SaveSub->GetCheckpointMapPath(), FString(TEXT("/Game/Root/Levels/L_LvL_Na_Kubah")));

	// Save Slot 1 (Level 2)
	FArktikaCheckpointData Cp1 = Cp0;
	Cp1.CheckpointID = 5;
	Cp1.LevelName = FName(TEXT("L_MedOtsek_new"));
	Cp1.Health = 92.0f;
	FArktikaWorldSnapshotData World1;
	World1.RemainingMedkitIDs.Add(TEXT("BP_Medkit_3"));

	TestTrue(TEXT("Save Slot 1 succeeds"), SaveSub->SaveCheckpointToSlot(Slot1, Cp1, World1, TEXT("MedBay CP5")));
	TestEqual(TEXT("Active slot switched to Slot 1"), SaveSub->GetActiveSlotName(), Slot1);
	TestEqual(TEXT("ListSaveSlots returns both slots"), SaveSub->ListSaveSlots().Num(), 2);

	// Cold reload on a brand-new subsystem instance (simulating full game restart!)
	UArktikaSaveSubsystem* ColdSub = NewObject<UArktikaSaveSubsystem>(DummyGI);
	ColdSub->SetStorageNamespaceForTests(TestPrefix);
	TestTrue(TEXT("Cold restart restores HasCheckpoint from disk"), ColdSub->HasCheckpoint());
	TestEqual(TEXT("Cold restart restores last used slot (Slot 1)"), ColdSub->GetActiveSlotName(), Slot1);
	TestEqual(TEXT("Cold restart restores MedBay map path"), ColdSub->GetCheckpointMapPath(), FString(TEXT("/Game/Root/Levels/L_MedOtsek_new")));
	TestNotNull(TEXT("ActiveSaveGame loaded from disk"), ColdSub->GetActiveSaveGame());
	if (ColdSub->GetActiveSaveGame())
	{
		TestEqual(TEXT("Restored HP matches"), ColdSub->GetActiveSaveGame()->CheckpointData.Health, 92.0f);
		TestEqual(TEXT("Restored medkit snapshot matches"), ColdSub->GetActiveSaveGame()->WorldSnapshot.RemainingMedkitIDs.Num(), 1);
	}

	// Switch back to Slot 0 and verify full payload
	UArktikaSaveGame* Loaded0 = nullptr;
	TestTrue(TEXT("LoadSlot(Slot0) succeeds"), ColdSub->LoadSlot(Slot0, Loaded0));
	TestNotNull(TEXT("Loaded0 valid"), Loaded0);
	if (Loaded0)
	{
		TestEqual(TEXT("Slot 0 CheckpointID matches"), Loaded0->CheckpointData.CheckpointID, 2);
		TestEqual(TEXT("Slot 0 weapon count matches"), Loaded0->CheckpointData.SavedWeapons.Num(), 1);
		TestEqual(TEXT("Slot 0 defeated enemy matches"), Loaded0->WorldSnapshot.DefeatedEnemyIDs.Num(), 1);
		TestEqual(TEXT("Slot 0 open door matches"), Loaded0->WorldSnapshot.OpenDoorIDs.Num(), 1);
	}

	// PrepareLevelTravel Restore / Restart
	TestTrue(TEXT("Prepare Restore succeeds"), ColdSub->PrepareLevelTravel(TEXT("/Game/Root/Levels/L_LvL_Na_Kubah"), EArktikaTravelMode::Restore));
	TestTrue(TEXT("Pending restore flag set"), ColdSub->IsPendingCheckpointRestore());
	TestTrue(TEXT("ConsumePendingCheckpointRestore returns true once"), ColdSub->ConsumePendingCheckpointRestore());
	TestFalse(TEXT("ConsumePendingCheckpointRestore clears flag"), ColdSub->IsPendingCheckpointRestore());

	// Delete Slot 0 -> Slot 1 remains intact
	TestTrue(TEXT("DeleteSlot(Slot0) succeeds"), ColdSub->DeleteSlot(Slot0));
	TestFalse(TEXT("Slot 0 no longer has checkpoint"), ColdSub->HasCheckpointInSlot(Slot0));
	TestTrue(TEXT("Slot 1 still intact on disk"), ColdSub->HasCheckpointInSlot(Slot1));
	TestEqual(TEXT("Only 1 slot remains in list"), ColdSub->ListSaveSlots().Num(), 1);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
