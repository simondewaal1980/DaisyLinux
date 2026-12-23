#pragma once

#include <QDateTime>
#include <QHash>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>
#include <optional>

namespace daisy {

enum class DtbType {
    Unknown,
    AudioOnly,
    AudioNcc,
    AudioPartText,
    AudioFullText,
    TextPartAudio,
    TextNcc,
};

QString dtbTypeToString(DtbType type);
DtbType dtbTypeFromString(const QString &value);
bool dtbTypeHasAudio(DtbType type);
bool dtbTypeHasText(DtbType type);
bool dtbTypeHasSync(DtbType type);

enum class NavKind {
    Heading,
    Page,
    Special,
};

enum class Severity {
    Info,
    Warning,
    Error,
};

struct Diagnostic {
    Severity severity = Severity::Warning;
    QString code;
    QString message;
    QString file;
    int phraseIndex = -1;

    QString severityLabel() const;
};

struct NavNode {
    int id = -1;
    QString label;
    int level = 1;            ///< Visual depth in the navigation tree (1-based).
    int headingLevel = 0;     ///< Original h1-h6 level, 0 for non-headings.
    NavKind kind = NavKind::Heading;
    QString targetFile;       ///< SMIL file relative to book root (may be empty).
    QString targetFragment;   ///< Fragment/ID inside the SMIL file (may be empty).
    QString nccElementId;     ///< Element ID in ncc.html for page/text targets.
    QString volumeLabel;
    bool local = true;
    QStringList classes;
    int phraseIndex = -1;     ///< Resolved after timeline construction.
    int parent = -1;
    QVector<int> children;

    bool isHeading() const { return kind == NavKind::Heading; }
    bool isPage() const { return kind == NavKind::Page; }
    bool isSpecial() const { return kind == NavKind::Special; }
};

struct AudioClip {
    QString source;                    ///< Audio path relative to the book root.
    double begin = 0.0;                ///< Seconds from the start of the file.
    std::optional<double> end;         ///< End in seconds; nullopt means until EOF.
    QString originalHref;              ///< As written in the SMIL file (diagnostics).
    bool playable = true;
    QString error;
};

struct TextRef {
    QString document;                  ///< Document path relative to book root.
    QString elementId;                 ///< Element ID inside the document.
};

struct Phrase {
    int index = -1;                    ///< Global playback order index.
    QVector<AudioClip> clips;
    std::optional<TextRef> text;
    QString smilFile;                  ///< SMIL file relative to book root.
    QString smilId;                    ///< ID of the <par> or first child ID.
    int navNodeId = -1;                ///< Primary navigation node pointing here.
    QVector<int> navNodeIds;

    bool hasAudio() const { return !clips.isEmpty(); }
    bool hasText() const { return text.has_value(); }
};

struct Book {
    QString id;                        ///< Stable local ID (content-derived).
    QString contentHash;               ///< Hash of content characteristics for deduplication.
    QString title;
    QStringList authors;
    QString language;
    QString publisher;
    QString narrator;
    QString date;
    double durationSeconds = 0.0;
    DtbType type = DtbType::Unknown;
    QString libraryPath;               ///< Absolute path of the imported book directory.
    QString nccRelPath;                ///< ncc.html relative to libraryPath.
    QDateTime importDate;
    QString coverPath;                 ///< Current cover (absolute or book-relative handled by library).
    QString coverSource;               ///< package, title, audio, user, google, generated.
    QString originalCoverPath;         ///< Embedded/package cover for restore.
    QString setInfo;
    QString volumeLabel;
    bool isPartial = false;
    QStringList warnings;
    QHash<QString, QString> extraMetadata;
};

struct PlaybackPosition {
    int phraseIndex = 0;
    int clipIndex = 0;
    double offsetSeconds = 0.0;

    bool operator==(const PlaybackPosition &o) const {
        return phraseIndex == o.phraseIndex && clipIndex == o.clipIndex &&
               qFuzzyCompare(offsetSeconds + 1.0, o.offsetSeconds + 1.0);
    }
};

enum class BookmarkKind {
    Manual,
    Automatic,
};

QString bookmarkKindToString(BookmarkKind kind);
BookmarkKind bookmarkKindFromString(const QString &value);

struct Bookmark {
    qint64 id = -1;
    QString bookId;
    BookmarkKind kind = BookmarkKind::Manual;
    QString label;
    PlaybackPosition position;
    QDateTime created;

    bool isAutomatic() const { return kind == BookmarkKind::Automatic; }
};

struct TextRange {
    QString document;
    int start = 0;                     ///< Start position in the marked QTextDocument.
    int end = 0;                       ///< End position (exclusive).
};

struct CoverCandidate {
    QByteArray data;                   ///< Encoded image bytes (validated).
    QString source;                    ///< "package", "title", "audio", etc.
    QString detail;
};

struct CoverSearchQuery {
    QString title;
    QString author;
    QString language;

    /// Compose a user-visible search query; executed only after an explicit action.
    QString queryString() const;
    QString googleImagesUrl() const;
};

} // namespace daisy

Q_DECLARE_METATYPE(daisy::PlaybackPosition)
Q_DECLARE_METATYPE(daisy::DtbType)
