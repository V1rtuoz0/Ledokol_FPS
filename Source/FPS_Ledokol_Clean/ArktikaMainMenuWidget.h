#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "ArktikaMainMenuWidget.generated.h"

class UImage;
class UMainMenuButton;
class UVerticalBox;

/**
 * Typed C++ base class for WBP_MainMenu.
 * Replaces fragile GetWidgetFromName() lookups with compile-time BindWidget bindings.
 */
UCLASS(Abstract, Blueprintable)
class FPS_LEDOKOL_CLEAN_API UArktikaMainMenuWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadOnly, Category = "Menu|Widgets", meta = (BindWidget))
	TObjectPtr<UImage> ArktikaLogo;

	UPROPERTY(BlueprintReadOnly, Category = "Menu|Widgets", meta = (BindWidget))
	TObjectPtr<UVerticalBox> MenuOptions;

	UPROPERTY(BlueprintReadOnly, Category = "Menu|Widgets", meta = (BindWidget))
	TObjectPtr<UMainMenuButton> ContinueButton;

	UPROPERTY(BlueprintReadOnly, Category = "Menu|Widgets", meta = (BindWidget))
	TObjectPtr<UMainMenuButton> NewGameButton;

	UPROPERTY(BlueprintReadOnly, Category = "Menu|Widgets", meta = (BindWidget))
	TObjectPtr<UMainMenuButton> SettingsButton;

	UPROPERTY(BlueprintReadOnly, Category = "Menu|Widgets", meta = (BindWidget))
	TObjectPtr<UMainMenuButton> AboutButton;

	UPROPERTY(BlueprintReadOnly, Category = "Menu|Widgets", meta = (BindWidget))
	TObjectPtr<UMainMenuButton> ExitButton;

	/** Returns true when every required BindWidget slot is bound and valid. */
	bool HasAllRequiredWidgets() const;
};
