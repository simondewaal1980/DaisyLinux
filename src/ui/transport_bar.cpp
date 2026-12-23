#include "ui/transport_bar.h"

#include "core/clock.h"
#include "playback/planner.h"

#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

namespace daisy {

namespace {

QString jumpAmountLabel(int seconds)
{
    if (seconds < 60)
        return QStringLiteral("%1 seconden").arg(seconds);
    if (seconds == 60)
        return QStringLiteral("1 minuut");
    return QStringLiteral("%1 minuten").arg(seconds / 60);
}

QString jumpButtonLabel(int seconds, bool forward)
{
    const QString prefix = forward ? QStringLiteral("+") : QStringLiteral("−");
    if (seconds < 60)
        return prefix + QStringLiteral("%1 s").arg(seconds);
    return prefix + QStringLiteral("%1 min").arg(seconds / 60);
}

} // namespace

TransportBar::TransportBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("transportBar"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(6, 4, 6, 4);
    root->setSpacing(4);

    auto *row1 = new QHBoxLayout;
    positionSlider_ = new QSlider(Qt::Horizontal, this);
    positionSlider_->setObjectName(QStringLiteral("transportPositionSlider"));
    positionSlider_->setRange(0, 0);
    positionSlider_->setTracking(false);
    positionSlider_->setAccessibleName(QStringLiteral("Voortgang van het boek"));
    positionSlider_->setToolTip(QStringLiteral("Sleep of gebruik de pijltjes om door het boek te springen."));

    prevButton_ = new QPushButton(QStringLiteral("Vorige passage"), this);
    prevButton_->setObjectName(QStringLiteral("transportPrevButton"));
    prevButton_->setToolTip(QStringLiteral("Vorige passage (pijl links)"));
    prevButton_->setAccessibleName(QStringLiteral("Vorige passage"));
    playPauseButton_ = new QPushButton(QStringLiteral("Afspelen"), this);
    playPauseButton_->setObjectName(QStringLiteral("transportPlayButton"));
    playPauseButton_->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
    playPauseButton_->setAccessibleName(QStringLiteral("Afspelen"));
    playPauseButton_->setToolTip(QStringLiteral("Afspelen of pauzeren (spatiebalk)"));
    stopButton_ = new QPushButton(QStringLiteral("Stoppen"), this);
    stopButton_->setObjectName(QStringLiteral("transportStopButton"));
    stopButton_->setIcon(style()->standardIcon(QStyle::SP_MediaStop));
    stopButton_->setAccessibleName(QStringLiteral("Stoppen"));
    nextButton_ = new QPushButton(QStringLiteral("Volgende passage"), this);
    nextButton_->setObjectName(QStringLiteral("transportNextButton"));
    nextButton_->setToolTip(QStringLiteral("Volgende passage (pijl rechts)"));
    nextButton_->setAccessibleName(QStringLiteral("Volgende passage"));
    prevHeadingButton_ = new QPushButton(QStringLiteral("Vorige kop"), this);
    prevHeadingButton_->setObjectName(QStringLiteral("transportPrevHeadingButton"));
    prevHeadingButton_->setToolTip(QStringLiteral("Vorige kop (PageUp)"));
    nextHeadingButton_ = new QPushButton(QStringLiteral("Volgende kop"), this);
    nextHeadingButton_->setObjectName(QStringLiteral("transportNextHeadingButton"));
    nextHeadingButton_->setToolTip(QStringLiteral("Volgende kop (PageDown)"));

    timeLabel_ = new QLabel(QStringLiteral("0:00 / 0:00"), this);
    timeLabel_->setObjectName(QStringLiteral("transportTimeLabel"));
    timeLabel_->setAccessibleName(QStringLiteral("Afspeeltijd"));
    timeLabel_->setMinimumWidth(100);

    row1->addWidget(prevButton_);
    row1->addWidget(playPauseButton_);
    row1->addWidget(stopButton_);
    row1->addWidget(nextButton_);
    row1->addSpacing(8);
    row1->addWidget(prevHeadingButton_);
    row1->addWidget(nextHeadingButton_);
    row1->addSpacing(8);
    row1->addWidget(timeLabel_);
    row1->addWidget(positionSlider_, 1);

    auto *row2 = new QHBoxLayout;
    auto *jumpLabel = new QLabel(QStringLiteral("Tijdsprong:"), this);
    jumpCombo_ = new QComboBox(this);
    jumpCombo_->setObjectName(QStringLiteral("transportJumpCombo"));
    jumpCombo_->setAccessibleName(QStringLiteral("Tijdspronggrootte"));
    jumpCombo_->addItem(QStringLiteral("30 seconden"), 30);
    jumpCombo_->addItem(QStringLiteral("1 minuut"), 60);
    jumpCombo_->addItem(QStringLiteral("2 minuten"), 120);
    jumpCombo_->addItem(QStringLiteral("3 minuten"), 180);
    jumpCombo_->addItem(QStringLiteral("4 minuten"), 240);
    jumpCombo_->addItem(QStringLiteral("5 minuten"), 300);
    jumpCombo_->setToolTip(QStringLiteral("Kies de grootte van de tijdsprong (30 seconden tot 5 minuten)."));
    jumpCombo_->setAccessibleDescription(jumpCombo_->toolTip());
    jumpLabel->setBuddy(jumpCombo_);

    jumpBackButton_ = new QPushButton(QStringLiteral("−30 s"), this);
    jumpBackButton_->setObjectName(QStringLiteral("transportJumpBackButton"));
    connect(jumpBackButton_, &QPushButton::clicked, this, [this]() { jumpTime(-1); });
    jumpForwardButton_ = new QPushButton(QStringLiteral("+30 s"), this);
    jumpForwardButton_->setObjectName(QStringLiteral("transportJumpForwardButton"));
    connect(jumpForwardButton_, &QPushButton::clicked, this, [this]() { jumpTime(+1); });
    connect(jumpCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        updateJumpControls();
        emit jumpSecondsChanged(jumpSeconds());
    });

    row2->addWidget(jumpLabel);
    row2->addWidget(jumpBackButton_);
    row2->addWidget(jumpCombo_);
    row2->addWidget(jumpForwardButton_);
    row2->addSpacing(12);

    skipButton_ = new QPushButton(QStringLiteral("Volgende afspeelbare passage"), this);
    skipButton_->setObjectName(QStringLiteral("transportSkipButton"));
    skipButton_->setAccessibleName(QStringLiteral("Volgende afspeelbare passage"));
    skipButton_->setToolTip(QStringLiteral("Sla niet-afspeelbare of ontbrekende passages over"));
    connect(skipButton_, &QPushButton::clicked, this, [this]() {
        if (!session_)
            return;
        if (session_->skipToNextPlayable() < 0)
            emit statusMessage(QStringLiteral("Geen volgende afspeelbare passage gevonden."));
    });
    row2->addWidget(skipButton_);
    row2->addStretch(1);

    auto *row3 = new QHBoxLayout;
    auto *speedLabel = new QLabel(QStringLiteral("Snelheid:"), this);
    speedCombo_ = new QComboBox(this);
    speedCombo_->setObjectName(QStringLiteral("transportSpeedCombo"));
    speedCombo_->setAccessibleName(QStringLiteral("Afspeelsnelheid"));
    const QList<double> speeds = {0.5, 0.75, 1.0, 1.25, 1.5, 1.75, 2.0, 2.5, 3.0};
    for (double s : speeds) {
        QString text = QString::number(s, 'f', (s == 0.5 || s == 0.75 || s == 1.25 || s == 1.75 || s == 2.5) ? 2 : 1);
        while (text.endsWith(QLatin1Char('0')) && text.contains(QLatin1Char('.')))
            text.chop(1);
        if (text.endsWith(QLatin1Char('.')))
            text.chop(1);
        text.replace(QLatin1Char('.'), QLatin1Char(','));
        speedCombo_->addItem(text + QStringLiteral("×"), s);
    }
    speedLabel->setBuddy(speedCombo_);

    auto *volumeLabel = new QLabel(QStringLiteral("Volume:"), this);
    volumeSlider_ = new QSlider(Qt::Horizontal, this);
    volumeSlider_->setObjectName(QStringLiteral("transportVolumeSlider"));
    volumeSlider_->setRange(0, 100);
    volumeSlider_->setValue(100);
    volumeSlider_->setAccessibleName(QStringLiteral("Volume"));
    volumeSlider_->setMinimumWidth(100);
    volumeLabel->setBuddy(volumeSlider_);
    muteButton_ = new QToolButton(this);
    muteButton_->setObjectName(QStringLiteral("transportMuteButton"));
    muteButton_->setText(QStringLiteral("Dempen"));
    muteButton_->setCheckable(true);
    muteButton_->setAccessibleName(QStringLiteral("Geluid dempen"));
    muteButton_->setToolTip(QStringLiteral("Geluid dempen (M)"));

    auto *sleepLabel = new QLabel(QStringLiteral("Slaaptimer:"), this);
    sleepCombo_ = new QComboBox(this);
    sleepCombo_->setObjectName(QStringLiteral("transportSleepCombo"));
    sleepCombo_->setAccessibleName(QStringLiteral("Slaaptimer"));
    sleepCombo_->addItem(QStringLiteral("Uit"), -1);
    sleepCombo_->addItem(QStringLiteral("Na huidige passage"), -2);
    sleepCombo_->addItem(QStringLiteral("5 minuten"), 300);
    sleepCombo_->addItem(QStringLiteral("15 minuten"), 900);
    sleepCombo_->addItem(QStringLiteral("30 minuten"), 1800);
    sleepCombo_->addItem(QStringLiteral("60 minuten"), 3600);
    sleepCombo_->addItem(QStringLiteral("90 minuten"), 5400);
    sleepCombo_->addItem(QStringLiteral("120 minuten"), 7200);
    sleepLabel->setBuddy(sleepCombo_);
    sleepStatusLabel_ = new QLabel(this);
    sleepStatusLabel_->setObjectName(QStringLiteral("transportSleepStatus"));
    sleepStatusLabel_->setAccessibleName(QStringLiteral("Slaaptimerstatus"));
    sleepStatusLabel_->setMinimumWidth(110);
    sleepCountdownTimer_ = new QTimer(this);
    sleepCountdownTimer_->setObjectName(QStringLiteral("transportSleepCountdownTimer"));
    sleepCountdownTimer_->setInterval(250);
    connect(sleepCountdownTimer_, &QTimer::timeout, this, &TransportBar::updateSleepStatus);

    row3->addWidget(speedLabel);
    row3->addWidget(speedCombo_);
    row3->addSpacing(12);
    row3->addWidget(volumeLabel);
    row3->addWidget(volumeSlider_);
    row3->addWidget(muteButton_);
    row3->addSpacing(12);
    row3->addWidget(sleepLabel);
    row3->addWidget(sleepCombo_);
    row3->addWidget(sleepStatusLabel_);
    row3->addStretch(1);

    root->addLayout(row1);
    root->addLayout(row2);
    root->addLayout(row3);

    connect(prevButton_, &QPushButton::clicked, this, [this]() {
        if (session_) session_->stepPhrase(-1);
    });
    connect(nextButton_, &QPushButton::clicked, this, [this]() {
        if (session_) session_->stepPhrase(+1);
    });
    connect(prevHeadingButton_, &QPushButton::clicked, this, [this]() {
        if (session_) session_->seekNextHeading(-1);
    });
    connect(nextHeadingButton_, &QPushButton::clicked, this, [this]() {
        if (session_) session_->seekNextHeading(+1);
    });
    connect(playPauseButton_, &QPushButton::clicked, this, [this]() {
        if (session_) session_->togglePlayPause();
    });
    connect(stopButton_, &QPushButton::clicked, this, [this]() {
        if (session_) session_->stop();
    });
    connect(positionSlider_, &QSlider::valueChanged, this, [this](int value) {
        if (updating_ || !session_)
            return;
        session_->seekToTime(static_cast<double>(value));
    });
    connect(speedCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (updating_ || !session_)
            return;
        session_->setSpeed(speedCombo_->currentData().toDouble());
    });
    connect(volumeSlider_, &QSlider::valueChanged, this, [this](int value) {
        if (updating_ || !session_)
            return;
        session_->setVolume(value / 100.0);
    });
    connect(muteButton_, &QToolButton::toggled, this, [this](bool checked) {
        if (updating_ || !session_)
            return;
        session_->setMuted(checked);
    });
    connect(sleepCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (updating_ || !session_)
            return;
        const int data = sleepCombo_->currentData().toInt();
        if (data == -2) {
            session_->cancelSleepTimer();
            session_->setSleepAfterCurrentPhrase(true);
            emit statusMessage(QStringLiteral("Slaaptimer: stopt na de huidige passage."));
        } else if (data > 0) {
            session_->setSleepAfterCurrentPhrase(false);
            session_->setSleepTimerSeconds(data);
            emit statusMessage(QStringLiteral("Slaaptimer ingesteld op %1 minuten.").arg(data / 60));
        } else {
            session_->setSleepAfterCurrentPhrase(false);
            session_->cancelSleepTimer();
            emit statusMessage(QStringLiteral("Slaaptimer uitgeschakeld."));
        }
        updateSleepStatus();
    });
    updatePlayButton();
    updateEnabledState();
    updateSleepStatus();
}

void TransportBar::setSession(PlaybackSession *session)
{
    if (session_ == session)
        return;
    session_ = session;
    if (session_) {
        connect(session_, &PlaybackSession::stateChanged, this, &TransportBar::onStateChanged);
        connect(session_, &PlaybackSession::positionChanged, this, &TransportBar::onPositionChanged);
        connect(session_, &PlaybackSession::phraseChanged, this, &TransportBar::onPhraseChanged);
        connect(session_, &PlaybackSession::speedChanged, this, &TransportBar::onSpeedChanged);
        connect(session_, &PlaybackSession::volumeChanged, this, &TransportBar::onVolumeChanged);
        connect(session_, &PlaybackSession::mutedChanged, this, &TransportBar::onMutedChanged);
        connect(session_, &PlaybackSession::finished, this, &TransportBar::onFinished);
        connect(session_, &PlaybackSession::sleepTimerTriggered, this, &TransportBar::onSleepTimerTriggered);
    }
    refreshAll();
}

void TransportBar::refreshAll()
{
    updateEnabledState();
    updatePlayButton();
    {
        QSignalBlocker b(speedCombo_);
        int idx = speedCombo_->findData(session_ ? session_->speed() : 1.0);
        if (idx >= 0)
            speedCombo_->setCurrentIndex(idx);
        speedCombo_->setEnabled(session_ && session_->isSpeedAvailable() && session_->hasPlayableAudio());
        if (session_ && !session_->isSpeedAvailable()) {
            speedCombo_->setToolTip(QStringLiteral("Snelheidsregeling met behoud van stemhoogte is niet beschikbaar "
                                                   "in deze FFmpeg-build (atempo-filter ontbreekt). Afspelen blijft op 1×."));
            speedCombo_->setAccessibleDescription(speedCombo_->toolTip());
        } else {
            speedCombo_->setToolTip(QStringLiteral("Kies de afspeelsnelheid (0,5×–3× met behoud van stemhoogte)."));
            speedCombo_->setAccessibleDescription(QString());
        }
    }
    {
        QSignalBlocker b(volumeSlider_);
        volumeSlider_->setValue(session_ ? static_cast<int>(std::lround(session_->volume() * 100.0)) : 100);
    }
    {
        QSignalBlocker b(muteButton_);
        muteButton_->setChecked(session_ && session_->isMuted());
    }
    updateTimeLabels();
    updatePositionDisplay();
    syncSleepComboToSession();
    updateSleepStatus();
}

int TransportBar::jumpSeconds() const
{
    return jumpCombo_ ? jumpCombo_->currentData().toInt() : 30;
}

void TransportBar::setJumpSeconds(int seconds)
{
    if (!jumpCombo_ || jumpCombo_->count() == 0)
        return;
    int index = jumpCombo_->findData(seconds);
    if (index < 0) {
        int bestDiff = std::abs(jumpCombo_->itemData(0).toInt() - seconds);
        index = 0;
        for (int i = 1; i < jumpCombo_->count(); ++i) {
            const int diff = std::abs(jumpCombo_->itemData(i).toInt() - seconds);
            if (diff < bestDiff) {
                bestDiff = diff;
                index = i;
            }
        }
    }
    {
        QSignalBlocker b(jumpCombo_);
        jumpCombo_->setCurrentIndex(index);
    }
    updateJumpControls();
}

void TransportBar::jumpTime(int direction)
{
    if (!session_ || direction == 0)
        return;
    if (!session_->book() || !session_->hasPlayableAudio()) {
        emit statusMessage(QStringLiteral("Geen audio beschikbaar om in de tijd te springen."));
        return;
    }
    const int seconds = jumpSeconds();
    const double before = session_->globalTime();
    session_->seekByTime(direction * static_cast<double>(seconds));
    const double after = session_->globalTime();
    if (std::abs(after - before) < 1e-6) {
        emit statusMessage(direction < 0 ? QStringLiteral("Begin van het boek bereikt.")
                                         : QStringLiteral("Einde van het boek bereikt."));
        return;
    }
    emit statusMessage(QStringLiteral("Tijdsprong: %1 %2.")
                           .arg(jumpAmountLabel(seconds),
                                direction > 0 ? QStringLiteral("vooruit") : QStringLiteral("terug")));
}

void TransportBar::updateJumpControls()
{
    if (!jumpBackButton_ || !jumpForwardButton_ || !jumpCombo_)
        return;
    const int seconds = jumpSeconds();
    const QString amount = jumpAmountLabel(seconds);
    jumpBackButton_->setText(jumpButtonLabel(seconds, false));
    jumpForwardButton_->setText(jumpButtonLabel(seconds, true));
    jumpBackButton_->setAccessibleName(QStringLiteral("Tijdsprong: %1 terug").arg(amount));
    jumpForwardButton_->setAccessibleName(QStringLiteral("Tijdsprong: %1 vooruit").arg(amount));

    const bool hasBook = session_ && session_->book() != nullptr;
    const bool audio = hasBook && session_->hasPlayableAudio();
    const bool canJump = audio && totalKnownDuration(session_->book()->timeline.phrases) > 0.0;
    QString disabledText;
    if (!hasBook)
        disabledText = QStringLiteral("Open een boek met audio om in de tijd te springen.");
    else if (!audio)
        disabledText = QStringLiteral("Geen audio beschikbaar om in de tijd te springen.");
    else
        disabledText = QStringLiteral("De audiotijdlijn van dit boek heeft geen bekende duur.");
    jumpBackButton_->setToolTip(
        canJump ? QStringLiteral("Spring %1 terug (Alt+pijl links)").arg(amount) : disabledText);
    jumpForwardButton_->setToolTip(
        canJump ? QStringLiteral("Spring %1 vooruit (Alt+pijl rechts)").arg(amount) : disabledText);
    jumpBackButton_->setAccessibleDescription(jumpBackButton_->toolTip());
    jumpForwardButton_->setAccessibleDescription(jumpForwardButton_->toolTip());
}

void TransportBar::updateEnabledState()
{
    const bool hasBook = session_ && session_->book() != nullptr;
    const bool audio = hasBook && session_->hasPlayableAudio();
    const bool stopped = !session_ || session_->state() == PlaybackSession::State::Stopped;
    if (hasBook) {
        playPauseButton_->setEnabled(audio);
        playPauseButton_->setToolTip(audio ? QStringLiteral("Afspelen of pauzeren (spatiebalk)")
                                           : QStringLiteral("Dit boek bevat alleen tekst; er is geen audio om af te spelen."));
        stopButton_->setEnabled(audio && !stopped);
        speedCombo_->setEnabled(audio && session_->isSpeedAvailable());
        volumeSlider_->setEnabled(audio);
        muteButton_->setEnabled(audio);
        sleepCombo_->setEnabled(audio);
        skipButton_->setEnabled(audio);
        skipButton_->setToolTip(audio ? QStringLiteral("Sla niet-afspeelbare of ontbrekende passages over")
                                      : QStringLiteral("Geen audio beschikbaar om naar een volgende afspeelbare passage te gaan."));
        const bool canJump = audio && totalKnownDuration(session_->book()->timeline.phrases) > 0.0;
        jumpCombo_->setEnabled(canJump);
        jumpBackButton_->setEnabled(canJump);
        jumpForwardButton_->setEnabled(canJump);
        const bool hasPhrases = !session_->book()->timeline.phrases.isEmpty();
        prevButton_->setEnabled(hasPhrases);
        nextButton_->setEnabled(hasPhrases);
        bool hasHeading = false;
        for (const NavNode &n : session_->book()->navNodes) {
            if (n.isHeading() && n.local && n.phraseIndex >= 0) {
                hasHeading = true;
                break;
            }
        }
        prevHeadingButton_->setEnabled(hasHeading);
        nextHeadingButton_->setEnabled(hasHeading);
    } else {
        playPauseButton_->setEnabled(false);
        stopButton_->setEnabled(false);
        speedCombo_->setEnabled(false);
        volumeSlider_->setEnabled(false);
        muteButton_->setEnabled(false);
        sleepCombo_->setEnabled(false);
        skipButton_->setEnabled(false);
        jumpCombo_->setEnabled(false);
        jumpBackButton_->setEnabled(false);
        jumpForwardButton_->setEnabled(false);
        prevButton_->setEnabled(false);
        nextButton_->setEnabled(false);
        prevHeadingButton_->setEnabled(false);
        nextHeadingButton_->setEnabled(false);
    }
    positionSlider_->setEnabled(hasBook && !session_->book()->timeline.phrases.isEmpty());
    updateJumpControls();
}

void TransportBar::updatePlayButton()
{
    const bool playing = session_ && session_->state() == PlaybackSession::State::Playing;
    if (playing) {
        playPauseButton_->setText(QStringLiteral("Pauzeren"));
        playPauseButton_->setIcon(style()->standardIcon(QStyle::SP_MediaPause));
        playPauseButton_->setAccessibleName(QStringLiteral("Pauzeren"));
    } else {
        playPauseButton_->setText(QStringLiteral("Afspelen"));
        playPauseButton_->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
        playPauseButton_->setAccessibleName(QStringLiteral("Afspelen"));
    }
}

void TransportBar::updateTimeLabels()
{
    const double current = session_ ? session_->globalTime() : 0.0;
    const double total = session_ ? session_->totalTime() : 0.0;
    timeLabel_->setText(QStringLiteral("%1 / %2").arg(formatClock(current), formatClock(total, total >= 3600.0)));
}

void TransportBar::updatePositionDisplay()
{
    if (!session_)
        return;
    const double total = std::max(0.0, session_->totalTime());
    const double current = std::max(0.0, session_->globalTime());
    const auto clampSeconds = [](double value, bool roundUp) {
        if (!std::isfinite(value) || value <= 0.0)
            return 0;
        if (value >= 2000000000.0)
            return 2000000000;
        return static_cast<int>(roundUp ? std::ceil(value) : std::floor(value));
    };
    const int rangeMax = clampSeconds(total, true);
    updating_ = true;
    positionSlider_->setRange(0, rangeMax);
    positionSlider_->setValue(std::min(rangeMax, clampSeconds(current, false)));
    updating_ = false;
    updateTimeLabels();
}

void TransportBar::onStateChanged(PlaybackSession::State)
{
    updatePlayButton();
    updateEnabledState();
    updatePositionDisplay();
}

void TransportBar::onPositionChanged()
{
    updatePositionDisplay();
}

void TransportBar::onPhraseChanged(int)
{
    updatePositionDisplay();
}

void TransportBar::onSpeedChanged(double speed)
{
    QSignalBlocker b(speedCombo_);
    const int idx = speedCombo_->findData(speed);
    if (idx >= 0)
        speedCombo_->setCurrentIndex(idx);
}

void TransportBar::onSpeedAvailabilityChanged()
{
    refreshAll();
}

void TransportBar::onVolumeChanged(qreal volume)
{
    QSignalBlocker b(volumeSlider_);
    volumeSlider_->setValue(static_cast<int>(std::lround(volume * 100.0)));
}

void TransportBar::onMutedChanged(bool muted)
{
    QSignalBlocker b(muteButton_);
    muteButton_->setChecked(muted);
}

void TransportBar::onFinished()
{
    emit statusMessage(QStringLiteral("Einde van het boek bereikt."));
}

void TransportBar::syncSleepComboToSession()
{
    QSignalBlocker b(sleepCombo_);
    if (session_ && session_->sleepAfterCurrentPhrase()) {
        const int idx = sleepCombo_->findData(-2);
        if (idx >= 0)
            sleepCombo_->setCurrentIndex(idx);
        return;
    }
    const qint64 remaining = session_ ? session_->sleepTimerRemainingMs() : 0;
    if (remaining > 0) {
        const int currentData = sleepCombo_->currentData().toInt();
        if (currentData > 0 && static_cast<qint64>(currentData) * 1000 >= remaining)
            return;
        // Refresh occurred after the timer was set externally or the selection was reset:
        // pick the configured duration that is closest to (and not shorter than) the rest.
        int bestIndex = -1;
        qint64 bestDelta = -1;
        for (int i = 1; i < sleepCombo_->count(); ++i) {
            const int seconds = sleepCombo_->itemData(i).toInt();
            if (seconds <= 0)
                continue;
            const qint64 ms = static_cast<qint64>(seconds) * 1000;
            if (ms < remaining)
                continue;
            const qint64 delta = ms - remaining;
            if (bestIndex < 0 || delta < bestDelta) {
                bestIndex = i;
                bestDelta = delta;
            }
        }
        sleepCombo_->setCurrentIndex(bestIndex >= 0 ? bestIndex : sleepCombo_->count() - 1);
        return;
    }
    sleepCombo_->setCurrentIndex(0);
}

void TransportBar::updateSleepStatus()
{
    if (!sleepStatusLabel_ || !sleepCountdownTimer_)
        return;
    if (session_ && session_->sleepAfterCurrentPhrase()) {
        const QString text = QStringLiteral("stopt na deze passage");
        if (sleepStatusLabel_->text() != text)
            sleepStatusLabel_->setText(text);
        sleepStatusLabel_->setAccessibleDescription(QStringLiteral("Slaaptimer: %1").arg(text));
        if (!sleepCountdownTimer_->isActive())
            sleepCountdownTimer_->start();
        return;
    }
    if (session_ && session_->sleepTimerRemainingMs() > 0) {
        const qint64 remainingMs = session_->sleepTimerRemainingMs();
        const qint64 remainingSec = (remainingMs + 999) / 1000;
        const bool hours = remainingSec >= 3600;
        const QString text = QStringLiteral("nog %1")
                                 .arg(formatClock(static_cast<double>(remainingSec), hours));
        if (sleepStatusLabel_->text() != text)
            sleepStatusLabel_->setText(text);
        sleepStatusLabel_->setAccessibleDescription(QStringLiteral("Slaaptimer: %1").arg(text));
        if (!sleepCountdownTimer_->isActive())
            sleepCountdownTimer_->start();
        return;
    }
    sleepCountdownTimer_->stop();
    sleepStatusLabel_->clear();
    sleepStatusLabel_->setAccessibleDescription(QString());
}

void TransportBar::onSleepTimerTriggered()
{
    QSignalBlocker b(sleepCombo_);
    sleepCombo_->setCurrentIndex(0);
    if (sleepCountdownTimer_)
        sleepCountdownTimer_->stop();
    sleepStatusLabel_->clear();
    emit statusMessage(QStringLiteral("Slaaptimer: afspelen gepauzeerd."));
}

} // namespace daisy
