#include "ArktikaPlayerInterfaces.h"
#include "Blueprint/UserWidget.h"

UArktikaPlayerEventComponent::UArktikaPlayerEventComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UArktikaPlayerEventComponent::InitializeVitalSnapshot(
	float InHealth,
	float InMaxHealth,
	float InArmor,
	float InMaxArmor,
	bool bInIsDead)
{
	CachedHealth = InHealth;
	CachedMaxHealth = FMath::Max(1.0f, InMaxHealth);
	CachedArmor = InArmor;
	CachedMaxArmor = FMath::Max(1.0f, InMaxArmor);
	bCachedIsDead = bInIsDead;
	bCachedDeathFallFinished = false;
	bHasVitalBaseline = true;
}

void UArktikaPlayerEventComponent::NotifyHealthChanged(float NewHealth, float MaxHealth)
{
	const float PrevHealth = bHasVitalBaseline ? CachedHealth : NewHealth;
	const float Delta = NewHealth - PrevHealth;
	CachedHealth = NewHealth;
	CachedMaxHealth = FMath::Max(1.0f, MaxHealth);
	bHasVitalBaseline = true;
	OnHealthChanged.Broadcast(CachedHealth, CachedMaxHealth, Delta);
}

void UArktikaPlayerEventComponent::NotifyArmorChanged(float NewArmor, float MaxArmor)
{
	const float PrevArmor = bHasVitalBaseline ? CachedArmor : NewArmor;
	const float Delta = NewArmor - PrevArmor;
	const bool bJustBroke = bHasVitalBaseline && PrevArmor > 0.0f && NewArmor <= 0.0f;
	CachedArmor = NewArmor;
	CachedMaxArmor = FMath::Max(1.0f, MaxArmor);
	bHasVitalBaseline = true;

	if (bJustBroke)
	{
		OnArmorBroken.Broadcast();
	}
	OnArmorChanged.Broadcast(CachedArmor, CachedMaxArmor, Delta);
}

void UArktikaPlayerEventComponent::NotifyInfectionChanged(float NewInfection, float MaxInfection)
{
	OnInfectionChanged.Broadcast(NewInfection, FMath::Max(1.0f, MaxInfection));
}

void UArktikaPlayerEventComponent::NotifySlowMoChanged(bool bSlowMoActive, float EnergyRatio)
{
	OnSlowMoChanged.Broadcast(bSlowMoActive, FMath::Clamp(EnergyRatio, 0.0f, 1.0f));
}

void UArktikaPlayerEventComponent::NotifyPlayerDied()
{
	if (bCachedIsDead)
	{
		return;
	}
	bCachedIsDead = true;
	bCachedDeathFallFinished = false;
	OnPlayerDied.Broadcast();
}

void UArktikaPlayerEventComponent::NotifyDeathFallFinished()
{
	bCachedIsDead = true;
	if (bCachedDeathFallFinished)
	{
		return;
	}
	bCachedDeathFallFinished = true;
	OnDeathFallFinished.Broadcast();
}

void UArktikaPlayerEventComponent::RegisterHUDWidget(UUserWidget* InHUDWidget)
{
	RegisteredHUDWidget = InHUDWidget;
}
