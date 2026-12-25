#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "ArktikaMenuController.generated.h"

class UUserWidget;
class UArktikaMainMenuWidget;
class UMainMenuButton;
class UVerticalBox;
class USlider;
class UTextBlock;

UCLASS()
class FPS_LEDOKOL_CLEAN_API AArktikaMenuController : public APlayerController
{
    GENERATED_BODY()

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UPROPERTY(EditDefaultsOnly, Category="Menu")
    TSubclassOf<UUserWidget> MenuClass;

    UPROPERTY(Transient, BlueprintReadOnly, Category="Menu")
    TObjectPtr<UArktikaMainMenuWidget> MainMenu;

private:
    friend class FMenuActionsTest;
    UPROPERTY(Transient)
    TObjectPtr<UVerticalBox> Options;
    UPROPERTY(Transient)
    TObjectPtr<UVerticalBox> Panel;
    UPROPERTY(Transient)
    TObjectPtr<UMainMenuButton> ReturnFocus;
    UPROPERTY(Transient)
    TObjectPtr<UMainMenuButton> SyncButton;
    UPROPERTY(Transient)
    TObjectPtr<UMainMenuButton> LimitButton;
    UPROPERTY(Transient)
    TObjectPtr<USlider> VolumeSlider;
    UPROPERTY(Transient)
    TObjectPtr<UTextBlock> VolumeLabel;
    bool bTravelling = false;
    FString PendingMap;
    bool bPendingSync = false;
    float PendingLimit = 0.f;

    void RefreshCheckpoint();
    void OpenPanel(UMainMenuButton* SourceButton, const FText& Message);
    UMainMenuButton* AddChoice(const FText& Label);
    void RefreshSettings();
    void AddVolumeControl();
    UFUNCTION() void PreviewVolume(float Value);
    void Travel(bool bResume);
    UFUNCTION() void Back();
    UFUNCTION() void ContinueGame();
    UFUNCTION() void NewGame();
    UFUNCTION() void ChooseCubes();
    UFUNCTION() void ChooseMedBay();
    void SelectLevel(const TCHAR* Map);
    UFUNCTION() void StartFresh();
    UFUNCTION() void Settings();
    UFUNCTION() void ToggleSync();
    UFUNCTION() void CycleLimit();
    UFUNCTION() void ApplySettings();
    UFUNCTION() void About();
    UFUNCTION() void AskQuit();
    UFUNCTION() void Quit();
};
