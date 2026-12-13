// Settings / library window. Created on demand and destroyed when closed, so it costs
// nothing while Walley sits in the tray.
#pragma once

#include "common.h"

namespace walley {

class App;

void ShowSettingsWindow(App& app);
void CloseSettingsWindow();
bool UiPreTranslateMessage(MSG* msg);
void UiRefreshStatus();
void UiSettingsChangedExternally();
void UiLibraryChanged();
void UiMonitorsChanged();

}  // namespace walley
