#include "ArktikaPause.h"
#include "ArktikaCheckpoint.h"
#include "ArktikaMenuController.h"
#include "MainMenuButton.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerInput.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "UObject/UnrealType.h"

namespace
{
    UArktikaPauseMenu* CreateScreen(APlayerController* PC, bool bDeath)
    {
        const TCHAR* Path = bDeath
            ? TEXT("/Game/Root/UI-UX/GameMenu/WBP_DeathScreen.WBP_DeathScreen_C")
            : TEXT("/Game/Root/UI-UX/GameMenu/WBP_PauseMenu.WBP_PauseMenu_C");
        auto* ScreenClass = LoadClass<UArktikaPauseMenu>(nullptr, Path);
        return ScreenClass ? CreateWidget<UArktikaPauseMenu>(PC, ScreenClass) : nullptr;
    }
    bool IsPlayerDead(APawn* Pawn)
    {
        if (!IsValid(Pawn)) return false;
        const auto* Dead = FindFProperty<FBoolProperty>(Pawn->GetClass(), TEXT("IsDead"));
        return Dead && Dead->GetPropertyValue_InContainer(Pawn);
    }
}

bool UArktikaPauseSubsystem::DoesSupportWorldType(EWorldType::Type Type) const
{
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}

void UArktikaPauseSubsystem::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    auto* PC = World.GetFirstPlayerController();
    if (!PC || !PC->IsLocalController() || PC->IsA<AArktikaMenuController>()) return;
    PauseInput = NewObject<UInputComponent>(PC);
    PauseInput->RegisterComponent();
    PauseInput->BindKey(EKeys::Escape, IE_Pressed, this, &ThisClass::OpenPause);
    PauseInput->BindKey(EKeys::Gamepad_Special_Right, IE_Pressed, this, &ThisClass::OpenPause);
    // Escape normally stops Play In Editor.
    if (World.WorldType == EWorldType::PIE)
        PauseInput->BindKey(EKeys::P, IE_Pressed, this, &ThisClass::OpenPause);
    PC->PushInputComponent(PauseInput);
    // Let the character finish its Blueprint damage/death events before taking over input.
    DeathCheck = FWorldDelegates::OnWorldTickEnd.AddUObject(this, &ThisClass::CheckDeath);
}

void UArktikaPauseSubsystem::Deinitialize()
{
    FWorldDelegates::OnWorldTickEnd.Remove(DeathCheck);
    if (IsValid(PauseInput))
    {
        if (auto* PC = Cast<APlayerController>(PauseInput->GetOwner()))
            PC->PopInputComponent(PauseInput);
        PauseInput->DestroyComponent();
        PauseInput = nullptr;
    }
    Super::Deinitialize();
}

void UArktikaPauseSubsystem::CheckDeath(UWorld* World, ELevelTick, float)
{
    if (World != GetWorld() || !IsValid(PauseInput) || World->bIsTearingDown) return;
    auto* PC = Cast<APlayerController>(PauseInput->GetOwner());
    APawn* Pawn = IsValid(PC) ? PC->GetPawn() : nullptr;
    if (!IsPlayerDead(Pawn))
    {
        DeathObservedAt = -1.0;
        return;
    }

    // BP_PlayerCharacter drives the fall. Never strand a player if the timeline is interrupted.
    const auto* Finished = FindFProperty<FBoolProperty>(Pawn->GetClass(), TEXT("DeathFallFinished"));
    if (Finished && !Finished->GetPropertyValue_InContainer(Pawn))
    {
        const double Now = FPlatformTime::Seconds();
        if (DeathObservedAt < 0.0) DeathObservedAt = Now;
        if (Now - DeathObservedAt < 3.0) return;
        UE_LOG(LogTemp, Warning, TEXT("Arktika: death fall timed out, opening the death screen."));
    }

    // Death is terminal until map travel, even when the player opens the main menu.
    FWorldDelegates::OnWorldTickEnd.Remove(DeathCheck);
    auto* Menu = CreateScreen(PC, true);
    if (!Menu || !Menu->ShowMenu(true))
    {
        UE_LOG(LogTemp, Error, TEXT("Arktika: failed to display the death screen."));
        return;
    }
    if (auto* HUDRef = FindFProperty<FObjectPropertyBase>(Pawn->GetClass(), TEXT("HUDRef")))
    {
        auto* HUD = Cast<UUserWidget>(HUDRef->GetObjectPropertyValue_InContainer(Pawn));
        if (IsValid(HUD)) HUD->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UArktikaPauseSubsystem::OpenPause()
{
    auto* PC = Cast<APlayerController>(PauseInput->GetOwner());
    APawn* Pawn = PC ? PC->GetPawn() : nullptr;
    if (!IsValid(Pawn) || UGameplayStatics::IsGamePaused(this)) return;
    if (IsPlayerDead(Pawn)) return;
    if (auto* Menu = CreateScreen(PC, false))
        Menu->ShowMenu(false);
}

FString UArktikaPauseMenu::CurrentMap() const
{
    const FString Package = GetWorld()->GetOutermost()->GetName();
    return FPackageName::GetLongPackagePath(Package) / UGameplayStatics::GetCurrentLevelName(this, true);
}

bool UArktikaPauseMenu::ShowMenu(bool bAfterDeath)
{
    bDeath = bAfterDeath;
    auto* PC = GetOwningPlayer();
    if (!PC || !PC->GetGameInstance()) return false;
    auto Row = [this](FName Name) { return Cast<UMainMenuButton>(GetWidgetFromName(Name)); };
    Actions = GetWidgetFromName(TEXT("MenuActions"));
    DeathTitle = GetWidgetFromName(TEXT("TitleGroup"));
    FirstRow = Row(TEXT("ResumeButton"));
    auto* Last = Row(TEXT("CheckpointButton"));
    auto* Restart = Row(TEXT("RestartButton"));
    auto* Exit = Row(TEXT("MainMenuButton"));
    if (!Actions || !Last || !Restart || !Exit || (bDeath ? !DeathTitle : !FirstRow))
    {
        UE_LOG(LogTemp, Error, TEXT("Missing menu controls in %s"), *GetClass()->GetPathName());
        return false;
    }
    if (!bDeath) FirstRow->OnClicked.AddDynamic(this, &ThisClass::Resume);
    Last->SetIsEnabled(ArktikaCheckpoint::CheckpointMap(PC->GetGameInstance()) == CurrentMap());
    Last->OnClicked.AddDynamic(this, &ThisClass::RestoreCheckpoint);
    Restart->OnClicked.AddDynamic(this, &ThisClass::RestartLevel);
    Exit->OnClicked.AddDynamic(this, &ThisClass::ExitToMenu);
    if (!UGameplayStatics::IsGamePaused(this) && !UGameplayStatics::SetGamePaused(this, true) && !bDeath) return false;
    if (bDeath)
    {
        FirstRow = Last->GetIsEnabled() ? Last : Restart;
        SetRenderOpacity(0.f);
        DeathTitle->SetRenderOpacity(0.f);
        Actions->SetRenderOpacity(0.f);
        ActionsOrigin = Actions->GetRenderTransform().Translation;
        Actions->SetIsEnabled(false);
    }
    bOpen = true;
    bPreviousCursor = PC->ShouldShowMouseCursor();
    AddToViewport(100);
    if (PC->PlayerInput) PC->PlayerInput->FlushPressedKeys();
    PC->SetShowMouseCursor(true);
    PC->SetInputMode(FInputModeUIOnly().SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
    if (!bDeath) FirstRow->FocusButton();
    return true;
}

void UArktikaPauseMenu::NativeTick(const FGeometry& Geometry, float DeltaTime)
{
    Super::NativeTick(Geometry, DeltaTime);
    if (!bDeath || !bOpen || IntroTime >= 1.15f) return;
    // Slate time keeps the reveal independent of slow motion and world pause.
    IntroTime += DeltaTime;
    SetRenderOpacity(FMath::SmoothStep(0.f, 0.5f, IntroTime));
    DeathTitle->SetRenderOpacity(FMath::SmoothStep(0.18f, 0.76f, IntroTime));
    const float Fade = FMath::SmoothStep(0.62f, 1.15f, IntroTime);
    Actions->SetRenderOpacity(Fade);
    Actions->SetRenderTranslation(ActionsOrigin + FVector2D(0.f, 12.f * (1.f - Fade)));
    if (IntroTime >= 1.15f)
    {
        Actions->SetIsEnabled(true);
        FirstRow->FocusButton();
    }
}

FReply UArktikaPauseMenu::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Key)
{
    const FKey K = Key.GetKey();
    if (K == EKeys::Escape || K == EKeys::Gamepad_Special_Right || K == EKeys::Gamepad_FaceButton_Right ||
        (K == EKeys::P && GetWorld()->WorldType == EWorldType::PIE))
    {
        if (!bDeath && !Key.IsRepeat()) Resume();
        return FReply::Handled();
    }
    return Super::NativeOnPreviewKeyDown(Geometry, Key);
}

FReply UArktikaPauseMenu::NativeOnMouseButtonDown(const FGeometry&, const FPointerEvent&)
{
    if (Actions->GetIsEnabled()) FirstRow->FocusButton();
    return FReply::Handled();
}

void UArktikaPauseMenu::Resume()
{
    if (!bOpen) return;
    bOpen = false;
    auto* PC = GetOwningPlayer();
    RemoveFromParent();
    PC->SetShowMouseCursor(bPreviousCursor);
    PC->SetInputMode(FInputModeGameOnly());
    UGameplayStatics::SetGamePaused(PC, false);
}

void UArktikaPauseMenu::RestoreCheckpoint()
{
    const FString Map = CurrentMap();
    auto* GI = GetOwningPlayer()->GetGameInstance();
    if (bOpen && Map == ArktikaCheckpoint::CheckpointMap(GI) &&
        ArktikaCheckpoint::Prepare(GI, Map, ArktikaCheckpoint::ETravel::Restore))
    {
        Resume();
        UGameplayStatics::OpenLevel(this, FName(*Map));
    }
}

void UArktikaPauseMenu::RestartLevel()
{
    const FString Map = CurrentMap();
    if (bOpen && ArktikaCheckpoint::Prepare(GetOwningPlayer()->GetGameInstance(), Map, ArktikaCheckpoint::ETravel::Restart))
    {
        Resume();
        UGameplayStatics::OpenLevel(this, FName(*Map));
    }
}

void UArktikaPauseMenu::ExitToMenu()
{
    const FString Map = TEXT("/Game/Root/Levels/L_MainMenu_Fixed");
    if (bOpen && ArktikaCheckpoint::Prepare(GetOwningPlayer()->GetGameInstance(), Map, ArktikaCheckpoint::ETravel::Keep))
    {
        Resume();
        UGameplayStatics::OpenLevel(this, FName(*Map));
    }
}
