#include "ArktikaMenuController.h"
#include "ArktikaCheckpoint.h"
#include "ArktikaMainMenuWidget.h"
#include "ArktikaVolumeSubsystem.h"
#include "MainMenuButton.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Slider.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameUserSettings.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "ArktikaMenu"

using ArktikaCheckpoint::CheckpointMap;

namespace
{
    constexpr TCHAR CubesMap[] = TEXT("/Game/Root/Levels/L_LvL_Na_Kubah");
    constexpr TCHAR MedBayMap[] = TEXT("/Game/Root/Levels/L_MedOtsek_new");
}

void AArktikaMenuController::BeginPlay()
{
    Super::BeginPlay();
    if (!IsLocalController() || MainMenu) return;
    if (!ensureMsgf(MenuClass, TEXT("Set MenuClass on the main menu controller"))) return;
    UUserWidget* RawMenu = CreateWidget<UUserWidget>(this, MenuClass);
    MainMenu = Cast<UArktikaMainMenuWidget>(RawMenu);
    if (!ensureMsgf(MainMenu && MainMenu->HasAllRequiredWidgets(),
        TEXT("MenuClass must derive from UArktikaMainMenuWidget with all BindWidget controls"))) return;
    Options = MainMenu->MenuOptions;
    if (!ensure(Options && Cast<UCanvasPanelSlot>(Options->Slot))) return;

    MainMenu->ContinueButton->OnClicked.AddDynamic(this, &ThisClass::ContinueGame);
    MainMenu->NewGameButton->OnClicked.AddDynamic(this, &ThisClass::NewGame);
    MainMenu->SettingsButton->OnClicked.AddDynamic(this, &ThisClass::Settings);
    MainMenu->AboutButton->OnClicked.AddDynamic(this, &ThisClass::About);
    MainMenu->ExitButton->OnClicked.AddDynamic(this, &ThisClass::AskQuit);
    RefreshCheckpoint();
    MainMenu->AddToViewport();
    SetShowMouseCursor(true);
    FInputModeUIOnly Input;
    Input.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    SetInputMode(Input);
    (MainMenu->ContinueButton->GetIsEnabled() ? MainMenu->ContinueButton : MainMenu->NewGameButton)->FocusButton();
}

void AArktikaMenuController::RefreshCheckpoint()
{
    if (MainMenu && MainMenu->ContinueButton)
    {
        MainMenu->ContinueButton->SetIsEnabled(!CheckpointMap(GetGameInstance()).IsEmpty());
    }
}

void AArktikaMenuController::OpenPanel(UMainMenuButton* SourceButton, const FText& Message)
{
    if (!MainMenu || !SourceButton) return;
    ReturnFocus = SourceButton;
    Options->SetVisibility(ESlateVisibility::Collapsed);
    if (!Panel)
    {
        auto* Canvas = CastChecked<UCanvasPanel>(Options->GetParent());
        Panel = MainMenu->WidgetTree->ConstructWidget<UVerticalBox>();
        Canvas->AddChildToCanvas(Panel)->SetLayout(CastChecked<UCanvasPanelSlot>(Options->Slot)->GetLayout());
    }
    Panel->ClearChildren();
    Panel->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    auto* Header = MainMenu->WidgetTree->ConstructWidget<UBorder>();
    Header->SetBrushColor(FLinearColor::FromSRGBColor(FColor(14, 9, 10, 222)));
    Header->SetPadding(FMargin(23.f, 8.f));
    Header->SetVerticalAlignment(VAlign_Center);
    auto* Text = MainMenu->WidgetTree->ConstructWidget<UTextBlock>();
    Text->SetFont(FSlateFontInfo(ReturnFocus->LabelFont.Get(), 20, NAME_None));
    Text->SetColorAndOpacity(FLinearColor::FromSRGBColor(FColor(226, 189, 170)));
    Text->SetAutoWrapText(true);
    Text->SetText(Message);
    if (SourceButton == MainMenu->SettingsButton)
    {
        VolumeLabel = Text;
        Text->SetMinDesiredWidth(205.f);
        auto* Line = MainMenu->WidgetTree->ConstructWidget<UHorizontalBox>();
        Header->SetContent(Line);
        Line->AddChildToHorizontalBox(Text)->SetVerticalAlignment(VAlign_Center);
        AddVolumeControl();
        auto* Track = Line->AddChildToHorizontalBox(VolumeSlider);
        Track->SetPadding(FMargin(18.f, 0.f, 0.f, 0.f));
        Track->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    }
    else
    {
        Header->SetContent(Text);
    }
    Panel->AddChildToVerticalBox(Header)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
}

UMainMenuButton* AArktikaMenuController::AddChoice(const FText& Label)
{
    auto* Choice = CreateWidget<UMainMenuButton>(this, ReturnFocus->GetClass());
    Choice->SetLabel(Label);
    Choice->OnBack.BindUObject(this, &ThisClass::Back);
    Panel->AddChildToVerticalBox(Choice);
    return Choice;
}

void AArktikaMenuController::Back()
{
    if (!Panel || bTravelling) return;
    PendingMap.Reset();
    Panel->SetVisibility(ESlateVisibility::Collapsed);
    Options->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    SyncButton = LimitButton = nullptr;
    if (VolumeSlider)
    {
        UArktikaVolumeSubsystem::SetVolume(GetWorld(), UArktikaVolumeSubsystem::ReadVolume(), false);
        VolumeSlider = nullptr;
        VolumeLabel = nullptr;
    }
    RefreshCheckpoint();
    (ReturnFocus && ReturnFocus->GetIsEnabled() ? ReturnFocus.Get() : MainMenu->NewGameButton.Get())->FocusButton();
}

void AArktikaMenuController::ContinueGame()
{
    Travel(true);
}

void AArktikaMenuController::NewGame()
{
    if (bTravelling || !MainMenu) return;
    OpenPanel(MainMenu->NewGameButton, LOCTEXT("ChooseLevel", "ВЫБЕРИТЕ УРОВЕНЬ"));
    auto* Cubes = AddChoice(LOCTEXT("LevelCubes", "УРОВЕНЬ 1"));
    auto* MedBay = AddChoice(LOCTEXT("LevelMedBay", "УРОВЕНЬ 2"));
    Cubes->OnClicked.AddDynamic(this, &ThisClass::ChooseCubes);
    MedBay->OnClicked.AddDynamic(this, &ThisClass::ChooseMedBay);
    AddChoice(LOCTEXT("Back", "НАЗАД"))->OnClicked.AddDynamic(this, &ThisClass::Back);
    (PendingMap == MedBayMap ? MedBay : Cubes)->FocusButton();
    PendingMap.Reset();
}

void AArktikaMenuController::ChooseCubes()
{
    SelectLevel(CubesMap);
}

void AArktikaMenuController::ChooseMedBay()
{
    SelectLevel(MedBayMap);
}

void AArktikaMenuController::SelectLevel(const TCHAR* Map)
{
    if (bTravelling) return;
    PendingMap = Map;
    if (!ArktikaCheckpoint::HasCheckpoint(GetGameInstance()))
    {
        StartFresh();
        return;
    }
    OpenPanel(MainMenu->NewGameButton, LOCTEXT("Overwrite", "НАЧАТЬ ЗАНОВО?\nТекущая контрольная точка будет потеряна."));
    auto* Start = AddChoice(LOCTEXT("Start", "НАЧАТЬ ЗАНОВО"));
    Start->OnClicked.AddDynamic(this, &ThisClass::StartFresh);
    Start->OnBack.BindUObject(this, &ThisClass::NewGame);
    auto* Cancel = AddChoice(LOCTEXT("Cancel", "ОТМЕНА"));
    Cancel->OnClicked.AddDynamic(this, &ThisClass::NewGame);
    Cancel->OnBack.BindUObject(this, &ThisClass::NewGame);
    Cancel->FocusButton();
}

void AArktikaMenuController::StartFresh()
{
    Travel(false);
}

void AArktikaMenuController::Travel(bool bResume)
{
    if (bTravelling) return;
    auto* GI = GetGameInstance();
    const FString Map = bResume ? CheckpointMap(GI) : PendingMap;
    using ArktikaCheckpoint::ETravel;
    if (!ArktikaCheckpoint::Prepare(GI, Map, bResume ? ETravel::Restore : ETravel::Restart))
    {
        OpenPanel(bResume ? MainMenu->ContinueButton : MainMenu->NewGameButton, LOCTEXT("Unavailable", "Не удалось открыть уровень."));
        auto* Cancel = AddChoice(LOCTEXT("Back", "НАЗАД"));
        Cancel->OnClicked.AddDynamic(this, &ThisClass::Back);
        Cancel->FocusButton();
        UE_LOG(LogTemp, Error, TEXT("Arktika: cannot travel to '%s'. Check the map and GI_Arktika."), *Map);
        return;
    }
    bTravelling = true;
    SetInputMode(FInputModeGameOnly());
    SetShowMouseCursor(false);
    UGameplayStatics::OpenLevel(this, FName(*Map));
}

void AArktikaMenuController::Settings()
{
    auto* Config = UGameUserSettings::GetGameUserSettings();
    if (!Config) return;
    bPendingSync = Config->IsVSyncEnabled();
    PendingLimit = Config->GetFrameRateLimit();
    OpenPanel(MainMenu->SettingsButton, FText::GetEmpty());
    SyncButton = AddChoice(FText::GetEmpty());
    LimitButton = AddChoice(FText::GetEmpty());
    RefreshSettings();
    SyncButton->OnClicked.AddDynamic(this, &ThisClass::ToggleSync);
    LimitButton->OnClicked.AddDynamic(this, &ThisClass::CycleLimit);
    AddChoice(LOCTEXT("Apply", "ПРИМЕНИТЬ"))->OnClicked.AddDynamic(this, &ThisClass::ApplySettings);
    AddChoice(LOCTEXT("Back", "НАЗАД"))->OnClicked.AddDynamic(this, &ThisClass::Back);
    SyncButton->FocusButton();
}

void AArktikaMenuController::AddVolumeControl()
{
    VolumeSlider = MainMenu->WidgetTree->ConstructWidget<USlider>();
    VolumeSlider->SetStepSize(0.01f);
    VolumeSlider->SetSliderBarColor(FLinearColor::FromSRGBColor(FColor(196, 159, 144)));
    VolumeSlider->SetSliderHandleColor(FLinearColor::FromSRGBColor(FColor(232, 60, 53)));
    auto Style = VolumeSlider->GetWidgetStyle();
    Style.SetBarThickness(4.f);
    VolumeSlider->SetWidgetStyle(Style);
    VolumeSlider->SetValue(UArktikaVolumeSubsystem::ReadVolume());
    VolumeSlider->OnValueChanged.AddDynamic(this, &ThisClass::PreviewVolume);
    PreviewVolume(VolumeSlider->GetValue());
}

void AArktikaMenuController::PreviewVolume(float Value)
{
    if (!VolumeLabel) return;
    VolumeLabel->SetText(FText::Format(LOCTEXT("Volume", "ГРОМКОСТЬ   {0}%"),
        FText::AsNumber(FMath::RoundToInt(Value * 100.f))));
    UArktikaVolumeSubsystem::SetVolume(GetWorld(), Value, false);
}

void AArktikaMenuController::RefreshSettings()
{
    SyncButton->SetLabel(bPendingSync ? LOCTEXT("SyncOn","V-SYNC   ВКЛ") : LOCTEXT("SyncOff","V-SYNC   ВЫКЛ"));
    LimitButton->SetLabel(PendingLimit > 0
        ? FText::Format(LOCTEXT("Limit","ЛИМИТ FPS   {0}"), FText::AsNumber(PendingLimit))
        : LOCTEXT("Unlimited","ЛИМИТ FPS   БЕЗ ОГРАНИЧЕНИЯ"));
}

void AArktikaMenuController::ToggleSync()
{
    bPendingSync = !bPendingSync;
    RefreshSettings();
}

void AArktikaMenuController::CycleLimit()
{
    constexpr float Limits[] = {30, 60, 90, 120, 144, 165, 240};
    float Next = 0;
    for (float Limit : Limits)
    {
        if (Limit > PendingLimit) { Next = Limit; break; }
    }
    PendingLimit = Next;
    RefreshSettings();
}

void AArktikaMenuController::ApplySettings()
{
    if (auto* Config = UGameUserSettings::GetGameUserSettings())
    {
        Config->SetVSyncEnabled(bPendingSync);
        Config->SetFrameRateLimit(PendingLimit);
        Config->ApplyNonResolutionSettings();
        Config->SaveSettings();
        if (VolumeSlider)
        {
            UArktikaVolumeSubsystem::SetVolume(GetWorld(), VolumeSlider->GetValue(), true);
        }
    }
    Back();
}

void AArktikaMenuController::About()
{
    OpenPanel(MainMenu->AboutButton, LOCTEXT("Description",
        "Ледокол застрял во льдах. Экипаж заражён.\n"
        "Вы — судовой врач. Пробейтесь к реактору и выясните, что случилось на борту."));
    auto* Close = AddChoice(LOCTEXT("Back", "НАЗАД"));
    Close->OnClicked.AddDynamic(this, &ThisClass::Back);
    Close->FocusButton();
}

void AArktikaMenuController::AskQuit()
{
    OpenPanel(MainMenu->ExitButton, LOCTEXT("QuitPrompt", "ВЫЙТИ ИЗ ИГРЫ?"));
    AddChoice(LOCTEXT("Quit", "ВЫЙТИ"))->OnClicked.AddDynamic(this, &ThisClass::Quit);
    auto* Cancel = AddChoice(LOCTEXT("Cancel", "ОТМЕНА"));
    Cancel->OnClicked.AddDynamic(this, &ThisClass::Back);
    Cancel->FocusButton();
}

void AArktikaMenuController::Quit()
{
    UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
}

void AArktikaMenuController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (MainMenu)
    {
        MainMenu->RemoveFromParent();
        MainMenu = nullptr;
    }
    Super::EndPlay(EndPlayReason);
}

#undef LOCTEXT_NAMESPACE

