#pragma once

#include "playback/playback_session.h"

#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QToolButton>
#include <QWidget>

class QTimer;

namespace daisy {

class TransportBar : public QWidget {
    Q_OBJECT
public:
    explicit TransportBar(QWidget *parent = nullptr);
    void setSession(PlaybackSession *session);
    void refreshAll();

signals:
    void statusMessage(const QString &message);

private slots:
    void onStateChanged(PlaybackSession::State state);
    void onPositionChanged();
    void onPhraseChanged(int phraseIndex);
    void onSpeedChanged(double speed);
    void onSpeedAvailabilityChanged();
    void onVolumeChanged(qreal volume);
    void onMutedChanged(bool muted);
    void onFinished();
    void onSleepTimerTriggered();
    void updateSleepStatus();

private:
    void updatePositionDisplay();
    void updatePlayButton();
    void updateEnabledState();
    void updateTimeLabels();
    void syncSleepComboToSession();

    PlaybackSession *session_ = nullptr;
    QPushButton *prevButton_ = nullptr;
    QPushButton *playPauseButton_ = nullptr;
    QPushButton *stopButton_ = nullptr;
    QPushButton *nextButton_ = nullptr;
    QPushButton *skipButton_ = nullptr;
    QPushButton *prevHeadingButton_ = nullptr;
    QPushButton *nextHeadingButton_ = nullptr;
    QLabel *timeLabel_ = nullptr;
    QSlider *positionSlider_ = nullptr;
    QComboBox *speedCombo_ = nullptr;
    QSlider *volumeSlider_ = nullptr;
    QToolButton *muteButton_ = nullptr;
    QComboBox *sleepCombo_ = nullptr;
    QLabel *sleepStatusLabel_ = nullptr;
    QTimer *sleepCountdownTimer_ = nullptr;
    bool updating_ = false;
};

} // namespace daisy
