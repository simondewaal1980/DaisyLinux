#include "ui/app_theme.h"

#include <QApplication>
#include <QGuiApplication>
#include <QStyle>
#include <QStyleHints>

namespace daisy {

namespace {

bool g_originalCaptured = false;
QPalette g_originalPalette;
QString g_originalStyleName;
AppTheme g_currentTheme = AppTheme::System;
bool g_darkActive = false;

void captureOriginal()
{
    if (g_originalCaptured || !qApp)
        return;
    g_originalCaptured = true;
    g_originalPalette = QApplication::palette();
    g_originalStyleName = QApplication::style() ? QApplication::style()->name() : QString();
}

bool paletteIsDark(const QPalette &palette)
{
    return palette.color(QPalette::Window).lightness() < 128;
}

void restoreStyleAndPalette()
{
    if (!qApp || !g_originalCaptured)
        return;
    if (!g_originalStyleName.isEmpty() &&
        (!QApplication::style() ||
         QApplication::style()->name().compare(g_originalStyleName, Qt::CaseInsensitive) != 0)) {
        QApplication::setStyle(g_originalStyleName);
    }
    QApplication::setPalette(g_originalPalette);
}

void applyFusionPalette(const QPalette &palette)
{
    // Fusion consistently follows QPalette on every desktop, unlike native
    // platform styles that may ignore palette colours for some controls.
    if (!QApplication::style() ||
        QApplication::style()->name().compare(QStringLiteral("Fusion"), Qt::CaseInsensitive) != 0) {
        QApplication::setStyle(QStringLiteral("Fusion"));
    }
    QApplication::setPalette(palette);
}

QPalette makePalette(bool dark)
{
    QPalette p;
    if (dark) {
        p.setColor(QPalette::Window, QColor(QStringLiteral("#1e1f22")));
        p.setColor(QPalette::WindowText, QColor(QStringLiteral("#f2f3f5")));
        p.setColor(QPalette::Base, QColor(QStringLiteral("#16171a")));
        p.setColor(QPalette::AlternateBase, QColor(QStringLiteral("#23252a")));
        p.setColor(QPalette::ToolTipBase, QColor(QStringLiteral("#2b2d31")));
        p.setColor(QPalette::ToolTipText, QColor(QStringLiteral("#f2f3f5")));
        p.setColor(QPalette::Text, QColor(QStringLiteral("#f2f3f5")));
        p.setColor(QPalette::Button, QColor(QStringLiteral("#2b2d31")));
        p.setColor(QPalette::ButtonText, QColor(QStringLiteral("#f2f3f5")));
        p.setColor(QPalette::BrightText, QColor(QStringLiteral("#ffffff")));
        p.setColor(QPalette::Link, QColor(QStringLiteral("#8ab4f8")));
        p.setColor(QPalette::LinkVisited, QColor(QStringLiteral("#c58af9")));
        p.setColor(QPalette::Highlight, QColor(QStringLiteral("#2b6cb0")));
        p.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#ffffff")));
        p.setColor(QPalette::PlaceholderText, QColor(QStringLiteral("#a8adb5")));
        p.setColor(QPalette::Light, QColor(QStringLiteral("#3c4047")));
        p.setColor(QPalette::Midlight, QColor(QStringLiteral("#33363c")));
        p.setColor(QPalette::Mid, QColor(QStringLiteral("#2c2f34")));
        p.setColor(QPalette::Dark, QColor(QStringLiteral("#141518")));
        p.setColor(QPalette::Shadow, QColor(QStringLiteral("#0b0c0e")));

        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(QStringLiteral("#9aa0a6")));
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(QStringLiteral("#9aa0a6")));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(QStringLiteral("#9aa0a6")));
        p.setColor(QPalette::Disabled, QPalette::Base, QColor(QStringLiteral("#1b1c1f")));
        p.setColor(QPalette::Disabled, QPalette::Button, QColor(QStringLiteral("#25272b")));
        p.setColor(QPalette::Disabled, QPalette::Highlight, QColor(QStringLiteral("#4a4d53")));
        p.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(QStringLiteral("#d5d7da")));
        p.setColor(QPalette::Disabled, QPalette::Link, QColor(QStringLiteral("#7f8b99")));
        p.setColor(QPalette::Disabled, QPalette::LinkVisited, QColor(QStringLiteral("#8d84a0")));
        p.setColor(QPalette::Disabled, QPalette::PlaceholderText, QColor(QStringLiteral("#8f949c")));
    } else {
        p.setColor(QPalette::Window, QColor(QStringLiteral("#f0f0f0")));
        p.setColor(QPalette::WindowText, QColor(QStringLiteral("#111111")));
        p.setColor(QPalette::Base, QColor(QStringLiteral("#ffffff")));
        p.setColor(QPalette::AlternateBase, QColor(QStringLiteral("#f7f7f7")));
        p.setColor(QPalette::ToolTipBase, QColor(QStringLiteral("#ffffdc")));
        p.setColor(QPalette::ToolTipText, QColor(QStringLiteral("#111111")));
        p.setColor(QPalette::Text, QColor(QStringLiteral("#111111")));
        p.setColor(QPalette::Button, QColor(QStringLiteral("#e9e9e9")));
        p.setColor(QPalette::ButtonText, QColor(QStringLiteral("#111111")));
        p.setColor(QPalette::BrightText, QColor(QStringLiteral("#ffffff")));
        p.setColor(QPalette::Link, QColor(QStringLiteral("#1f4e79")));
        p.setColor(QPalette::LinkVisited, QColor(QStringLiteral("#5b3a8c")));
        p.setColor(QPalette::Highlight, QColor(QStringLiteral("#1a5fb4")));
        p.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#ffffff")));
        p.setColor(QPalette::PlaceholderText, QColor(QStringLiteral("#5f6368")));
        p.setColor(QPalette::Light, QColor(QStringLiteral("#ffffff")));
        p.setColor(QPalette::Midlight, QColor(QStringLiteral("#f7f7f7")));
        p.setColor(QPalette::Mid, QColor(QStringLiteral("#c8c8c8")));
        p.setColor(QPalette::Dark, QColor(QStringLiteral("#9a9a9a")));
        p.setColor(QPalette::Shadow, QColor(QStringLiteral("#6e6e6e")));

        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(QStringLiteral("#6b6b6b")));
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(QStringLiteral("#6b6b6b")));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(QStringLiteral("#6b6b6b")));
        p.setColor(QPalette::Disabled, QPalette::Base, QColor(QStringLiteral("#f3f3f3")));
        p.setColor(QPalette::Disabled, QPalette::Button, QColor(QStringLiteral("#e7e7e7")));
        p.setColor(QPalette::Disabled, QPalette::Highlight, QColor(QStringLiteral("#9e9e9e")));
        p.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(QStringLiteral("#ffffff")));
        p.setColor(QPalette::Disabled, QPalette::Link, QColor(QStringLiteral("#6f6f6f")));
        p.setColor(QPalette::Disabled, QPalette::LinkVisited, QColor(QStringLiteral("#6f6f6f")));
        p.setColor(QPalette::Disabled, QPalette::PlaceholderText, QColor(QStringLiteral("#6f6f6f")));
    }
    return p;
}

} // namespace

QPalette lightAppPalette()
{
    return makePalette(false);
}

QPalette darkAppPalette()
{
    return makePalette(true);
}

bool systemPrefersDarkTheme()
{
    if (!qApp)
        return false;
    const Qt::ColorScheme scheme = QGuiApplication::styleHints()->colorScheme();
    if (scheme == Qt::ColorScheme::Dark)
        return true;
    if (scheme == Qt::ColorScheme::Light)
        return false;
    captureOriginal();
    return paletteIsDark(g_originalCaptured ? g_originalPalette : QApplication::palette());
}

void applyAppTheme(AppTheme theme)
{
    if (!qApp)
        return;
    captureOriginal();
    g_currentTheme = theme;
    const bool dark = theme == AppTheme::Dark ||
                      (theme == AppTheme::System && systemPrefersDarkTheme());
    g_darkActive = dark;
    if (theme == AppTheme::System && !dark) {
        restoreStyleAndPalette();
        return;
    }
    applyFusionPalette(dark ? darkAppPalette() : lightAppPalette());
}

void restoreOriginalAppTheme()
{
    if (!qApp)
        return;
    captureOriginal();
    restoreStyleAndPalette();
    g_currentTheme = AppTheme::System;
    g_darkActive = systemPrefersDarkTheme();
}

AppTheme currentAppTheme()
{
    return g_currentTheme;
}

bool isDarkAppTheme()
{
    return g_darkActive;
}

ReaderTheme effectiveReaderTheme(const ReaderTheme &theme, bool darkApp)
{
    if (!darkApp || theme.highContrast)
        return theme;
    const bool defaultText = theme.textColor.compare(QStringLiteral("#111111"), Qt::CaseInsensitive) == 0;
    const bool defaultBackground = theme.backgroundColor.compare(QStringLiteral("#faf8f3"), Qt::CaseInsensitive) == 0;
    if (!defaultText || !defaultBackground)
        return theme;
    ReaderTheme adapted = theme;
    adapted.textColor = QStringLiteral("#f2f3f5");
    adapted.backgroundColor = QStringLiteral("#1b1c1f");
    return adapted;
}

} // namespace daisy
