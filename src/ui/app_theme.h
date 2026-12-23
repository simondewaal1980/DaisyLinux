#pragma once

#include "library/settings.h"

#include <QPalette>

namespace daisy {

/// Accessible light palette used when the user explicitly selects the light theme.
QPalette lightAppPalette();

/// Accessible dark palette used for the dark theme and a dark system theme.
QPalette darkAppPalette();

/// True when the desktop reports a dark colour scheme (or, when the platform
/// reports an unknown scheme, when the original palette is dark).
bool systemPrefersDarkTheme();

/// Apply System, Light or Dark application-wide. The original Qt style and
/// palette are captured on first use so System mode can restore them.
void applyAppTheme(AppTheme theme);

/// Restore the original system style and palette (used when the window closes
/// and by tests that create multiple MainWindow instances).
void restoreOriginalAppTheme();

AppTheme currentAppTheme();
bool isDarkAppTheme();

/// Reader theme as it should be rendered with the current app appearance.
/// Default reader colours follow a dark app theme; explicit custom colours and
/// high-contrast colours are always preserved.
ReaderTheme effectiveReaderTheme(const ReaderTheme &theme, bool darkApp);

} // namespace daisy
