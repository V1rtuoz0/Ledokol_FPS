#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Types/SlateEnums.h"
#include "MainMenuButton.generated.h"

class SButton;
class SBorder;
class STextBlock;
class UFont;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMenuButtonClicked);

UCLASS(Abstract, Blueprintable)
class FPS_LEDOKOL_CLEAN_API UMainMenuButton : public UUserWidget
{
    GENERATED_BODY()

public:
    UPROPERTY(BlueprintAssignable, Category="Menu")
    FMenuButtonClicked OnClicked;

    FSimpleDelegate OnBack;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Menu", meta=(ExposeOnSpawn="true"))
    FText Label;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Menu")
    TObjectPtr<UFont> LabelFont;

    UPROPERTY(EditAnywhere, Category="Menu", meta=(ClampMin="1"))
    int32 FontSize = 23;

    /** Align the caption within this button without moving the button itself. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Menu")
    TEnumAsByte<ETextJustify::Type> LabelAlignment = ETextJustify::Left;

    UPROPERTY(EditDefaultsOnly, Category="Menu", meta=(ClampMin="0"))
    float FadeDuration = 0.15f;

    UFUNCTION(BlueprintCallable, Category="Menu")
    void SetLabel(const FText& InLabel);

    UFUNCTION(BlueprintCallable, Category="Menu")
    void FocusButton();

    virtual void SetIsEnabled(bool bEnabled) override;
    virtual void SynchronizeProperties() override;
    virtual void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
    virtual FReply NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Key) override;
    virtual TSharedRef<SWidget> RebuildWidget() override;
    virtual void NativeTick(const FGeometry& Geometry, float DeltaTime) override;

private:
    friend class FMainMenuButtonTest;
    friend class FMainMenuScreenTest;
    FReply HandleClick();
    void HandleHover();
    void ApplyHighlight(float Alpha, bool bPressed);

    TSharedPtr<SButton> Button;
    TSharedPtr<SBorder> Background;
    TSharedPtr<SBorder> Accent;
    TSharedPtr<STextBlock> Caption;
    float Highlight = 0.f;
    bool bWasPressed = false;
};
