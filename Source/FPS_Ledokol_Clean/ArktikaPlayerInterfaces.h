#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "UObject/Interface.h"
#include "ArktikaPlayerInterfaces.generated.h"

class UUserWidget;

UINTERFACE(MinimalAPI, Blueprintable)
class UArktikaPlayerStateProvider : public UInterface
{
	GENERATED_BODY()
};

/**
 * Minimal typed interface implemented by BP_PlayerCharacter so C++ UI/pause/feedback
 * systems never rely on string-based FindFProperty lookups.
 */
class FPS_LEDOKOL_CLEAN_API IArktikaPlayerStateProvider
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Arktika|Player")
	void GetPlayerVitalState(
		float& OutHealth,
		float& OutMaxHealth,
		float& OutArmor,
		float& OutMaxArmor,
		bool& bOutIsDead,
		bool& bOutDeathFallFinished) const;

	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Arktika|Player")
	UUserWidget* GetPlayerHUDWidget() const;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FArktikaOnPlayerHealthChanged, float, NewHealth, float, MaxHealth, float, Delta);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FArktikaOnPlayerArmorChanged, float, NewArmor, float, MaxArmor, float, Delta);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FArktikaOnPlayerArmorBroken);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FArktikaOnPlayerInfectionChanged, float, NewInfection, float, MaxInfection);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FArktikaOnPlayerSlowMoChanged, bool, bSlowMoActive, float, EnergyRatio);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FArktikaOnPlayerDied);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FArktikaOnPlayerDeathFallFinished);

/**
 * Lightweight typed C++ event & state bridge attached to BP_PlayerCharacter.
 * Blueprint components (AC_PlayerHealth, AC_PlayerArmor, AC_PlayerInfection, AC_PlayerSlowMotion)
 * push state updates here, while C++ subsystems (UArktikaHitOverlay, UArktikaPauseSubsystem)
 * subscribe via typed delegates with zero FindFProperty reflection.
 */
UCLASS(ClassGroup = (Arktika), BlueprintType, Blueprintable, meta = (BlueprintSpawnableComponent))
class FPS_LEDOKOL_CLEAN_API UArktikaPlayerEventComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UArktikaPlayerEventComponent();

	UPROPERTY(BlueprintAssignable, Category = "Arktika|Player|Events")
	FArktikaOnPlayerHealthChanged OnHealthChanged;

	UPROPERTY(BlueprintAssignable, Category = "Arktika|Player|Events")
	FArktikaOnPlayerArmorChanged OnArmorChanged;

	UPROPERTY(BlueprintAssignable, Category = "Arktika|Player|Events")
	FArktikaOnPlayerArmorBroken OnArmorBroken;

	UPROPERTY(BlueprintAssignable, Category = "Arktika|Player|Events")
	FArktikaOnPlayerInfectionChanged OnInfectionChanged;

	UPROPERTY(BlueprintAssignable, Category = "Arktika|Player|Events")
	FArktikaOnPlayerSlowMoChanged OnSlowMoChanged;

	UPROPERTY(BlueprintAssignable, Category = "Arktika|Player|Events")
	FArktikaOnPlayerDied OnPlayerDied;

	UPROPERTY(BlueprintAssignable, Category = "Arktika|Player|Events")
	FArktikaOnPlayerDeathFallFinished OnDeathFallFinished;

	/** Syncs initial health/armor/dead baseline without triggering damage/break SFX. */
	UFUNCTION(BlueprintCallable, Category = "Arktika|Player|Events")
	void InitializeVitalSnapshot(float InHealth, float InMaxHealth, float InArmor, float InMaxArmor, bool bInIsDead = false);

	UFUNCTION(BlueprintCallable, Category = "Arktika|Player|Events")
	void NotifyHealthChanged(float NewHealth, float MaxHealth);

	UFUNCTION(BlueprintCallable, Category = "Arktika|Player|Events")
	void NotifyArmorChanged(float NewArmor, float MaxArmor);

	UFUNCTION(BlueprintCallable, Category = "Arktika|Player|Events")
	void NotifyInfectionChanged(float NewInfection, float MaxInfection);

	UFUNCTION(BlueprintCallable, Category = "Arktika|Player|Events")
	void NotifySlowMoChanged(bool bSlowMoActive, float EnergyRatio);

	UFUNCTION(BlueprintCallable, Category = "Arktika|Player|Events")
	void NotifyPlayerDied();

	UFUNCTION(BlueprintCallable, Category = "Arktika|Player|Events")
	void NotifyDeathFallFinished();

	UFUNCTION(BlueprintCallable, Category = "Arktika|Player|Events")
	void RegisterHUDWidget(UUserWidget* InHUDWidget);

	UFUNCTION(BlueprintPure, Category = "Arktika|Player|Events")
	float GetCachedHealth() const { return CachedHealth; }

	UFUNCTION(BlueprintPure, Category = "Arktika|Player|Events")
	float GetCachedMaxHealth() const { return CachedMaxHealth; }

	UFUNCTION(BlueprintPure, Category = "Arktika|Player|Events")
	float GetCachedArmor() const { return CachedArmor; }

	UFUNCTION(BlueprintPure, Category = "Arktika|Player|Events")
	float GetCachedMaxArmor() const { return CachedMaxArmor; }

	UFUNCTION(BlueprintPure, Category = "Arktika|Player|Events")
	bool IsPlayerDead() const { return bCachedIsDead; }

	UFUNCTION(BlueprintPure, Category = "Arktika|Player|Events")
	bool IsDeathFallFinished() const { return bCachedDeathFallFinished; }

	UFUNCTION(BlueprintPure, Category = "Arktika|Player|Events")
	UUserWidget* GetRegisteredHUDWidget() const { return RegisteredHUDWidget.Get(); }

private:
	float CachedHealth = 100.0f;
	float CachedMaxHealth = 100.0f;
	float CachedArmor = 0.0f;
	float CachedMaxArmor = 100.0f;
	bool bCachedIsDead = false;
	bool bCachedDeathFallFinished = false;
	bool bHasVitalBaseline = false;
	TWeakObjectPtr<UUserWidget> RegisteredHUDWidget;
};
