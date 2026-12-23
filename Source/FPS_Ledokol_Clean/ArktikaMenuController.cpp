#include "ArktikaMenuController.h"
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

namespace
{
    // GI_Arktika owns the Blueprint-only checkpoint and ST_CheckpointData.
    bool HasCheckpoint(UGameInstance* GI)
    {
        const auto* Flag = FindFProperty<FBoolProperty>(GI->GetClass(), TEXT("HasCheckpoint"));
        return Flag && Flag->GetPropertyValue_InContainer(GI);
    }

    FString CheckpointMap(UGameInstance* GI)
    {
        if (!HasCheckpoint(GI)) return {};
        const auto* Data = FindFProperty<FStructProperty>(GI->GetClass(), TEXT("CheckpointData"));
        if (!Data) return {};
        const void* Value = Data->ContainerPtrToValuePtr<void>(GI);
        for (TFieldIterator<FProperty> It(Data->Struct); It; ++It)
        {
            // Blueprint struct members have a generated numeric and GUID suffix.
            if (It->GetName() != TEXT("LevelName") && !It->GetName().StartsWith(TEXT("LevelName_"))) continue;
            FString Level;
            if (auto* Name = CastField<FNameProperty>(*It)) Level = Name->GetPropertyValue_InContainer(Value).ToString();
            if (auto* Str = CastField<FStrProperty>(*It)) Level = Str->GetPropertyValue_InContainer(Value);
            if (Level.IsEmpty()) return {};
            const FString Map = TEXT("/Game/Root/Levels/") + FPackageName::GetShortName(Level);
            if (!Map.Contains(TEXT("MainMenu")) && FPackageName::DoesPackageExist(Map)) return Map;
        }
        return {};
    }
}

UMainMenuButton* AArktikaMenuController::Row(FName Name) const
{
    return Cast<UMainMenuButton>(MainMenu->GetWidgetFromName(Name));
}

void AArktikaMenuController::BeginPlay()
{
    Super::BeginPlay();
    if (!IsLocalController() || MainMenu) return;
    if (!ensureMsgf(MenuClass, TEXT("Set MenuClass on the main menu controller"))) return;
    MainMenu = CreateWidget<UUserWidget>(this, MenuClass);
    if (!ensure(MainMenu)) return;
    Options = Cast<UVerticalBox>(MainMenu->GetWidgetFromName(TEXT("MenuOptions")));
    if (!ensure(Options && Cast<UCanvasPanelSlot>(Options->Slot) && Row("ContinueButton")
        && Row("NewGameButton") && Row("SettingsButton") && Row("AboutButton") && Row("ExitButton"))) return;

    Row("ContinueButton")->OnClicked.AddDynamic(this, &ThisClass::ContinueGame);
    Row("NewGameButton")->OnClicked.AddDynamic(this, &ThisClass::NewGame);
    Row("SettingsButton")->OnClicked.AddDynamic(this, &ThisClass::Settings);
    Row("AboutButton")->OnClicked.AddDynamic(this, &ThisClass::About);
    Row("ExitButton")->OnClicked.AddDynamic(this, &ThisClass::AskQuit);
    RefreshCheckpoint();
    MainMenu->AddToViewport();
    SetShowMouseCursor(true);
    FInputModeUIOnly Input;
    Input.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    SetInputMode(Input);
    Row(Row("ContinueButton")->GetIsEnabled() ? "ContinueButton" : "NewGameButton")->FocusButton();
}

void AArktikaMenuController::RefreshCheckpoint()
{
    Row("ContinueButton")->SetIsEnabled(!CheckpointMap(GetGameInstance()).IsEmpty());
}

void AArktikaMenuController::OpenPanel(FName Source, const FText& Message)
{
    ReturnFocus = Row(Source);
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
    if (Source == "SettingsButton")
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
    (ReturnFocus->GetIsEnabled() ? ReturnFocus.Get() : Row("NewGameButton"))->FocusButton();
}

void AArktikaMenuController::ContinueGame()
{
    Travel(true);
}

void AArktikaMenuController::NewGame()
{
    if (!HasCheckpoint(GetGameInstance()))
    {
        StartFresh();
        return;
    }
    OpenPanel("NewGameButton", LOCTEXT("Overwrite", "НАЧАТЬ ЗАНОВО?\nТекущая контрольная точка будет потеряна."));
    AddChoice(LOCTEXT("Start", "НАЧАТЬ ЗАНОВО"))->OnClicked.AddDynamic(this, &ThisClass::StartFresh);
    auto* Cancel = AddChoice(LOCTEXT("Cancel", "ОТМЕНА"));
    Cancel->OnClicked.AddDynamic(this, &ThisClass::Back);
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
    const FString Map = bResume ? CheckpointMap(GI) : FString(TEXT("/Game/Root/Levels/L_MedOtsek_new"));
    auto* Restore = FindFProperty<FBoolProperty>(GI->GetClass(), TEXT("LoadFromCheckpoint"));
    auto* Clear = GI->FindFunction(TEXT("ClearCheckpoint"));
    if (Map.IsEmpty() || !FPackageName::DoesPackageExist(Map) || !Restore ||
        (!bResume && (!Clear || Clear->NumParms != 0)))
    {
        OpenPanel(bResume ? "ContinueButton" : "NewGameButton", LOCTEXT("Unavailable", "Не удалось открыть уровень."));
        auto* Cancel = AddChoice(LOCTEXT("Back", "НАЗАД"));
        Cancel->OnClicked.AddDynamic(this, &ThisClass::Back);
        Cancel->FocusButton();
        UE_LOG(LogTemp, Error, TEXT("Arktika: cannot travel to '%s'. Check the map and GI_Arktika."), *Map);
        return;
    }
    bTravelling = true;
    if (!bResume) GI->ProcessEvent(Clear, nullptr);
    Restore->SetPropertyValue_InContainer(GI, bResume);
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
    OpenPanel("SettingsButton", FText::GetEmpty());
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
    OpenPanel("AboutButton", LOCTEXT("Description",
        "Ледокол застрял во льдах. Экипаж заражён.\n"
        "Вы — судовой врач. Пробейтесь к реактору и выясните, что случилось на борту."));
    auto* Close = AddChoice(LOCTEXT("Back", "НАЗАД"));
    Close->OnClicked.AddDynamic(this, &ThisClass::Back);
    Close->FocusButton();
}

void AArktikaMenuController::AskQuit()
{
    OpenPanel("ExitButton", LOCTEXT("QuitPrompt", "ВЫЙТИ ИЗ ИГРЫ?"));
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

