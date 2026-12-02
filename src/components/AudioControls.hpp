#pragma once

#include <obs.hpp>

#include <QTimer>
#include <QWidget>

#include <atomic>

class QLabel;
class QPushButton;
class QSlider;
class QToolButton;

/* Level meter for the soundboard: a single bar with the loudest channel. */
class AudioMeter : public QWidget {
	Q_OBJECT

public:
	explicit AudioMeter(QWidget *parent = nullptr);

	void setLevel(float peakDb);

protected:
	void paintEvent(QPaintEvent *event) override;
	QSize sizeHint() const override;

private:
	float level = -100.0f;
};

/* Volume, mute, monitoring, tracks and balance of the soundboard's (private)
 * player. A private source doesn't show up in the OBS audio mixer or in
 * Advanced Audio Properties, so these controls live in the dock. */
class AudioControls : public QWidget {
	Q_OBJECT

public:
	explicit AudioControls(QWidget *parent = nullptr);
	~AudioControls();

	void SetSource(obs_source_t *source);

private:
	OBSWeakSource weakSource;
	std::vector<OBSSignal> sigs;

	obs_fader_t *fader = nullptr;
	obs_volmeter_t *volmeter = nullptr;
	std::atomic<float> peak{-100.0f};
	QTimer meterTimer;

	QPushButton *mute = nullptr;
	QPushButton *monitor = nullptr;
	QSlider *slider = nullptr;
	QLabel *dbLabel = nullptr;
	AudioMeter *meter = nullptr;
	QToolButton *more = nullptr;

	void detach();
	void setVolumeLabel(float db);
	void showMenu();

private slots:
	void refresh();

private:
	static void setChecked(QPushButton *button, const char *cls, bool checked);
	static void onFaderChanged(void *data, float db);
	static void onLevels(void *data, const float magnitude[MAX_AUDIO_CHANNELS],
			     const float peak[MAX_AUDIO_CHANNELS], const float inputPeak[MAX_AUDIO_CHANNELS]);
};
