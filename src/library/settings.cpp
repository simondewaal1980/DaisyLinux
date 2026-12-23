#include "library/settings.h"

#include <QColor>
#include <QDir>
#include <QStandardPaths>

namespace daisy {

QString appThemeToString(AppTheme theme)
{
    switch (theme) {
    case AppTheme::Light:
        return QStringLiteral("light");
    case AppTheme::Dark:
        return QStringLiteral("dark");
    case AppTheme::System:
        break;
    }
    return QStringLiteral("system");
}

AppTheme appThemeFromString(const QString &value)
{
    const QString normalized = value.trimmed().toLower();
    if (normalized == QLatin1String("light"))
        return AppTheme::Light;
    if (normalized == QLatin1String("dark"))
        return AppTheme::Dark;
    return AppTheme::System;
}

QString ReaderTheme::effectiveTextColor() const
{
    return highContrast ? QStringLiteral("#ffffff") : (QColor::isValidColorName(textColor) ? textColor : QStringLiteral("#111111"));
}

QString ReaderTheme::effectiveBackgroundColor() const
{
    return highContrast ? QStringLiteral("#000000")
                        : (QColor::isValidColorName(backgroundColor) ? backgroundColor : QStringLiteral("#faf8f3"));
}

QString ReaderTheme::effectiveLinkColor() const
{
    if (highContrast)
        return QStringLiteral("#ffff00");
    const QColor background(effectiveBackgroundColor());
    return background.isValid() && background.lightness() < 128 ? QStringLiteral("#8ab4f8")
                                                                 : QStringLiteral("#1f4e79");
}

bool ReaderTheme::operator==(const ReaderTheme &o) const
{
    return fontSize == o.fontSize && qFuzzyCompare(lineHeight + 1.0, o.lineHeight + 1.0) &&
           qFuzzyCompare(letterSpacing + 1.0, o.letterSpacing + 1.0) && columnWidth == o.columnWidth &&
           textColor == o.textColor && backgroundColor == o.backgroundColor &&
           highContrast == o.highContrast;
}

QString readerThemeCss(const ReaderTheme &theme)
{
    const QString text = theme.effectiveTextColor();
    const QString bg = theme.effectiveBackgroundColor();
    const QString link = theme.effectiveLinkColor();
    const int lineHeight = qBound(100, static_cast<int>(theme.lineHeight * 100.0 + 0.5), 300);
    QString css;
    css += QStringLiteral("body { font-size: %1pt; color: %2; background-color: %3; }\n")
               .arg(theme.fontSize).arg(text, bg);
    css += QStringLiteral("p, div, li, dd, dt { line-height: %1%; margin-top: 0.35em; margin-bottom: 0.35em; }\n")
               .arg(lineHeight);
    css += QStringLiteral("h1, h2, h3, h4, h5, h6 { color: %1; margin-top: 0.8em; margin-bottom: 0.4em; }\n").arg(text);
    css += QStringLiteral("a { color: %1; text-decoration: underline; }\n").arg(link);
    css += QStringLiteral("blockquote { margin-left: 1.5em; margin-right: 1em; }\n");
    css += QStringLiteral("table { border-collapse: collapse; }\n");
    const QColor background(bg);
    const QString border = theme.highContrast ? QStringLiteral("#ffffff")
                            : (background.isValid() && background.lightness() < 128 ? QStringLiteral("#55575c")
                                                                                    : QStringLiteral("#bbbbbb"));
    css += QStringLiteral("td, th { padding: 3px 6px; border: 1px solid %1; }\n").arg(border);
    return css;
}

Settings::Settings(const QString &iniFilePath)
    : iniPath_(iniFilePath)
{
    if (iniFilePath.isEmpty())
        settings_ = std::make_unique<QSettings>(QStringLiteral("DaisyLinux"), QStringLiteral("DaisyLinux"));
    else
        settings_ = std::make_unique<QSettings>(iniFilePath, QSettings::IniFormat);
}

ReaderTheme Settings::readerTheme() const
{
    ReaderTheme t;
    settings_->beginGroup(QStringLiteral("reader"));
    t.fontSize = qBound(9, settings_->value(QStringLiteral("fontSize"), t.fontSize).toInt(), 48);
    t.lineHeight = qBound(1.0, settings_->value(QStringLiteral("lineHeight"), t.lineHeight).toDouble(), 3.0);
    t.letterSpacing = qBound(-2.0, settings_->value(QStringLiteral("letterSpacing"), t.letterSpacing).toDouble(), 6.0);
    t.columnWidth = qBound(0, settings_->value(QStringLiteral("columnWidth"), t.columnWidth).toInt(), 2000);
    t.textColor = settings_->value(QStringLiteral("textColor"), t.textColor).toString();
    t.backgroundColor = settings_->value(QStringLiteral("backgroundColor"), t.backgroundColor).toString();
    t.highContrast = settings_->value(QStringLiteral("highContrast"), t.highContrast).toBool();
    settings_->endGroup();
    return t;
}

void Settings::setReaderTheme(const ReaderTheme &theme)
{
    settings_->beginGroup(QStringLiteral("reader"));
    settings_->setValue(QStringLiteral("fontSize"), theme.fontSize);
    settings_->setValue(QStringLiteral("lineHeight"), theme.lineHeight);
    settings_->setValue(QStringLiteral("letterSpacing"), theme.letterSpacing);
    settings_->setValue(QStringLiteral("columnWidth"), theme.columnWidth);
    settings_->setValue(QStringLiteral("textColor"), theme.textColor);
    settings_->setValue(QStringLiteral("backgroundColor"), theme.backgroundColor);
    settings_->setValue(QStringLiteral("highContrast"), theme.highContrast);
    settings_->endGroup();
    settings_->sync();
}

AppTheme Settings::appTheme() const
{
    return appThemeFromString(settings_->value(QStringLiteral("appearance/theme"),
                                               QStringLiteral("system")).toString());
}

void Settings::setAppTheme(AppTheme theme)
{
    settings_->setValue(QStringLiteral("appearance/theme"), appThemeToString(theme));
}

qreal Settings::volume() const
{
    return qBound<qreal>(0.0, settings_->value(QStringLiteral("audio/volume"), 1.0).toDouble(), 1.0);
}

void Settings::setVolume(qreal volume)
{
    settings_->setValue(QStringLiteral("audio/volume"), qBound<qreal>(0.0, volume, 1.0));
}

bool Settings::muted() const
{
    return settings_->value(QStringLiteral("audio/muted"), false).toBool();
}

void Settings::setMuted(bool muted)
{
    settings_->setValue(QStringLiteral("audio/muted"), muted);
}

int Settings::jumpSeconds() const
{
    return qBound(30, settings_->value(QStringLiteral("playback/jumpSeconds"), 30).toInt(), 300);
}

void Settings::setJumpSeconds(int seconds)
{
    settings_->setValue(QStringLiteral("playback/jumpSeconds"), qBound(30, seconds, 300));
}

QString Settings::libraryViewMode() const
{
    return settings_->value(QStringLiteral("library/viewMode"), QStringLiteral("grid")).toString();
}

void Settings::setLibraryViewMode(const QString &mode)
{
    settings_->setValue(QStringLiteral("library/viewMode"), mode);
}

QString Settings::librarySort() const
{
    return settings_->value(QStringLiteral("library/sort"), QStringLiteral("title")).toString();
}

void Settings::setLibrarySort(const QString &sort)
{
    settings_->setValue(QStringLiteral("library/sort"), sort);
}

QString Settings::lastBookId() const
{
    return settings_->value(QStringLiteral("library/lastBookId")).toString();
}

void Settings::setLastBookId(const QString &id)
{
    settings_->setValue(QStringLiteral("library/lastBookId"), id);
}

bool Settings::followText() const
{
    return settings_->value(QStringLiteral("reader/followText"), true).toBool();
}

void Settings::setFollowText(bool follow)
{
    settings_->setValue(QStringLiteral("reader/followText"), follow);
}

bool Settings::coverSearchNoticeAcknowledged() const
{
    return settings_->value(QStringLiteral("browser/coverNoticeAcknowledged"), false).toBool();
}

void Settings::setCoverSearchNoticeAcknowledged(bool acknowledged)
{
    settings_->setValue(QStringLiteral("browser/coverNoticeAcknowledged"), acknowledged);
}

QString Settings::appDataDir() const
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return base.isEmpty() ? QDir::home().absoluteFilePath(QStringLiteral(".local/share/daisyplayer")) : base;
}

void Settings::sync()
{
    settings_->sync();
}

QString Settings::cacheDir() const
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    return base.isEmpty() ? QDir::home().absoluteFilePath(QStringLiteral(".cache/daisyplayer")) : base;
}

} // namespace daisy
