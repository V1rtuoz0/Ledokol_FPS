#include "MainMenuButton.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "ArktikaMenuController.h"
#include "ArktikaVolumeSubsystem.h"
#include "Components/Border.h"
#include "Components/Slider.h"
#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameUserSettings.h"
#include "Misc/ScopeExit.h"
#include "UObject/StructOnScope.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/Image.h"
#include "Components/VerticalBox.h"
#include "Engine/Font.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMainMenuButtonTest, "Arktika.UI.MainMenuButton",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMainMenuButtonTest::RunTest(const FString& Parameters)
{
    UWorld* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
    if (!TestNotNull(TEXT("Game viewport"), World)) return false;
    auto* Class = LoadClass<UMainMenuButton>(nullptr,
        TEXT("/Game/Root/UI-UX/MainMenu/Widgets/WBP_MainMenuButton.WBP_MainMenuButton_C"));
    if (!TestNotNull(TEXT("Widget blueprint"), Class)) return false;
    auto* Row = CreateWidget<UMainMenuButton>(World, Class);
    if (!TestNotNull(TEXT("Widget instance"), Row)) return false;
    const TSharedPtr<SWidget> PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
    Row->AddToViewport();
    if (!TestTrue(TEXT("Slate button"), Row->Button.IsValid())) return false;

    TestNotNull(TEXT("Menu font"), Row->LabelFont.Get());
    Row->SetLabel(FText::FromString(TEXT("TEST")));
    TestEqual(TEXT("Label changed"), Row->Caption->GetText().ToString(), FString(TEXT("TEST")));
    FScriptDelegate Remove;
    Remove.BindUFunction(Row, GET_FUNCTION_NAME_CHECKED(UWidget, RemoveFromParent));
    Row->OnClicked.Add(Remove);

    const FGeometry Geometry;
    const FPointerEvent Pointer;
    const TSharedPtr<SButton> Button = Row->Button;
    Button->OnMouseEnter(Geometry, Pointer);
    Row->NativeTick(Geometry, 0.075f);
    TestTrue(TEXT("Half fade"), FMath::IsNearlyEqual(Row->Highlight, 0.5f));
    Button->OnMouseLeave(Pointer);
    Row->NativeTick(Geometry, 0.15f);
    TestEqual(TEXT("Hover cancelled"), Row->Highlight, 0.f);

    Row->SetIsEnabled(false);
    Row->HandleClick();
    TestTrue(TEXT("Disabled blocks click"), Row->IsInViewport());
    Row->SetIsEnabled(true);
    Row->FocusButton();
    Row->NativeTick(Geometry, 0.15f);
    TestEqual(TEXT("Keyboard highlight"), Row->Highlight, 1.f);
    const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
    Button->OnKeyDown(Geometry, Enter);
    TestTrue(TEXT("Pressed"), Button->IsPressed());
    Button->OnKeyUp(Geometry, Enter);
    TestFalse(TEXT("Click dispatched"), Row->IsInViewport());
    Row->RemoveFromParent();
    FSlateApplication::Get().SetKeyboardFocus(PreviousFocus, EFocusCause::Navigation);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMainMenuScreenTest, "Arktika.UI.MainMenuScreen",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMainMenuScreenTest::RunTest(const FString& Parameters)
{
    UWorld* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
    if (!TestNotNull(TEXT("Game viewport"), World)) return false;
    if (!World->GetMapName().EndsWith(TEXT("L_MainMenu_Fixed")))
    {
        AddInfo(TEXT("Run on L_MainMenu_Fixed to test the menu screen."));
        return true;
    }
    auto* Class = LoadClass<UUserWidget>(nullptr,
        TEXT("/Game/Root/UI-UX/MainMenu/Widgets/WBP_MainMenu.WBP_MainMenu_C"));
    if (!TestNotNull(TEXT("Menu blueprint"), Class)) return false;
    TArray<UUserWidget*> Menus;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Menus, Class, true);
    if (!TestEqual(TEXT("One menu in viewport"), Menus.Num(), 1)) return false;
    auto* Logo = Cast<UImage>(Menus[0]->GetWidgetFromName(TEXT("ArktikaLogo")));
    auto* List = Cast<UVerticalBox>(Menus[0]->GetWidgetFromName(TEXT("MenuOptions")));
    TestTrue(TEXT("Logo texture"), Logo && Logo->GetBrush().GetResourceObject());
    if (!TestTrue(TEXT("Five buttons"), List && List->GetChildrenCount() == 5)) return false;
    TArray<UMainMenuButton*> Rows;
    for (int32 Index = 0; Index < 5; ++Index)
    {
        auto* Row = Cast<UMainMenuButton>(List->GetChildAt(Index));
        if (!TestTrue(TEXT("Button created"), Row && Row->Button.IsValid())) return false;
        TestFalse(TEXT("Caption present"), Row->Label.IsEmpty());
        TestEqual(TEXT("Initial availability"), Row->GetIsEnabled(), Index != 0);
        Rows.Add(Row);
    }
    TestTrue(TEXT("New game focused"), Rows[1]->Button->HasKeyboardFocus());
    const FGeometry Geometry;
    const FPointerEvent Pointer;
    Rows[2]->Button->OnMouseEnter(Geometry, Pointer);
    for (auto* Row : Rows)
    {
        Row->NativeTick(Geometry, 0.2f);
        TestEqual(TEXT("Only hovered row highlighted"), Row->Highlight, Row == Rows[2] ? 1.f : 0.f);
    }
    Rows[2]->Button->OnMouseLeave(Pointer);
    Rows[1]->FocusButton();
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMenuActionsTest, "Arktika.UI.MenuActions",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMenuActionsTest::RunTest(const FString& Parameters)
{
    UWorld* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
    if (!World || !World->GetMapName().EndsWith(TEXT("L_MainMenu_Fixed")))
    {
        AddInfo(TEXT("Run on L_MainMenu_Fixed to test menu actions."));
        return true;
    }
    auto* PC = Cast<AArktikaMenuController>(World->GetFirstPlayerController());
    if (!TestNotNull(TEXT("Menu controller"), PC)) return false;
    auto* GI = PC->GetGameInstance();
    auto* Flag = FindFProperty<FBoolProperty>(GI->GetClass(), TEXT("HasCheckpoint"));
    auto* Load = FindFProperty<FBoolProperty>(GI->GetClass(), TEXT("LoadFromCheckpoint"));
    auto* Data = FindFProperty<FStructProperty>(GI->GetClass(), TEXT("CheckpointData"));
    auto* Clear = GI->FindFunction(TEXT("ClearCheckpoint"));
    if (!TestTrue(TEXT("GI checkpoint interface"), Flag && Load && Data && Clear && Clear->NumParms == 0)) return false;
    auto* Config = UGameUserSettings::GetGameUserSettings();
    if (!TestNotNull(TEXT("Settings"), Config)) return false;
    const bool Sync = Config->IsVSyncEnabled();
    const float Limit = Config->GetFrameRateLimit();
    const auto Choice = [PC](int32 Index)
    {
        return CastChecked<UMainMenuButton>(PC->Panel->GetChildAt(Index));
    };
    PC->Row("SettingsButton")->OnClicked.Broadcast();
    if (!TestTrue(TEXT("Settings visible"), PC->Panel && PC->Panel->GetChildrenCount() == 5)) return false;
    if (!TestTrue(TEXT("Volume control"), PC->VolumeSlider && PC->VolumeLabel)) return false;
    const float Volume = UArktikaVolumeSubsystem::ReadVolume();
    TestEqual(TEXT("Initial volume"), PC->VolumeSlider->GetValue(), Volume);
    PC->VolumeSlider->SetValue(0.37f);
    PC->VolumeSlider->OnValueChanged.Broadcast(0.37f);
    TestTrue(TEXT("Volume percentage"), PC->VolumeLabel->GetText().ToString().EndsWith(TEXT("37%")));
    Choice(1)->OnClicked.Broadcast();
    Choice(2)->OnClicked.Broadcast();
    TestTrue(TEXT("Draft changes"), PC->bPendingSync != Sync && PC->PendingLimit != Limit);
    Choice(4)->OnClicked.Broadcast();
    TestEqual(TEXT("Cancel preserves volume"), UArktikaVolumeSubsystem::ReadVolume(), Volume);
    PC->Row("SettingsButton")->OnClicked.Broadcast();
    TestEqual(TEXT("Reopened slider"), PC->VolumeSlider->GetValue(), Volume);
    Choice(4)->OnClicked.Broadcast();
    TestTrue(TEXT("Back discards changes"), Config->IsVSyncEnabled() == Sync && Config->GetFrameRateLimit() == Limit);
    PC->Row("AboutButton")->OnClicked.Broadcast();
    TestEqual(TEXT("About panel"), PC->Panel->GetChildrenCount(), 2);
    auto* Header = CastChecked<UBorder>(PC->Panel->GetChildAt(0));
    const FString Description = CastChecked<UTextBlock>(Header->GetContent())->GetText().ToString();
    TestFalse(TEXT("No duplicate title"), Description.Contains(TEXT("АРКТИКА")));
    TestTrue(TEXT("Doctor starts on new line"), Description.Contains(TEXT("\nВы — судовой врач.")));
    Choice(1)->OnBack.ExecuteIfBound();
    TestFalse(TEXT("Back hides panel"), PC->Panel->IsVisible());
    PC->Row("ExitButton")->OnClicked.Broadcast();
    TestEqual(TEXT("Quit confirmation"), PC->Panel->GetChildrenCount(), 3);
    Choice(2)->OnClicked.Broadcast();
    TestTrue(TEXT("Cancel returns to menu"), PC->Options->IsVisible());

    const bool WasSaved = Flag->GetPropertyValue_InContainer(GI);
    void* Value = Data->ContainerPtrToValuePtr<void>(GI);
    FStructOnScope Original(Data->Struct);
    Data->Struct->CopyScriptStruct(Original.GetStructMemory(), Value);
    ON_SCOPE_EXIT
    {
        Data->Struct->CopyScriptStruct(Value, Original.GetStructMemory());
        Flag->SetPropertyValue_InContainer(GI, WasSaved);
        PC->RefreshCheckpoint();
        PC->Row("NewGameButton")->FocusButton();
    };
    Flag->SetPropertyValue_InContainer(GI, false);
    PC->Row("NewGameButton")->OnClicked.Broadcast();
    if (!TestEqual(TEXT("Level selection without checkpoint"), PC->Panel->GetChildrenCount(), 4)) return false;
    TestFalse(TEXT("Selecting New Game alone does not travel"), PC->bTravelling);
    Choice(3)->OnClicked.Broadcast();
    TestTrue(TEXT("Back from level selection"), PC->Options->IsVisible());
    Flag->SetPropertyValue_InContainer(GI, true);
    for (TFieldIterator<FProperty> It(Data->Struct); It; ++It)
    {
        if (!It->GetName().StartsWith(TEXT("LevelName_"))) continue;

        if (auto* P = CastField<FNameProperty>(*It)) P->SetPropertyValue_InContainer(Value, FName("L_LvL_Na_Kubah"));
        if (auto* P = CastField<FStrProperty>(*It)) P->SetPropertyValue_InContainer(Value, TEXT("L_LvL_Na_Kubah"));
    }
    PC->RefreshCheckpoint();
    TestTrue(TEXT("Continue available for valid checkpoint"), PC->Row("ContinueButton")->GetIsEnabled());
    PC->Row("NewGameButton")->OnClicked.Broadcast();
    if (!TestEqual(TEXT("Choose a level before confirming"), PC->Panel->GetChildrenCount(), 4)) return false;
    Choice(1)->OnClicked.Broadcast();
    TestEqual(TEXT("Version 1"), PC->PendingMap, FString(TEXT("/Game/Root/Levels/L_LvL_Na_Kubah")));
    if (!TestEqual(TEXT("Confirm overwrite"), PC->Panel->GetChildrenCount(), 3)) return false;
    Choice(2)->OnClicked.Broadcast();
    if (!TestEqual(TEXT("Cancel returns to levels"), PC->Panel->GetChildrenCount(), 4)) return false;
    Choice(2)->OnClicked.Broadcast();
    TestEqual(TEXT("Version 2"), PC->PendingMap, FString(TEXT("/Game/Root/Levels/L_MedOtsek_new")));
    Choice(1)->OnBack.ExecuteIfBound();
    TestTrue(TEXT("Back cancels selection"), PC->PendingMap.IsEmpty() && !PC->bTravelling);
    Choice(1)->OnBack.ExecuteIfBound();
    TestTrue(TEXT("Back returns to main menu"), PC->Options->IsVisible());
    TestTrue(TEXT("Cancel preserves checkpoint"), Flag->GetPropertyValue_InContainer(GI));
    return true;
}

#endif
