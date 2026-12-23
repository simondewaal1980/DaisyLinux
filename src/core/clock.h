#pragma once

#include <QString>

namespace daisy {

/// Upper bound for parsed clock values (~115 days). This keeps malformed or
/// malicious metadata from overflowing timestamp conversions or GUI sliders.
inline constexpr double kMaxClockSeconds = 10000000.0;

/// Parse a SMIL/NCC clock value.
/// Supported forms: npt=12.345s, npt=1:02:03, hh:mm:ss.mmm, mm:ss, bare seconds,
/// and explicit ms/min/h suffixes. Negative or malformed values are rejected.
bool parseClockValue(const QString &text, double *seconds, QString *error = nullptr);

/// Format seconds as h:mm:ss or mm:ss for display.
QString formatClock(double seconds, bool forceHours = false);

} // namespace daisy
