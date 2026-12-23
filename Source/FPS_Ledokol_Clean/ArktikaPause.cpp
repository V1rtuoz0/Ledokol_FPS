#include "ArktikaPause.h"
#include "ArktikaCheckpoint.h"
#include "ArktikaMenuController.h"
#include "MainMenuButton.h"
#include "Blueprint/WidgetTree.h"
#include "Components/BackgroundBlur.h"
#include "Components/Border.h"
#include "Components/InputComponent.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerInput.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "ArktikaPause"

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
}

void UArktikaPauseSubsystem::Deinitialize()
{
    if (IsValid(PauseInput))
    {
        if (auto* PC = Cast<APlayerController>(PauseInput->GetOwner()))
            PC->PopInputComponent(PauseInput);
        PauseInput->DestroyComponent();
        PauseInput = nullptr;
    }
    Super::Deinitialize();
}

void UArktikaPauseSubsystem::OpenPause()
{
    auto* PC = Cast<APlayerController>(PauseInput->GetOwner());
    APawn* Pawn = PC ? PC->GetPawn() : nullptr;
    if (!IsValid(Pawn) || UGameplayStatics::IsGamePaused(this)) return;
    const auto* Dead = FindFProperty<FBoolProperty>(Pawn->GetClass(), TEXT("IsDead"));
    if (Dead && Dead->GetPropertyValue_InContainer(Pawn)) return;
    if (auto* Menu = CreateWidget<UArktikaPauseMenu>(PC))
        Menu->ShowPause();
}

FString UArktikaPauseMenu::CurrentMap() const
{
    const FString Package = GetWorld()->GetOutermost()->GetName();
    return FPackageName::GetLongPackagePath(Package) / UGameplayStatics::GetCurrentLevelName(this, true);
}

bool UArktikaPauseMenu::ShowPause()
{
    auto* PC = GetOwningPlayer();
    auto* RowClass = LoadClass<UMainMenuButton>(nullptr,
        TEXT("/Game/Root/UI-UX/MainMenu/Widgets/WBP_MainMenuButton.WBP_MainMenuButton_C"));
    if (!PC || !RowClass || !WidgetTree || !PC->GetGameInstance()) return false;
    auto* Root = WidgetTree->ConstructWidget<UOverlay>();
    WidgetTree->RootWidget = Root;
    auto Fill = [Root](UWidget* Child)
    {
        auto* Layer = Root->AddChildToOverlay(Child);
        Layer->SetHorizontalAlignment(HAlign_Fill);
        Layer->SetVerticalAlignment(VAlign_Fill);
    };
    auto* Blur = WidgetTree->ConstructWidget<UBackgroundBlur>();
    Blur->SetBlurStrength(4.f);
    Fill(Blur);
    auto* Shade = WidgetTree->ConstructWidget<UBorder>();
    Shade->SetBrushColor(FLinearColor::FromSRGBColor(FColor(6, 6, 9, 118)));
    Fill(Shade);
    auto* List = WidgetTree->ConstructWidget<UVerticalBox>();
    auto* Side = Root->AddChildToOverlay(List);
    Side->SetHorizontalAlignment(HAlign_Left);
    Side->SetVerticalAlignment(VAlign_Center);
    Side->SetPadding(FMargin(52.f, 0.f, 0.f, 0.f));
    auto AddRow = [PC, RowClass, List](const FText& Label)
    {
        auto* Row = CreateWidget<UMainMenuButton>(PC, RowClass);
        Row->SetLabel(Label);
        Row->SetColorAndOpacity(FLinearColor(0.78f, 0.78f, 0.8f, 1.f));
        List->AddChildToVerticalBox(Row)->SetPadding(FMargin(0.f, 7.f));
        return Row;
    };
    FirstRow = AddRow(LOCTEXT("Resume", "ПРОДОЛЖИТЬ"));
    FirstRow->OnClicked.AddDynamic(this, &ThisClass::Resume);
    auto* Last = AddRow(LOCTEXT("Checkpoint", "ПОСЛЕДНИЙ ЧЕКПОИНТ"));
    Last->SetIsEnabled(ArktikaCheckpoint::CheckpointMap(PC->GetGameInstance()) == CurrentMap());
    Last->OnClicked.AddDynamic(this, &ThisClass::RestoreCheckpoint);
    AddRow(LOCTEXT("Restart", "НАЧАТЬ УРОВЕНЬ ЗАНОВО"))->OnClicked.AddDynamic(this, &ThisClass::RestartLevel);
    AddRow(LOCTEXT("Menu", "ВЫЙТИ В ГЛАВНОЕ МЕНЮ"))->OnClicked.AddDynamic(this, &ThisClass::ExitToMenu);

    if (!UGameplayStatics::SetGamePaused(this, true)) return false;
    bOpen = true;
    bPreviousCursor = PC->ShouldShowMouseCursor();
    AddToViewport(100);
    if (PC->PlayerInput) PC->PlayerInput->FlushPressedKeys();
    PC->SetShowMouseCursor(true);
    PC->SetInputMode(FInputModeUIOnly().SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
    FirstRow->FocusButton();
    return true;
}

FReply UArktikaPauseMenu::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Key)
{
    const FKey K = Key.GetKey();
    if (K == EKeys::Escape || K == EKeys::Gamepad_Special_Right || K == EKeys::Gamepad_FaceButton_Right ||
        (K == EKeys::P && GetWorld()->WorldType == EWorldType::PIE))
    {
        if (!Key.IsRepeat()) Resume();
        return FReply::Handled();
    }
    return Super::NativeOnPreviewKeyDown(Geometry, Key);
}

FReply UArktikaPauseMenu::NativeOnMouseButtonDown(const FGeometry&, const FPointerEvent&)
{
    FirstRow->FocusButton();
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

#undef LOCTEXT_NAMESPACE
