#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Components/ActorComponent.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "WeaponFeedback.generated.h"

class UNiagaraSystem;
class USoundBase;
class UMaterialInterface;
class UStaticMeshComponent;
class UPointLightComponent;

UENUM(BlueprintType)
enum class EWeaponCue : uint8 { Fire, FireAI, Empty, Release, Draw, Holster, Reload, ReloadEmpty, ReloadOpen, ReloadChamber, ReloadInsert, ReloadClose };

UCLASS(BlueprintType)
class FPS_LEDOKOL_CLEAN_API UWeaponFeedbackProfile : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<UDataAsset> Config;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TArray<TObjectPtr<USoundBase>> Fire;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TArray<TObjectPtr<USoundBase>> FireAI;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<USoundBase> Empty;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<USoundBase> Draw;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<USoundBase> Holster;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<USoundBase> Reload;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<USoundBase> ReloadEmpty;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<UStaticMesh> Quad;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<UMaterialInterface> Flash;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<UMaterialInterface> Smoke;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<UMaterialInterface> Shell;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<UMaterialInterface> Sparks;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TObjectPtr<UMaterialInterface> Tracer;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TArray<TObjectPtr<UMaterialInterface>> Metal;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TArray<TObjectPtr<UMaterialInterface>> ThinMetal;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TArray<TObjectPtr<UMaterialInterface>> Wood;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TArray<TObjectPtr<UMaterialInterface>> Concrete;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TArray<TObjectPtr<UMaterialInterface>> Glass;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TArray<TObjectPtr<UMaterialInterface>> Brick;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TArray<TObjectPtr<UMaterialInterface>> Ground;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback") TArray<TObjectPtr<UMaterialInterface>> Asphalt;
    // The catalog maps configuration assets (including legacy variants) to profiles.
    UPROPERTY(EditAnywhere, Category="Feedback") TMap<TObjectPtr<UDataAsset>,TObjectPtr<UWeaponFeedbackProfile>> Profiles;
    UPROPERTY(EditAnywhere, Category="Feedback") TObjectPtr<USoundBase> ReloadOpen;
    UPROPERTY(EditAnywhere, Category="Feedback") TObjectPtr<USoundBase> ReloadClose;
    UPROPERTY(EditAnywhere, Category="Feedback") TObjectPtr<USoundBase> ReloadChamber;
    UPROPERTY(EditAnywhere, Category="Feedback") TArray<TObjectPtr<USoundBase>> ReloadInsert;
    UPROPERTY(EditAnywhere, Category="Feedback") TObjectPtr<UNiagaraSystem> FlashFX;
    UPROPERTY(EditAnywhere, Category="Feedback") TObjectPtr<UNiagaraSystem> SmokeFX;
    UPROPERTY(EditAnywhere, Category="Feedback") TObjectPtr<UNiagaraSystem> SparksFX;
    UPROPERTY(EditAnywhere, Category="Feedback") TObjectPtr<UNiagaraSystem> DustFX;
    UPROPERTY(EditAnywhere, Category="Feedback") float FlashSize = 17;
    UPROPERTY(EditAnywhere, Category="Feedback") float ShellSize = 3;
    UPROPERTY(EditAnywhere, Category="Feedback") float ShellFPS = 42;
    UPROPERTY(EditAnywhere, Category="Feedback") float LightSeconds = .055f;
    UPROPERTY(EditAnywhere, Category="Feedback") int32 TracerEvery = 1;
    UPROPERTY(EditAnywhere, Category="Feedback") int32 MaxImpactsPerShot = 1;
    UPROPERTY(EditAnywhere, Category="Feedback") FName Muzzle = "flash";
    UPROPERTY(EditAnywhere, Category="Feedback") FName Ejection = "shell";
    UPROPERTY(EditAnywhere, Category="Feedback") float DecalWidth = 9.25f;
    UPROPERTY(EditAnywhere, Category="Feedback") float LightLumens = 700;
    UPROPERTY(EditAnywhere, Category="Feedback") float LightRadius = 200;
};

UCLASS()
class FPS_LEDOKOL_CLEAN_API UWeaponFeedbackLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category="Weapon|Feedback", meta=(DefaultToSelf="Weapon"))
    static void WeaponCue(AActor* Weapon, UDataAsset* Config, UWeaponFeedbackProfile* Profile, EWeaponCue Cue);
    UFUNCTION(BlueprintCallable, Category="Weapon|Feedback", meta=(DefaultToSelf="Weapon"))
    static void WeaponImpact(AActor* Weapon, UDataAsset* Config, UWeaponFeedbackProfile* Profile, const FHitResult& Hit);
    UFUNCTION(BlueprintCallable, Category="Weapon|Feedback")
    static void ColorTracer(AActor* Tracer, UDataAsset* Config, UWeaponFeedbackProfile* Profile);
};

UCLASS()
class UWeaponFeedbackComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UWeaponFeedbackComponent();
    void Play(UWeaponFeedbackProfile* Profile, EWeaponCue Cue);
    void Burst(UWeaponFeedbackProfile* Profile, const FVector& Position, const FVector& Normal, bool bMetal);
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    struct FSprite
    {
        TWeakObjectPtr<UStaticMeshComponent> Mesh;
        TWeakObjectPtr<UMaterialInstanceDynamic> Material;
        FVector Velocity;
        float Age, Life, Size, Growth, Gravity;
        int Columns, Rows;
        bool bShell;
        float SpinDegrees = 0.f;
        bool bBlood = false;
    };
    void Sprite(UStaticMesh* Quad, UMaterialInterface* Material, FVector Position, FVector Velocity,
        float Life, float Size, float Growth, int Columns, int Rows, float Gravity=0, bool bShell=false);
    TArray<FSprite> Sprites;
    TWeakObjectPtr<UAudioComponent> Action;
    TWeakObjectPtr<UPointLightComponent> Light;
    float LightTime = 0;
    float LightDuration = 0;
    float LightPeakLumens = 0;
    uint64 LightStartFrame = 0;
    bool bFadeLight = true;
    int32 LastShot = INDEX_NONE;
    int32 ShotCount = 0;
    int32 ImpactCount = 0;
    float ShellFPS = 42;
    friend class UWeaponFeedbackLibrary;
    friend class UArktikaDamageFeedback;
    friend class FBotImpactTest;
    uint64 BloodFrame = MAX_uint64;
    bool bClicked = false;
};
