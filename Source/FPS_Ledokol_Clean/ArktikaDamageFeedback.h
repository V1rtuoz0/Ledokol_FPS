#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakFieldPtr.h"
#include "ArktikaDamageFeedback.generated.h"

class AActor;
class AController;
class APawn;
class UDamageType;
class UMaterialInterface;
class UPrimitiveComponent;
class USoundBase;
class UStaticMesh;

UCLASS()
class UArktikaDamageFeedback : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;

private:
    friend class FBotImpactTest;
    void WatchBot(AActor* Actor);
    UFUNCTION()
    void OnBotHit(AActor* Target, float Damage, AController* Shooter, FVector Location,
        UPrimitiveComponent* Part, FName Bone, FVector Direction, const UDamageType* Type, AActor* Causer);
    FDelegateHandle SpawnHandle;
    UPROPERTY(Transient)
    TObjectPtr<UClass> BotClass;
    UPROPERTY(Transient)
    TObjectPtr<UStaticMesh> Plane;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMaterialInterface>> Blood;
};

UCLASS()
class UArktikaHitOverlay : public UUserWidget
{
    GENERATED_BODY()
public:
    virtual void NativeOnInitialized() override;
    virtual void NativeTick(const FGeometry& Geometry, float DeltaTime) override;
    virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& Geometry,
        const FSlateRect& Clip, FSlateWindowElementList& Elements, int32 Layer,
        const FWidgetStyle& Style, bool bEnabled) const override;

private:
    friend class FArktikaHitTest;
    void SamplePlayer();
    TWeakObjectPtr<APawn> Player;
    TWeakFieldPtr<FNumericProperty> Health;
    TWeakFieldPtr<FNumericProperty> Armor;
    float LastHP = 0.f;
    float LastArmor = 0.f;
    float Red = 0.f;
    float Blue = 0.f;
    float SoundDelay = 0.f;
    int32 LastPain = INDEX_NONE;
    int32 LastBreak = INDEX_NONE;
    UPROPERTY(Transient)
    TArray<TObjectPtr<USoundBase>> PainSounds;
    UPROPERTY(Transient)
    TArray<TObjectPtr<USoundBase>> BreakSounds;
};
