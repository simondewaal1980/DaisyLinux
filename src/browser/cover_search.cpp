#include "browser/cover_search.h"

namespace daisy {

CoverSearchQuery coverSearchQueryForBook(const Book &book)
{
    CoverSearchQuery q;
    q.title = book.title;
    q.author = book.authors.isEmpty() ? QString() : book.authors.first();
    q.language = book.language;
    return q;
}

QString coverSearchUrlForBook(const Book &book)
{
    return coverSearchQueryForBook(book).googleImagesUrl();
}

QString coverSearchNoticeText()
{
    return QStringLiteral(
        "Bij het zoeken naar een omslag worden de titel en auteur van dit boek als zoekterm "
        "naar Google verstuurd. Er wordt pas gezocht nadat je dit bevestigt. "
        "Google kan toestemmings-, cookie- of captchapagina's tonen; handel die zelf af in de browser. "
        "DaisyLinux omzeilt geen blokkades en downloadt nooit automatisch zoekresultaten.");
}

bool isLikelyGoogleThumbnail(const QUrl &url)
{
    const QString host = url.host().toLower();
    const QString path = url.path().toLower();
    if (host.contains(QLatin1String("gstatic.com")) &&
        (host.contains(QLatin1String("encrypted-tbn")) || host.contains(QLatin1String("tbn"))))
        return true;
    if ((host == QLatin1String("google.com") || host.endsWith(QLatin1String(".google.com"))) &&
        path.contains(QLatin1String("/imgres")))
        return true;
    return false;
}

} // namespace daisy
