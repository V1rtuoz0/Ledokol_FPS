#include "ArktikaSaveGame.h"
#include "Engine/DataAsset.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"

DEFINE_LOG_CATEGORY_STATIC(LogArktikaSave, Log, All);

bool UArktikaSaveGame::MigrateIfNeeded()
{
	if (SaveFormatVersion > CurrentSaveFormatVersion)
	{
		UE_LOG(LogArktikaSave, Warning,
			TEXT("SaveGame slot '%s' has unsupported future format version %d (supported <= %d)."),
			*SlotName, SaveFormatVersion, CurrentSaveFormatVersion);
		return false;
	}

	if (SaveFormatVersion <= 0)
	{
		// Upgrade legacy v0 / unversioned saves to v1 defaults safely.
		if (SlotName.IsEmpty())
		{
			SlotName = UArktikaSaveSubsystem::DefaultPrimarySlotName;
		}
		if (SavedAtUtc == FDateTime())
		{
			SavedAtUtc = FDateTime::UtcNow();
		}
		CheckpointData.Health = FMath::Max(0.0f, CheckpointData.Health);
		CheckpointData.Armor = FMath::Max(0.0f, CheckpointData.Armor);
		CheckpointData.Infection = FMath::Max(0.0f, CheckpointData.Infection);
		CheckpointData.SlowMoEnergy = FMath::Max(0.0f, CheckpointData.SlowMoEnergy);
		SaveFormatVersion = CurrentSaveFormatVersion;
	}

	return true;
}

FArktikaSaveSlotSummary UArktikaSaveGame::BuildSummary() const
{
	FArktikaSaveSlotSummary Summary;
	Summary.SlotName = SlotName;
	Summary.DisplayLabel = DisplayLabel.IsEmpty() ? SlotName : DisplayLabel;
	Summary.LevelName = CheckpointData.LevelName;
	Summary.CheckpointID = CheckpointData.CheckpointID;
	Summary.SavedAtUtc = SavedAtUtc;
	Summary.SaveFormatVersion = SaveFormatVersion;
	Summary.bHasCheckpoint = bHasCheckpoint && !CheckpointData.LevelName.IsNone();
	return Summary;
}

void UArktikaSaveSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	ActiveSlotName = DefaultPrimarySlotName;
	bLoadFromCheckpoint = false;
	ReloadFromDisk();
}

void UArktikaSaveSubsystem::Deinitialize()
{
	ActiveSaveGame = nullptr;
	SaveIndex = nullptr;
	bLoadFromCheckpoint = false;
	Super::Deinitialize();
}

FString UArktikaSaveSubsystem::SanitizeSlotName(const FString& RawSlotName)
{
	FString Clean = RawSlotName.TrimStartAndEnd();
	if (Clean.IsEmpty())
	{
		return DefaultPrimarySlotName;
	}
	for (TCHAR& Ch : Clean)
	{
		const bool bValid = FChar::IsAlnum(Ch) || Ch == TEXT('_') || Ch == TEXT('-');
		if (!bValid)
		{
			Ch = TEXT('_');
		}
	}
	return Clean;
}

FString UArktikaSaveSubsystem::MakeNumberedSlotName(int32 SlotIndex)
{
	return FString::Printf(TEXT("ArktikaSlot_%d"), FMath::Max(0, SlotIndex));
}

FString UArktikaSaveSubsystem::MakeLevelSlotName(FName LevelName)
{
	const FString Short = FPackageName::GetShortName(LevelName.ToString());
	return FString::Printf(TEXT("ArktikaLevel_%s"), *SanitizeSlotName(Short));
}

FString UArktikaSaveSubsystem::GetDiskSlotName(const FString& LogicalSlotName) const
{
	const FString Clean = SanitizeSlotName(LogicalSlotName);
	return StoragePrefix.IsEmpty() ? Clean : (StoragePrefix + Clean);
}

FString UArktikaSaveSubsystem::GetDiskIndexSlotName() const
{
	return StoragePrefix.IsEmpty() ? FString(DefaultIndexSlotName) : (StoragePrefix + DefaultIndexSlotName);
}

void UArktikaSaveSubsystem::LoadIndexFromDisk()
{
	const FString IndexSlot = GetDiskIndexSlotName();
	if (UGameplayStatics::DoesSaveGameExist(IndexSlot, DefaultUserIndex))
	{
		SaveIndex = Cast<UArktikaSaveIndex>(UGameplayStatics::LoadGameFromSlot(IndexSlot, DefaultUserIndex));
	}
	if (!SaveIndex)
	{
		SaveIndex = Cast<UArktikaSaveIndex>(UGameplayStatics::CreateSaveGameObject(UArktikaSaveIndex::StaticClass()));
		SaveIndex->IndexFormatVersion = UArktikaSaveIndex::CurrentIndexFormatVersion;
		SaveIndex->ActiveSlotName = DefaultPrimarySlotName;
	}
}

bool UArktikaSaveSubsystem::PersistIndex()
{
	if (!SaveIndex)
	{
		SaveIndex = Cast<UArktikaSaveIndex>(UGameplayStatics::CreateSaveGameObject(UArktikaSaveIndex::StaticClass()));
	}
	SaveIndex->IndexFormatVersion = UArktikaSaveIndex::CurrentIndexFormatVersion;
	SaveIndex->ActiveSlotName = ActiveSlotName;
	return UGameplayStatics::SaveGameToSlot(SaveIndex, GetDiskIndexSlotName(), DefaultUserIndex);
}

UArktikaSaveGame* UArktikaSaveSubsystem::LoadAndMigrateSaveObject(const FString& LogicalSlotName) const
{
	const FString DiskSlot = GetDiskSlotName(LogicalSlotName);
	if (!UGameplayStatics::DoesSaveGameExist(DiskSlot, DefaultUserIndex))
	{
		return nullptr;
	}
	UArktikaSaveGame* Loaded = Cast<UArktikaSaveGame>(UGameplayStatics::LoadGameFromSlot(DiskSlot, DefaultUserIndex));
	if (!Loaded)
	{
		UE_LOG(LogArktikaSave, Warning, TEXT("Failed to deserialize SaveGame slot '%s'."), *DiskSlot);
		return nullptr;
	}
	if (!Loaded->MigrateIfNeeded())
	{
		return nullptr;
	}
	return Loaded;
}

void UArktikaSaveSubsystem::ReloadFromDisk()
{
	LoadIndexFromDisk();

	const FString PreferredSlot = (SaveIndex && !SaveIndex->LastUsedSlotName.IsEmpty())
		? SaveIndex->LastUsedSlotName
		: ((SaveIndex && !SaveIndex->ActiveSlotName.IsEmpty()) ? SaveIndex->ActiveSlotName : FString(DefaultPrimarySlotName));

	ActiveSlotName = SanitizeSlotName(PreferredSlot);
	ActiveSaveGame = LoadAndMigrateSaveObject(ActiveSlotName);
	if (ActiveSaveGame && SaveIndex)
	{
		SaveIndex->Slots.Add(ActiveSlotName, ActiveSaveGame->BuildSummary());
	}
}

bool UArktikaSaveSubsystem::SelectSlot(const FString& SlotName, bool bPersistIndex)
{
	const FString Clean = SanitizeSlotName(SlotName);
	ActiveSlotName = Clean;
	ActiveSaveGame = LoadAndMigrateSaveObject(Clean);
	if (SaveIndex)
	{
		SaveIndex->ActiveSlotName = ActiveSlotName;
		if (ActiveSaveGame)
		{
			SaveIndex->Slots.Add(ActiveSlotName, ActiveSaveGame->BuildSummary());
		}
		if (bPersistIndex)
		{
			PersistIndex();
		}
	}
	OnSaveStateChanged.Broadcast(ActiveSlotName);
	return true;
}

TArray<FArktikaSaveSlotSummary> UArktikaSaveSubsystem::ListSaveSlots() const
{
	TArray<FArktikaSaveSlotSummary> Result;
	if (!SaveIndex)
	{
		return Result;
	}

	Result.Reserve(SaveIndex->Slots.Num());
	for (const TPair<FString, FArktikaSaveSlotSummary>& Pair : SaveIndex->Slots)
	{
		if (UGameplayStatics::DoesSaveGameExist(GetDiskSlotName(Pair.Key), DefaultUserIndex))
		{
			Result.Add(Pair.Value);
		}
	}

	Result.Sort([](const FArktikaSaveSlotSummary& A, const FArktikaSaveSlotSummary& B)
	{
		return A.SavedAtUtc > B.SavedAtUtc;
	});
	return Result;
}

bool UArktikaSaveSubsystem::GetSlotSummary(const FString& SlotName, FArktikaSaveSlotSummary& OutSummary) const
{
	const FString Clean = SanitizeSlotName(SlotName);
	if (SaveIndex)
	{
		if (const FArktikaSaveSlotSummary* Found = SaveIndex->Slots.Find(Clean))
		{
			if (UGameplayStatics::DoesSaveGameExist(GetDiskSlotName(Clean), DefaultUserIndex))
			{
				OutSummary = *Found;
				return true;
			}
		}
	}

	if (const UArktikaSaveGame* Loaded = LoadAndMigrateSaveObject(Clean))
	{
		OutSummary = Loaded->BuildSummary();
		return true;
	}
	return false;
}

bool UArktikaSaveSubsystem::DeleteSlot(const FString& SlotName)
{
	const FString Clean = SanitizeSlotName(SlotName);
	const FString DiskSlot = GetDiskSlotName(Clean);
	bool bDeleted = true;
	if (UGameplayStatics::DoesSaveGameExist(DiskSlot, DefaultUserIndex))
	{
		bDeleted = UGameplayStatics::DeleteGameInSlot(DiskSlot, DefaultUserIndex);
	}

	if (SaveIndex)
	{
		SaveIndex->Slots.Remove(Clean);
		if (SaveIndex->LastUsedSlotName == Clean)
		{
			SaveIndex->LastUsedSlotName.Reset();
			// Promote the most recently saved remaining valid slot, if any.
			const TArray<FArktikaSaveSlotSummary> Remaining = ListSaveSlots();
			if (Remaining.Num() > 0)
			{
				SaveIndex->LastUsedSlotName = Remaining[0].SlotName;
			}
		}
		PersistIndex();
	}

	if (ActiveSlotName == Clean)
	{
		ActiveSaveGame = nullptr;
		bLoadFromCheckpoint = false;
	}

	OnSaveStateChanged.Broadcast(Clean);
	return bDeleted;
}

bool UArktikaSaveSubsystem::SaveCheckpointToSlot(
	const FString& SlotName,
	const FArktikaCheckpointData& Checkpoint,
	const FArktikaWorldSnapshotData& WorldSnapshot,
	const FString& DisplayLabel)
{
	const FString Clean = SanitizeSlotName(SlotName);
	UArktikaSaveGame* SaveObj = Cast<UArktikaSaveGame>(
		UGameplayStatics::CreateSaveGameObject(UArktikaSaveGame::StaticClass()));
	if (!SaveObj)
	{
		return false;
	}

	SaveObj->SaveFormatVersion = UArktikaSaveGame::CurrentSaveFormatVersion;
	SaveObj->SlotName = Clean;
	SaveObj->DisplayLabel = DisplayLabel.IsEmpty()
		? FString::Printf(TEXT("%s (CP %d)"), *Checkpoint.LevelName.ToString(), Checkpoint.CheckpointID)
		: DisplayLabel;
	SaveObj->SavedAtUtc = FDateTime::UtcNow();
	SaveObj->bHasCheckpoint = !Checkpoint.LevelName.IsNone();
	SaveObj->CheckpointData = Checkpoint;
	SaveObj->WorldSnapshot = WorldSnapshot;

	const bool bSaved = UGameplayStatics::SaveGameToSlot(SaveObj, GetDiskSlotName(Clean), DefaultUserIndex);
	if (!bSaved)
	{
		UE_LOG(LogArktikaSave, Error, TEXT("Failed to persist SaveGame to disk slot '%s'."), *GetDiskSlotName(Clean));
		return false;
	}

	ActiveSlotName = Clean;
	ActiveSaveGame = SaveObj;

	if (!SaveIndex)
	{
		LoadIndexFromDisk();
	}
	if (SaveIndex)
	{
		SaveIndex->ActiveSlotName = Clean;
		SaveIndex->LastUsedSlotName = Clean;
		SaveIndex->Slots.Add(Clean, SaveObj->BuildSummary());
		PersistIndex();
	}

	OnSaveStateChanged.Broadcast(Clean);
	UE_LOG(LogArktikaSave, Log, TEXT("Saved checkpoint CP=%d level='%s' to slot '%s' (v%d)."),
		Checkpoint.CheckpointID, *Checkpoint.LevelName.ToString(), *Clean, SaveObj->SaveFormatVersion);
	return true;
}

bool UArktikaSaveSubsystem::SaveCheckpointToActiveSlot(
	const FArktikaCheckpointData& Checkpoint,
	const FArktikaWorldSnapshotData& WorldSnapshot)
{
	return SaveCheckpointToSlot(ActiveSlotName, Checkpoint, WorldSnapshot);
}

bool UArktikaSaveSubsystem::LoadSlot(const FString& SlotName, UArktikaSaveGame*& OutSaveGame)
{
	const FString Clean = SanitizeSlotName(SlotName);
	UArktikaSaveGame* Loaded = LoadAndMigrateSaveObject(Clean);
	OutSaveGame = Loaded;
	if (!Loaded)
	{
		return false;
	}

	ActiveSlotName = Clean;
	ActiveSaveGame = Loaded;
	if (SaveIndex)
	{
		SaveIndex->ActiveSlotName = Clean;
		SaveIndex->LastUsedSlotName = Clean;
		SaveIndex->Slots.Add(Clean, Loaded->BuildSummary());
		PersistIndex();
	}
	OnSaveStateChanged.Broadcast(Clean);
	return true;
}

void UArktikaSaveSubsystem::GetActiveCheckpointAndSnapshot(
	bool& bOutHasCheckpoint,
	FArktikaCheckpointData& OutCheckpoint,
	FArktikaWorldSnapshotData& OutWorldSnapshot) const
{
	if (HasCheckpoint() && ActiveSaveGame)
	{
		bOutHasCheckpoint = true;
		OutCheckpoint = ActiveSaveGame->CheckpointData;
		OutWorldSnapshot = ActiveSaveGame->WorldSnapshot;
		return;
	}
	bOutHasCheckpoint = false;
	OutCheckpoint = FArktikaCheckpointData();
	OutWorldSnapshot = FArktikaWorldSnapshotData();
}

bool UArktikaSaveSubsystem::HasCheckpoint() const
{
	return ActiveSaveGame != nullptr
		&& ActiveSaveGame->bHasCheckpoint
		&& !ActiveSaveGame->CheckpointData.LevelName.IsNone();
}

bool UArktikaSaveSubsystem::HasCheckpointInSlot(const FString& SlotName) const
{
	const FString Clean = SanitizeSlotName(SlotName);
	if (Clean == ActiveSlotName && ActiveSaveGame)
	{
		return HasCheckpoint();
	}
	FArktikaSaveSlotSummary Summary;
	return GetSlotSummary(Clean, Summary) && Summary.bHasCheckpoint;
}

FString UArktikaSaveSubsystem::ResolveLevelNameToMapPath(FName LevelName)
{
	if (LevelName.IsNone())
	{
		return FString();
	}
	const FString Raw = LevelName.ToString();
	if (Raw.StartsWith(TEXT("/Game/")) && !Raw.Contains(TEXT("MainMenu")) && FPackageName::DoesPackageExist(Raw))
	{
		return Raw;
	}
	FString Short = FPackageName::GetShortName(Raw);
	if (Short.StartsWith(TEXT("UEDPIE_")))
	{
		// Strip "UEDPIE_<N>_" prefix when a PIE world name is passed in.
		const int32 FirstUnderscore = Short.Find(TEXT("_"));
		if (FirstUnderscore != INDEX_NONE)
		{
			const int32 SecondUnderscore = Short.Find(TEXT("_"), ESearchCase::IgnoreCase, ESearchDir::FromStart, FirstUnderscore + 1);
			if (SecondUnderscore != INDEX_NONE)
			{
				Short = Short.Mid(SecondUnderscore + 1);
			}
		}
	}
	if (Short.IsEmpty())
	{
		return FString();
	}
	const FString Map = TEXT("/Game/Root/Levels/") + Short;
	if (Map.Contains(TEXT("MainMenu")) || !FPackageName::DoesPackageExist(Map))
	{
		return FString();
	}
	return Map;
}

FString UArktikaSaveSubsystem::GetCheckpointMapPath() const
{
	if (!HasCheckpoint())
	{
		return FString();
	}
	return ResolveLevelNameToMapPath(ActiveSaveGame->CheckpointData.LevelName);
}

FString UArktikaSaveSubsystem::GetSlotMapPath(const FString& SlotName) const
{
	FArktikaSaveSlotSummary Summary;
	if (!GetSlotSummary(SlotName, Summary) || !Summary.bHasCheckpoint)
	{
		return FString();
	}
	return ResolveLevelNameToMapPath(Summary.LevelName);
}

void UArktikaSaveSubsystem::ClearActiveCheckpoint()
{
	DeleteSlot(ActiveSlotName);
	bLoadFromCheckpoint = false;
}

bool UArktikaSaveSubsystem::ConsumePendingCheckpointRestore()
{
	const bool bWasPending = bLoadFromCheckpoint && HasCheckpoint();
	bLoadFromCheckpoint = false;
	return bWasPending;
}

bool UArktikaSaveSubsystem::PrepareLevelTravel(const FString& MapPath, EArktikaTravelMode Mode)
{
	if (MapPath.IsEmpty() || !FPackageName::DoesPackageExist(MapPath))
	{
		return false;
	}
	if (Mode == EArktikaTravelMode::Restart)
	{
		ClearActiveCheckpoint();
	}
	bLoadFromCheckpoint = (Mode == EArktikaTravelMode::Restore);
	return true;
}

FArktikaWeaponSaveData UArktikaSaveSubsystem::MakeWeaponSaveDataFromAsset(
	UDataAsset* WeaponConfig,
	int32 CurrentAmmo,
	int32 CurrentReserveAmmo,
	int32 SlotIndex)
{
	FArktikaWeaponSaveData Data;
	Data.WeaponConfigPath = WeaponConfig ? FSoftObjectPath(WeaponConfig) : FSoftObjectPath();
	Data.CurrentAmmo = CurrentAmmo;
	Data.CurrentReserveAmmo = CurrentReserveAmmo;
	Data.SlotIndex = SlotIndex;
	return Data;
}

FArktikaDroppedWeaponData UArktikaSaveSubsystem::MakeDroppedWeaponSaveData(
	UDataAsset* WeaponConfig,
	int32 CurrentAmmo,
	int32 CurrentReserveAmmo,
	int32 SlotIndex,
	const FTransform& WorldTransform)
{
	FArktikaDroppedWeaponData Dropped;
	Dropped.WeaponData = MakeWeaponSaveDataFromAsset(WeaponConfig, CurrentAmmo, CurrentReserveAmmo, SlotIndex);
	Dropped.WorldTransform = WorldTransform;
	return Dropped;
}

UDataAsset* UArktikaSaveSubsystem::ResolveWeaponConfigAsset(const FArktikaWeaponSaveData& WeaponData)
{
	if (!WeaponData.WeaponConfigPath.IsValid())
	{
		return nullptr;
	}
	return Cast<UDataAsset>(WeaponData.WeaponConfigPath.TryLoad());
}

void UArktikaSaveSubsystem::SetStorageNamespaceForTests(const FString& InPrefix)
{
	StoragePrefix = InPrefix;
	ActiveSaveGame = nullptr;
	SaveIndex = nullptr;
	ActiveSlotName = DefaultPrimarySlotName;
	bLoadFromCheckpoint = false;
	ReloadFromDisk();
}

void UArktikaSaveSubsystem::ResetStorageNamespaceForTests()
{
	StoragePrefix.Reset();
	ActiveSaveGame = nullptr;
	SaveIndex = nullptr;
	ActiveSlotName = DefaultPrimarySlotName;
	bLoadFromCheckpoint = false;
	ReloadFromDisk();
}
