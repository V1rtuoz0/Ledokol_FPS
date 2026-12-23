#include "MainMenuButton.h"

#include "Engine/Font.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
    const FLinearColor Ink = FLinearColor::FromSRGBColor(FColor(196, 159, 144));
    const FLinearColor LitInk = FLinearColor::FromSRGBColor(FColor(233, 190, 166));
    const FLinearColor Panel = FLinearColor::FromSRGBColor(FColor(14, 9, 10, 175));
    const FLinearColor LitPanel = FLinearColor::FromSRGBColor(FColor(118, 22, 24, 211));
    const FLinearColor Stripe = FLinearColor::FromSRGBColor(FColor(232, 60, 53));
}

TSharedRef<SWidget> UMainMenuButton::RebuildWidget()
{
    const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
    return SNew(SBox).WidthOverride(440.f).HeightOverride(62.f)
    [
        SNew(SBorder)
        .BorderImage(White)
        .BorderBackgroundColor(Ink.CopyWithNewOpacity(0.15f))
        .Padding(FMargin(1.f, 0.5f))
        [
            SAssignNew(Button, SButton)
            .ButtonStyle(FCoreStyle::Get(), "NoBorder")
            .ContentPadding(0.f)
            .HAlign(HAlign_Fill).VAlign(VAlign_Fill)
            .IsFocusable(true)
            .OnHovered_UObject(this, &UMainMenuButton::HandleHover)
            .OnClicked_UObject(this, &UMainMenuButton::HandleClick)
            [
                SAssignNew(Background, SBorder)
                .BorderImage(White).Padding(0.f)
                [
                    SNew(SOverlay)
                    + SOverlay::Slot().HAlign(HAlign_Left)
                    [
                        SNew(SBox).WidthOverride(6.f)
                        [
                            SAssignNew(Accent, SBorder).BorderImage(White).Padding(0.f)
                        ]
                    ]
                    + SOverlay::Slot().VAlign(VAlign_Center).HAlign(HAlign_Fill)
                    [
                        SAssignNew(Caption, STextBlock)
                        .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    ]
                ]
            ]
        ]
    ];
}

void UMainMenuButton::SynchronizeProperties()
{
    Super::SynchronizeProperties();
    if (Caption)
    {
        Button->SetEnabled(GetIsEnabled());
        Caption->SetText(Label);
        Caption->SetJustification(LabelAlignment.GetValue());
        Caption->SetMargin(FMargin(LabelAlignment == ETextJustify::Left ? 23.f : 12.f, 0.f,
                                   LabelAlignment == ETextJustify::Right ? 23.f : 12.f, 0.f));
        Caption->SetFont(LabelFont ? FSlateFontInfo(LabelFont.Get(), FontSize, NAME_None)
                                   : FCoreStyle::GetDefaultFontStyle("Regular", FontSize));
        ApplyHighlight(Highlight, bWasPressed);
    }
}

void UMainMenuButton::SetLabel(const FText& InLabel)
{
    Label = InLabel;
    if (Caption)
    {
        Caption->SetText(Label);
    }
}

void UMainMenuButton::HandleHover()
{
    // Keep the keyboard target in sync with the pointer as it crosses rows.
    if (Button && GetIsEnabled() && !IsDesignTime() && FSlateApplication::IsInitialized())
    {
        FSlateApplication::Get().SetKeyboardFocus(Button, EFocusCause::Mouse);
    }
}

void UMainMenuButton::FocusButton()
{
    if (Button && GetIsEnabled() && FSlateApplication::IsInitialized())
    {
        auto& Slate = FSlateApplication::Get();
        // Slate keeps the original focus cause when the same widget is requested again.
        if (Button->HasKeyboardFocus() && Button->HasAnyUserFocus() == EFocusCause::Mouse)
        {
            Slate.ClearKeyboardFocus(EFocusCause::Navigation);
        }
        Slate.SetKeyboardFocus(Button, EFocusCause::Navigation);
    }
}

FReply UMainMenuButton::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Key)
{
    if ((Key.GetKey() == EKeys::Escape || Key.GetKey() == EKeys::Gamepad_FaceButton_Right) && OnBack.IsBound())
    {
        if (!Key.IsRepeat()) OnBack.ExecuteIfBound();
        return FReply::Handled();
    }
    return Super::NativeOnPreviewKeyDown(Geometry, Key);
}

FReply UMainMenuButton::HandleClick()
{
    if (GetIsEnabled())
    {
        OnClicked.Broadcast();
    }
    return FReply::Handled();
}

void UMainMenuButton::SetIsEnabled(bool bEnabled)
{
    Super::SetIsEnabled(bEnabled);
    if (Caption)
    {
        Button->SetEnabled(bEnabled);
        ApplyHighlight(0.f, false);
    }
}

void UMainMenuButton::NativeTick(const FGeometry& Geometry, float DeltaTime)
{
    Super::NativeTick(Geometry, DeltaTime);
    if (!Button) return;

    const bool bPressed = GetIsEnabled() && Button->IsPressed();
    const TOptional<EFocusCause> Focus = Button->HasAnyUserFocus();
    const bool bFocused = Focus.IsSet() && Focus.GetValue() != EFocusCause::Mouse;
    const bool bActive = GetIsEnabled() && (bFocused || (Button->IsHovered() && Focus.IsSet()) || bPressed);
    const float Target = bActive ? 1.f : 0.f;
    const float Next = FadeDuration > 0.f
        ? FMath::FInterpConstantTo(Highlight, Target, DeltaTime, 1.f / FadeDuration) : Target;
    if (Next != Highlight || bPressed != bWasPressed)
    {
        ApplyHighlight(Next, bPressed);
    }
}

void UMainMenuButton::ApplyHighlight(float Alpha, bool bPressed)
{
    Highlight = Alpha;
    bWasPressed = bPressed;
    const float T = FMath::SmoothStep(0.f, 1.f, Alpha);
    Background->SetBorderBackgroundColor(bPressed ? FLinearColor::FromSRGBColor(FColor(83, 13, 16, 236))
                                                 : FMath::Lerp(Panel, LitPanel, T));
    Accent->SetBorderBackgroundColor(Stripe.CopyWithNewOpacity(bPressed ? 1.f : T));
    Caption->SetColorAndOpacity(GetIsEnabled() ? FMath::Lerp(Ink, LitInk, T) : Ink.CopyWithNewOpacity(0.55f));
}

void UMainMenuButton::ReleaseSlateResources(bool bReleaseChildren)
{
    Super::ReleaseSlateResources(bReleaseChildren);
    Caption.Reset();
    Accent.Reset();
    Background.Reset();
    Button.Reset();
    Highlight = 0.f;
    bWasPressed = false;
}
