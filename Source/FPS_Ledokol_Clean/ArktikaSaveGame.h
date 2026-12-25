#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ArktikaSaveGame.generated.h"

class UDataAsset;

UENUM(BlueprintType)
enum class EArktikaTravelMode : uint8
{
	Restore UMETA(DisplayName = "Restore Checkpoint"),
	Restart UMETA(DisplayName = "Restart Level"),
	Keep    UMETA(DisplayName = "Keep Save State")
};

USTRUCT(BlueprintType)
struct FPS_LEDOKOL_CLEAN_API FArktikaWeaponSaveData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Weapon")
	FSoftObjectPath WeaponConfigPath;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Weapon")
	int32 CurrentAmmo = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Weapon")
	int32 CurrentReserveAmmo = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Weapon")
	int32 SlotIndex = -1;
};

USTRUCT(BlueprintType)
struct FPS_LEDOKOL_CLEAN_API FArktikaDroppedWeaponData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Weapon")
	FArktikaWeaponSaveData WeaponData;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Weapon")
	FTransform WorldTransform = FTransform::Identity;
};

USTRUCT(BlueprintType)
struct FPS_LEDOKOL_CLEAN_API FArktikaWorldSnapshotData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|World")
	TArray<FString> RemainingMedkitIDs;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|World")
	TArray<FString> RemainingArmorIDs;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|World")
	TArray<FString> DefeatedEnemyIDs;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|World")
	TArray<FString> RemainingWeaponIDs;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|World")
	TArray<FString> OpenDoorIDs;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|World")
	TArray<FArktikaDroppedWeaponData> SavedGroundWeapons;

	void Reset()
	{
		RemainingMedkitIDs.Reset();
		RemainingArmorIDs.Reset();
		DefeatedEnemyIDs.Reset();
		RemainingWeaponIDs.Reset();
		OpenDoorIDs.Reset();
		SavedGroundWeapons.Reset();
	}
};

USTRUCT(BlueprintType)
struct FPS_LEDOKOL_CLEAN_API FArktikaCheckpointData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	int32 CheckpointID = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	FName LevelName = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	FTransform SpawnTransform = FTransform::Identity;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	float Health = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	float Armor = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	float Infection = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	int32 MedKitCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	float SlowMoEnergy = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	TArray<FArktikaWeaponSaveData> SavedWeapons;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	int32 ActiveSlotIndex = -1;
};

USTRUCT(BlueprintType)
struct FPS_LEDOKOL_CLEAN_API FArktikaSaveSlotSummary
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Slot")
	FString SlotName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Slot")
	FString DisplayLabel;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Slot")
	FName LevelName = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Slot")
	int32 CheckpointID = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Slot")
	FDateTime SavedAtUtc;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Slot")
	int32 SaveFormatVersion = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Slot")
	bool bHasCheckpoint = false;
};

/**
 * Versioned persistent SaveGame payload for a single checkpoint slot.
 */
UCLASS(BlueprintType)
class FPS_LEDOKOL_CLEAN_API UArktikaSaveGame : public USaveGame
{
	GENERATED_BODY()

public:
	static constexpr int32 CurrentSaveFormatVersion = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Meta")
	int32 SaveFormatVersion = CurrentSaveFormatVersion;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Meta")
	FString SlotName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Meta")
	FString DisplayLabel;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Meta")
	FDateTime SavedAtUtc;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	bool bHasCheckpoint = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Checkpoint")
	FArktikaCheckpointData CheckpointData;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|World")
	FArktikaWorldSnapshotData WorldSnapshot;

	/**
	 * Upgrades older save formats to CurrentSaveFormatVersion.
	 * Returns false if the save comes from a newer incompatible version.
	 */
	UFUNCTION(BlueprintCallable, Category = "Save|Migration")
	bool MigrateIfNeeded();

	/** Builds lightweight slot summary metadata for menus & slot lists. */
	UFUNCTION(BlueprintPure, Category = "Save|Meta")
	FArktikaSaveSlotSummary BuildSummary() const;
};

/**
 * Persistent index of all Arktika save slots (tracks active/last-used slot and slot metadata
 * so menus can list all slots quickly without deserializing full world snapshots).
 */
UCLASS(BlueprintType)
class FPS_LEDOKOL_CLEAN_API UArktikaSaveIndex : public USaveGame
{
	GENERATED_BODY()

public:
	static constexpr int32 CurrentIndexFormatVersion = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Index")
	int32 IndexFormatVersion = CurrentIndexFormatVersion;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Index")
	FString ActiveSlotName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Index")
	FString LastUsedSlotName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Save|Index")
	TMap<FString, FArktikaSaveSlotSummary> Slots;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FArktikaOnSaveStateChanged, const FString&, SlotName);

/**
 * Persistent multi-slot SaveGame subsystem on UGameInstance.
 * Replaces ephemeral GameInstance-only checkpoint storage and string-based reflection in ArktikaCheckpoint.
 */
UCLASS()
class FPS_LEDOKOL_CLEAN_API UArktikaSaveSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static constexpr const TCHAR* DefaultPrimarySlotName = TEXT("ArktikaSlot_0");
	static constexpr const TCHAR* DefaultIndexSlotName = TEXT("ArktikaSaveIndex");
	static constexpr int32 DefaultUserIndex = 0;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UPROPERTY(BlueprintAssignable, Category = "Arktika|Save")
	FArktikaOnSaveStateChanged OnSaveStateChanged;

	// ---- Slot naming & management ----

	UFUNCTION(BlueprintPure, Category = "Arktika|Save|Slots")
	static FString MakeNumberedSlotName(int32 SlotIndex);

	UFUNCTION(BlueprintPure, Category = "Arktika|Save|Slots")
	static FString MakeLevelSlotName(FName LevelName);

	UFUNCTION(BlueprintPure, Category = "Arktika|Save|Slots")
	FString GetActiveSlotName() const { return ActiveSlotName; }

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save|Slots")
	bool SelectSlot(const FString& SlotName, bool bPersistIndex = true);

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save|Slots")
	TArray<FArktikaSaveSlotSummary> ListSaveSlots() const;

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save|Slots")
	bool GetSlotSummary(const FString& SlotName, FArktikaSaveSlotSummary& OutSummary) const;

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save|Slots")
	bool DeleteSlot(const FString& SlotName);

	// ---- Persistent checkpoint Save / Load / Query ----

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save")
	bool SaveCheckpointToSlot(
		const FString& SlotName,
		const FArktikaCheckpointData& Checkpoint,
		const FArktikaWorldSnapshotData& WorldSnapshot,
		const FString& DisplayLabel = TEXT(""));

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save")
	bool SaveCheckpointToActiveSlot(
		const FArktikaCheckpointData& Checkpoint,
		const FArktikaWorldSnapshotData& WorldSnapshot);

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save")
	bool LoadSlot(const FString& SlotName, UArktikaSaveGame*& OutSaveGame);

	UFUNCTION(BlueprintPure, Category = "Arktika|Save")
	UArktikaSaveGame* GetActiveSaveGame() const { return ActiveSaveGame; }

	UFUNCTION(BlueprintPure, Category = "Arktika|Save")
	void GetActiveCheckpointAndSnapshot(
		bool& bOutHasCheckpoint,
		FArktikaCheckpointData& OutCheckpoint,
		FArktikaWorldSnapshotData& OutWorldSnapshot) const;

	UFUNCTION(BlueprintPure, Category = "Arktika|Save")
	bool HasCheckpoint() const;

	UFUNCTION(BlueprintPure, Category = "Arktika|Save")
	bool HasCheckpointInSlot(const FString& SlotName) const;

	UFUNCTION(BlueprintPure, Category = "Arktika|Save")
	FString GetCheckpointMapPath() const;

	UFUNCTION(BlueprintPure, Category = "Arktika|Save")
	FString GetSlotMapPath(const FString& SlotName) const;

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save")
	void ClearActiveCheckpoint();

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save")
	void ReloadFromDisk();

	// ---- Level travel & restore flag ----

	UFUNCTION(BlueprintPure, Category = "Arktika|Save")
	bool IsPendingCheckpointRestore() const { return bLoadFromCheckpoint; }

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save")
	void SetPendingCheckpointRestore(bool bPending) { bLoadFromCheckpoint = bPending; }

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save")
	bool ConsumePendingCheckpointRestore();

	UFUNCTION(BlueprintCallable, Category = "Arktika|Save")
	bool PrepareLevelTravel(const FString& MapPath, EArktikaTravelMode Mode);

	// ---- Blueprint helpers for weapon config soft paths ----

	UFUNCTION(BlueprintPure, Category = "Arktika|Save|Weapon")
	static FArktikaWeaponSaveData MakeWeaponSaveDataFromAsset(
		UDataAsset* WeaponConfig,
		int32 CurrentAmmo,
		int32 CurrentReserveAmmo,
		int32 SlotIndex);

	UFUNCTION(BlueprintPure, Category = "Arktika|Save|Weapon")
	static FArktikaDroppedWeaponData MakeDroppedWeaponSaveData(
		UDataAsset* WeaponConfig,
		int32 CurrentAmmo,
		int32 CurrentReserveAmmo,
		int32 SlotIndex,
		const FTransform& WorldTransform);

	UFUNCTION(BlueprintPure, Category = "Arktika|Save|Weapon")
	static UDataAsset* ResolveWeaponConfigAsset(const FArktikaWeaponSaveData& WeaponData);

	UFUNCTION(BlueprintPure, Category = "Arktika|Save")
	static FString ResolveLevelNameToMapPath(FName LevelName);

	/** Overrides the disk slot prefix for isolated automation tests so player saves are untouched. */
	void SetStorageNamespaceForTests(const FString& InPrefix);
	void ResetStorageNamespaceForTests();

private:
	FString GetDiskSlotName(const FString& LogicalSlotName) const;
	FString GetDiskIndexSlotName() const;
	bool PersistIndex();
	void LoadIndexFromDisk();
	UArktikaSaveGame* LoadAndMigrateSaveObject(const FString& LogicalSlotName) const;
	static FString SanitizeSlotName(const FString& RawSlotName);

	UPROPERTY(Transient)
	TObjectPtr<UArktikaSaveIndex> SaveIndex;

	UPROPERTY(Transient)
	TObjectPtr<UArktikaSaveGame> ActiveSaveGame;

	FString ActiveSlotName = DefaultPrimarySlotName;
	FString StoragePrefix;
	bool bLoadFromCheckpoint = false;
};
