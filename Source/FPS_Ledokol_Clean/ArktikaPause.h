#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Subsystems/WorldSubsystem.h"
#include "ArktikaPause.generated.h"

class APawn;
class APlayerController;
class UArktikaPlayerEventComponent;
class UMainMenuButton;

UCLASS()
class UArktikaPauseSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;

private:
    void OpenPause();
    void CheckDeath(UWorld* World, ELevelTick TickType, float DeltaTime);
    void TryBindPlayerEvents(APawn* Pawn);
    void UnbindPlayerEvents();
    void ShowDeathScreen(APlayerController* PC, APawn* Pawn);
    UFUNCTION() void HandlePlayerDied();
    UFUNCTION() void HandleDeathFallFinished();

    FDelegateHandle DeathCheck;
    double DeathObservedAt = -1.0;
    bool bDeathScreenShown = false;
    TWeakObjectPtr<APawn> ObservedPawn;
    TWeakObjectPtr<UArktikaPlayerEventComponent> BoundEventComponent;
    UPROPERTY(Transient)
    TObjectPtr<UInputComponent> PauseInput;
};

UCLASS()
class UArktikaPauseMenu : public UUserWidget
{
    GENERATED_BODY()
public:
    bool ShowMenu(bool bAfterDeath);

protected:
    virtual void NativeTick(const FGeometry& Geometry, float DeltaTime) override;
    virtual FReply NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Key) override;
    virtual FReply NativeOnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Mouse) override;

    UPROPERTY(BlueprintReadOnly, Category="Pause|Widgets", meta=(BindWidget))
    TObjectPtr<UWidget> MenuActions;

    UPROPERTY(BlueprintReadOnly, Category="Pause|Widgets", meta=(BindWidget))
    TObjectPtr<UMainMenuButton> CheckpointButton;

    UPROPERTY(BlueprintReadOnly, Category="Pause|Widgets", meta=(BindWidget))
    TObjectPtr<UMainMenuButton> RestartButton;

    UPROPERTY(BlueprintReadOnly, Category="Pause|Widgets", meta=(BindWidget))
    TObjectPtr<UMainMenuButton> MainMenuButton;

    UPROPERTY(BlueprintReadOnly, Category="Pause|Widgets", meta=(BindWidgetOptional))
    TObjectPtr<UWidget> TitleGroup;

    UPROPERTY(BlueprintReadOnly, Category="Pause|Widgets", meta=(BindWidgetOptional))
    TObjectPtr<UMainMenuButton> ResumeButton;

private:
    UFUNCTION() void Resume();
    UFUNCTION() void RestoreCheckpoint();
    UFUNCTION() void RestartLevel();
    UFUNCTION() void ExitToMenu();
    FString CurrentMap() const;
    bool bOpen = false;
    bool bDeath = false;
    FVector2D ActionsOrigin = FVector2D::ZeroVector;
    float IntroTime = 0.f;
    bool bPreviousCursor = false;
    UPROPERTY(Transient)
    TObjectPtr<UMainMenuButton> FirstRow;
};
