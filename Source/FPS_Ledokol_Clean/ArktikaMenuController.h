#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "ArktikaMenuController.generated.h"

class UUserWidget;
class UMainMenuButton;
class UVerticalBox;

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
    TObjectPtr<UUserWidget> MainMenu;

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
    bool bTravelling = false;
    bool bPendingSync = false;
    float PendingLimit = 0.f;

    UMainMenuButton* Row(FName Name) const;
    void RefreshCheckpoint();
    void OpenPanel(FName Source, const FText& Message);
    UMainMenuButton* AddChoice(const FText& Label);
    void RefreshSettings();
    void Travel(bool bResume);
    UFUNCTION() void Back();
    UFUNCTION() void ContinueGame();
    UFUNCTION() void NewGame();
    UFUNCTION() void StartFresh();
    UFUNCTION() void Settings();
    UFUNCTION() void ToggleSync();
    UFUNCTION() void CycleLimit();
    UFUNCTION() void ApplySettings();
    UFUNCTION() void About();
    UFUNCTION() void AskQuit();
    UFUNCTION() void Quit();
};
