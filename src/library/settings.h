#pragma once

#include <QSettings>
#include <QString>
#include <memory>

namespace daisy {

/// Application-wide colour theme. System follows the desktop colour scheme.
enum class AppTheme {
    System,
    Light,
    Dark,
};

QString appThemeToString(AppTheme theme);
AppTheme appThemeFromString(const QString &value);

struct ReaderTheme {
    int fontSize = 18;              ///< points
    double lineHeight = 1.5;        ///< multiplier
    double letterSpacing = 0.0;     ///< pixels
    int columnWidth = 720;          ///< maximum text column width in pixels (0 = unlimited)
    QString textColor = QStringLiteral("#111111");
    QString backgroundColor = QStringLiteral("#faf8f3");
    bool highContrast = false;

    QString effectiveTextColor() const;
    QString effectiveBackgroundColor() const;
    QString effectiveLinkColor() const;

    bool operator==(const ReaderTheme &o) const;
};

/// Build the QTextDocument stylesheet for a reader theme.
QString readerThemeCss(const ReaderTheme &theme);

/// Persistent application settings (QSettings INI). Uses the standard user
/// location unless an explicit INI file path is supplied (used in tests).
class Settings {
public:
    explicit Settings(const QString &iniFilePath = QString());

    ReaderTheme readerTheme() const;
    void setReaderTheme(const ReaderTheme &theme);

    /// Application-wide light/dark/system appearance (persisted under appearance/theme).
    AppTheme appTheme() const;
    void setAppTheme(AppTheme theme);

    qreal volume() const;
    void setVolume(qreal volume);
    bool muted() const;
    void setMuted(bool muted);

    /// Time-jump size in seconds (30-300), persisted under playback/jumpSeconds.
    int jumpSeconds() const;
    void setJumpSeconds(int seconds);

    QString libraryViewMode() const;
    void setLibraryViewMode(const QString &mode);
    QString librarySort() const;
    void setLibrarySort(const QString &sort);

    QString lastBookId() const;
    void setLastBookId(const QString &id);

    bool followText() const;
    void setFollowText(bool follow);

    bool coverSearchNoticeAcknowledged() const;
    void setCoverSearchNoticeAcknowledged(bool acknowledged);

    QString appDataDir() const;
    QString cacheDir() const;
    void sync();

private:
    std::unique_ptr<QSettings> settings_;
    QString iniPath_;
};

} // namespace daisy
