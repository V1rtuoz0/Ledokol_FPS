#include "ArktikaPause.h"
#include "ArktikaCheckpoint.h"
#include "ArktikaMenuController.h"
#include "ArktikaPlayerInterfaces.h"
#include "MainMenuButton.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerInput.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"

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
        if (const auto* Events = Pawn->FindComponentByClass<UArktikaPlayerEventComponent>())
        {
            return Events->IsPlayerDead();
        }
        if (Pawn->Implements<UArktikaPlayerStateProvider>())
        {
            float Health = 0.f, MaxHealth = 0.f, Armor = 0.f, MaxArmor = 0.f;
            bool bDead = false, bFallFinished = false;
            IArktikaPlayerStateProvider::Execute_GetPlayerVitalState(
                Pawn, Health, MaxHealth, Armor, MaxArmor, bDead, bFallFinished);
            return bDead;
        }
        return false;
    }

    bool IsPlayerDeathFallFinished(APawn* Pawn)
    {
        if (!IsValid(Pawn)) return true;
        if (const auto* Events = Pawn->FindComponentByClass<UArktikaPlayerEventComponent>())
        {
            return Events->IsDeathFallFinished();
        }
        if (Pawn->Implements<UArktikaPlayerStateProvider>())
        {
            float Health = 0.f, MaxHealth = 0.f, Armor = 0.f, MaxArmor = 0.f;
            bool bDead = false, bFallFinished = false;
            IArktikaPlayerStateProvider::Execute_GetPlayerVitalState(
                Pawn, Health, MaxHealth, Armor, MaxArmor, bDead, bFallFinished);
            return bFallFinished;
        }
        return true;
    }

    UUserWidget* GetPlayerHUDWidget(APawn* Pawn)
    {
        if (!IsValid(Pawn)) return nullptr;
        if (const auto* Events = Pawn->FindComponentByClass<UArktikaPlayerEventComponent>())
        {
            if (UUserWidget* Registered = Events->GetRegisteredHUDWidget())
            {
                return Registered;
            }
        }
        if (Pawn->Implements<UArktikaPlayerStateProvider>())
        {
            return IArktikaPlayerStateProvider::Execute_GetPlayerHUDWidget(Pawn);
        }
        return nullptr;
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
    bDeathScreenShown = false;
    DeathObservedAt = -1.0;
    PauseInput = NewObject<UInputComponent>(PC);
    PauseInput->RegisterComponent();
    PauseInput->BindKey(EKeys::Escape, IE_Pressed, this, &ThisClass::OpenPause);
    PauseInput->BindKey(EKeys::Gamepad_Special_Right, IE_Pressed, this, &ThisClass::OpenPause);
    // Escape normally stops Play In Editor.
    if (World.WorldType == EWorldType::PIE)
        PauseInput->BindKey(EKeys::P, IE_Pressed, this, &ThisClass::OpenPause);
    PC->PushInputComponent(PauseInput);
    TryBindPlayerEvents(PC->GetPawn());
    // Let the character finish its Blueprint damage/death events before taking over input.
    DeathCheck = FWorldDelegates::OnWorldTickEnd.AddUObject(this, &ThisClass::CheckDeath);
}

void UArktikaPauseSubsystem::Deinitialize()
{
    FWorldDelegates::OnWorldTickEnd.Remove(DeathCheck);
    UnbindPlayerEvents();
    if (IsValid(PauseInput))
    {
        if (auto* PC = Cast<APlayerController>(PauseInput->GetOwner()))
            PC->PopInputComponent(PauseInput);
        PauseInput->DestroyComponent();
        PauseInput = nullptr;
    }
    Super::Deinitialize();
}

void UArktikaPauseSubsystem::UnbindPlayerEvents()
{
    if (UArktikaPlayerEventComponent* Events = BoundEventComponent.Get())
    {
        Events->OnPlayerDied.RemoveDynamic(this, &ThisClass::HandlePlayerDied);
        Events->OnDeathFallFinished.RemoveDynamic(this, &ThisClass::HandleDeathFallFinished);
    }
    BoundEventComponent.Reset();
    ObservedPawn.Reset();
}

void UArktikaPauseSubsystem::TryBindPlayerEvents(APawn* Pawn)
{
    if (ObservedPawn.Get() == Pawn && (Pawn == nullptr || BoundEventComponent.IsValid()))
    {
        return;
    }
    UnbindPlayerEvents();
    ObservedPawn = Pawn;
    if (!IsValid(Pawn))
    {
        return;
    }
    if (UArktikaPlayerEventComponent* Events = Pawn->FindComponentByClass<UArktikaPlayerEventComponent>())
    {
        BoundEventComponent = Events;
        Events->OnPlayerDied.AddUniqueDynamic(this, &ThisClass::HandlePlayerDied);
        Events->OnDeathFallFinished.AddUniqueDynamic(this, &ThisClass::HandleDeathFallFinished);
    }
}

void UArktikaPauseSubsystem::HandlePlayerDied()
{
    if (DeathObservedAt < 0.0)
    {
        DeathObservedAt = FPlatformTime::Seconds();
    }
}

void UArktikaPauseSubsystem::HandleDeathFallFinished()
{
    if (bDeathScreenShown || !IsValid(PauseInput)) return;
    auto* PC = Cast<APlayerController>(PauseInput->GetOwner());
    APawn* Pawn = IsValid(PC) ? static_cast<APawn*>(PC->GetPawn()) : ObservedPawn.Get();
    if (IsValid(PC) && IsValid(Pawn))
    {
        ShowDeathScreen(PC, Pawn);
    }
}

void UArktikaPauseSubsystem::ShowDeathScreen(APlayerController* PC, APawn* Pawn)
{
    if (bDeathScreenShown || !IsValid(PC)) return;
    bDeathScreenShown = true;
    // Death is terminal until map travel, even when the player opens the main menu.
    FWorldDelegates::OnWorldTickEnd.Remove(DeathCheck);
    UnbindPlayerEvents();

    auto* Menu = CreateScreen(PC, true);
    if (!Menu || !Menu->ShowMenu(true))
    {
        UE_LOG(LogTemp, Error, TEXT("Arktika: failed to display the death screen."));
        return;
    }
    if (UUserWidget* HUD = GetPlayerHUDWidget(Pawn))
    {
        HUD->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UArktikaPauseSubsystem::CheckDeath(UWorld* World, ELevelTick, float)
{
    if (bDeathScreenShown || World != GetWorld() || !IsValid(PauseInput) || World->bIsTearingDown) return;
    auto* PC = Cast<APlayerController>(PauseInput->GetOwner());
    APawn* Pawn = IsValid(PC) ? PC->GetPawn() : nullptr;
    TryBindPlayerEvents(Pawn);

    if (!IsPlayerDead(Pawn))
    {
        DeathObservedAt = -1.0;
        return;
    }

    // BP_PlayerCharacter drives the fall. Never strand a player if the timeline is interrupted.
    if (!IsPlayerDeathFallFinished(Pawn))
    {
        const double Now = FPlatformTime::Seconds();
        if (DeathObservedAt < 0.0) DeathObservedAt = Now;
        if (Now - DeathObservedAt < 3.0) return;
        UE_LOG(LogTemp, Warning, TEXT("Arktika: death fall timed out, opening the death screen."));
    }

    ShowDeathScreen(PC, Pawn);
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
    FirstRow = ResumeButton;
    if (!MenuActions || !CheckpointButton || !RestartButton || !MainMenuButton || (bDeath ? !TitleGroup : !ResumeButton))
    {
        UE_LOG(LogTemp, Error, TEXT("Missing BindWidget menu controls in %s"), *GetClass()->GetPathName());
        return false;
    }
    if (!bDeath) ResumeButton->OnClicked.AddDynamic(this, &ThisClass::Resume);
    CheckpointButton->SetIsEnabled(ArktikaCheckpoint::CheckpointMap(PC->GetGameInstance()) == CurrentMap());
    CheckpointButton->OnClicked.AddDynamic(this, &ThisClass::RestoreCheckpoint);
    RestartButton->OnClicked.AddDynamic(this, &ThisClass::RestartLevel);
    MainMenuButton->OnClicked.AddDynamic(this, &ThisClass::ExitToMenu);
    if (!UGameplayStatics::IsGamePaused(this) && !UGameplayStatics::SetGamePaused(this, true) && !bDeath) return false;
    if (bDeath)
    {
        FirstRow = CheckpointButton->GetIsEnabled() ? CheckpointButton : RestartButton;
        SetRenderOpacity(0.f);
        TitleGroup->SetRenderOpacity(0.f);
        MenuActions->SetRenderOpacity(0.f);
        ActionsOrigin = MenuActions->GetRenderTransform().Translation;
        MenuActions->SetIsEnabled(false);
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
    TitleGroup->SetRenderOpacity(FMath::SmoothStep(0.18f, 0.76f, IntroTime));
    const float Fade = FMath::SmoothStep(0.62f, 1.15f, IntroTime);
    MenuActions->SetRenderOpacity(Fade);
    MenuActions->SetRenderTranslation(ActionsOrigin + FVector2D(0.f, 12.f * (1.f - Fade)));
    if (IntroTime >= 1.15f)
    {
        MenuActions->SetIsEnabled(true);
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
    if (MenuActions && MenuActions->GetIsEnabled() && FirstRow) FirstRow->FocusButton();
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
