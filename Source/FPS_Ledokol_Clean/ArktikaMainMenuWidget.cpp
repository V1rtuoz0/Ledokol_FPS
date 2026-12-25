#include "ArktikaMainMenuWidget.h"
#include "MainMenuButton.h"
#include "Components/Image.h"
#include "Components/VerticalBox.h"

bool UArktikaMainMenuWidget::HasAllRequiredWidgets() const
{
	return ArktikaLogo != nullptr
		&& MenuOptions != nullptr
		&& ContinueButton != nullptr
		&& NewGameButton != nullptr
		&& SettingsButton != nullptr
		&& AboutButton != nullptr
		&& ExitButton != nullptr;
}
