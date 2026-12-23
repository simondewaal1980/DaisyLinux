#pragma once

#include "core/models.h"

#include <QString>
#include <QUrl>

namespace daisy {

/// Build the cover search query from a book's title, author and language.
CoverSearchQuery coverSearchQueryForBook(const Book &book);

/// URL for Google Images (executed only after an explicit user action).
QString coverSearchUrlForBook(const Book &book);

/// Privacy notice shown before the first cover search.
QString coverSearchNoticeText();

/// True when a URL looks like a Google thumbnail that may be low resolution.
bool isLikelyGoogleThumbnail(const QUrl &url);

} // namespace daisy
