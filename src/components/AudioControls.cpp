#include "AudioControls.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <QWidgetAction>

#include <algorithm>
#include <cmath>

#define QTStr(str) QString(obs_module_text(str))
#define MainStr(str) QString(obs_frontend_get_locale_string(str))

namespace {
constexpr int FADER_STEPS = 1000;
constexpr float METER_MIN_DB = -60.0f;
constexpr int TRACK_COUNT = 6;
} // namespace

// ------------------------------------------------------------------------------------------------
// Meter

AudioMeter::AudioMeter(QWidget *parent) : QWidget(parent)
{
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize AudioMeter::sizeHint() const
{
	return {100, 4};
}

void AudioMeter::setLevel(float peakDb)
{
	if (std::abs(peakDb - level) < 0.1f)
		return;
	level = peakDb;
	update();
}

void AudioMeter::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	const QRect r = rect();
	p.fillRect(r, palette().color(QPalette::Base));

	auto x = [&](float db) {
		float t = (db - METER_MIN_DB) / -METER_MIN_DB;
		return r.left() + int(std::clamp(t, 0.0f, 1.0f) * r.width());
	};

	const int filled = x(level);
	const int warn = x(-20.0f);
	const int err = x(-9.0f);

	/* Same zones as the OBS mixer: green, yellow from -20 dB, red from -9 dB */
	p.fillRect(QRect(r.left(), r.top(), std::min(filled, warn) - r.left(), r.height()), QColor(0x4c, 0xff, 0x4c));
	if (filled > warn)
		p.fillRect(QRect(warn, r.top(), std::min(filled, err) - warn, r.height()), QColor(0xff, 0xff, 0x4c));
	if (filled > err)
		p.fillRect(QRect(err, r.top(), filled - err, r.height()), QColor(0xff, 0x4c, 0x4c));
}

// ------------------------------------------------------------------------------------------------
// Controls

AudioControls::AudioControls(QWidget *parent) : QWidget(parent)
{
	auto *layout = new QHBoxLayout(this);
	layout->setContentsMargins(4, 0, 4, 2);
	layout->setSpacing(4);

	mute = new QPushButton(this);
	mute->setCheckable(true);
	mute->setProperty("class", "btn-mute");
	mute->setToolTip(MainStr("Mute"));
	mute->setAccessibleName(MainStr("Mute"));

	monitor = new QPushButton(this);
	monitor->setCheckable(true);
	monitor->setProperty("class", "btn-monitor");
	monitor->setToolTip(QTStr("Audio.Monitor"));
	monitor->setAccessibleName(QTStr("Audio.Monitor"));

	auto *column = new QVBoxLayout();
	column->setContentsMargins(0, 0, 0, 0);
	column->setSpacing(1);
	slider = new QSlider(Qt::Horizontal, this);
	slider->setRange(0, FADER_STEPS);
	slider->setToolTip(QTStr("Volume"));
	slider->setAccessibleName(QTStr("Volume"));
	meter = new AudioMeter(this);
	column->addWidget(slider);
	column->addWidget(meter);

	dbLabel = new QLabel(this);
	dbLabel->setMinimumWidth(dbLabel->fontMetrics().horizontalAdvance("-00.0 dB"));
	dbLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

	more = new QToolButton(this);
	more->setProperty("class", "icon-dots-vert");
	more->setToolTip(QTStr("Audio.More"));
	more->setAccessibleName(QTStr("Audio.More"));

	layout->addWidget(mute);
	layout->addLayout(column, 1);
	layout->addWidget(dbLabel);
	layout->addWidget(monitor);
	layout->addWidget(more);

	connect(mute, &QPushButton::toggled, this, [this](bool on) {
		setChecked(mute, "btn-mute", on);
		OBSSourceAutoRelease s = obs_weak_source_get_source(weakSource);
		if (s && obs_source_muted(s) != on)
			obs_source_set_muted(s, on);
	});
	connect(monitor, &QPushButton::toggled, this, [this](bool on) {
		setChecked(monitor, "btn-monitor", on);
		OBSSourceAutoRelease s = obs_weak_source_get_source(weakSource);
		if (s && obs_source_get_monitoring_enabled(s) != on)
			obs_source_set_monitoring_enabled(s, on);
	});
	connect(slider, &QSlider::valueChanged, this, [this](int v) {
		if (fader)
			obs_fader_set_deflection(fader, float(v) / FADER_STEPS);
	});
	connect(more, &QToolButton::clicked, this, &AudioControls::showMenu);

	connect(&meterTimer, &QTimer::timeout, this, [this]() { meter->setLevel(peak.load()); });

	setEnabled(false);
}

AudioControls::~AudioControls()
{
	detach();
}

void AudioControls::setChecked(QPushButton *button, const char *cls, bool checked)
{
	/* The OBS themes style these buttons with a "checked" class, not with :checked */
	QString wanted = checked ? QString("%1 checked").arg(cls) : QString(cls);
	if (button->property("class").toString() == wanted)
		return;
	button->setProperty("class", wanted);
	button->style()->unpolish(button);
	button->style()->polish(button);
}

void AudioControls::detach()
{
	meterTimer.stop();
	sigs.clear();
	if (fader) {
		obs_fader_remove_callback(fader, onFaderChanged, this);
		obs_fader_destroy(fader);
		fader = nullptr;
	}
	if (volmeter) {
		obs_volmeter_remove_callback(volmeter, onLevels, this);
		obs_volmeter_destroy(volmeter);
		volmeter = nullptr;
	}
	weakSource = nullptr;
	peak = -100.0f;
	meter->setLevel(-100.0f);
}

void AudioControls::SetSource(obs_source_t *source)
{
	detach();
	setEnabled(source != nullptr);
	if (!source)
		return;

	weakSource = OBSGetWeakRef(source);

	fader = obs_fader_create(OBS_FADER_LOG);
	obs_fader_attach_source(fader, source);
	obs_fader_add_callback(fader, onFaderChanged, this);

	volmeter = obs_volmeter_create(OBS_FADER_LOG);
	obs_volmeter_attach_source(volmeter, source);
	obs_volmeter_add_callback(volmeter, onLevels, this);

	signal_handler_t *sh = obs_source_get_signal_handler(source);
	auto update = [](void *data, calldata_t *) {
		QMetaObject::invokeMethod(static_cast<AudioControls *>(data), "refresh", Qt::QueuedConnection);
	};
	sigs.emplace_back(sh, "mute", update, this);
	sigs.emplace_back(sh, "audio_monitoring", update, this);

	meterTimer.start(33);
	refresh();
}

void AudioControls::refresh()
{
	OBSSourceAutoRelease s = obs_weak_source_get_source(weakSource);
	if (!s)
		return;

	QSignalBlocker b1(mute), b2(monitor), b3(slider);
	mute->setChecked(obs_source_muted(s));
	setChecked(mute, "btn-mute", mute->isChecked());
	monitor->setChecked(obs_source_get_monitoring_enabled(s));
	setChecked(monitor, "btn-monitor", monitor->isChecked());
	if (fader) {
		slider->setValue(int(std::lround(obs_fader_get_deflection(fader) * FADER_STEPS)));
		setVolumeLabel(obs_fader_get_db(fader));
	}
}

void AudioControls::setVolumeLabel(float db)
{
	dbLabel->setText(std::isinf(db) || db < -96.0f ? QStringLiteral("-inf dB")
						       : QString::number(db, 'f', 1) + " dB");
}

void AudioControls::onFaderChanged(void *data, float db)
{
	auto *self = static_cast<AudioControls *>(data);
	QMetaObject::invokeMethod(
		self,
		[self, db]() {
			if (!self->fader)
				return;
			QSignalBlocker b(self->slider);
			self->slider->setValue(int(std::lround(obs_fader_get_deflection(self->fader) * FADER_STEPS)));
			self->setVolumeLabel(db);
		},
		Qt::QueuedConnection);
}

void AudioControls::onLevels(void *data, const float[MAX_AUDIO_CHANNELS], const float peak[MAX_AUDIO_CHANNELS],
			     const float[MAX_AUDIO_CHANNELS])
{
	/* Audio thread: just keep the loudest channel; the timer paints it */
	auto *self = static_cast<AudioControls *>(data);
	float loudest = -100.0f;
	for (int i = 0; i < MAX_AUDIO_CHANNELS; i++)
		if (!std::isnan(peak[i]) && peak[i] > loudest)
			loudest = peak[i];

	/* Fall slowly, like the mixer meter */
	float shown = self->peak.load();
	self->peak.store(loudest >= shown ? loudest : std::max(loudest, shown - 0.75f));
}

void AudioControls::showMenu()
{
	OBSSourceAutoRelease s = obs_weak_source_get_source(weakSource);
	if (!s)
		return;
	obs_source_t *source = s.Get();

	QMenu menu(this);

	/* Tracks */
	menu.addSection(QTStr("Audio.Tracks"));
	uint32_t mixers = obs_source_get_audio_mixers(source);
	for (int i = 0; i < TRACK_COUNT; i++) {
		QAction *a = menu.addAction(QTStr("Audio.Track").arg(i + 1));
		a->setCheckable(true);
		a->setChecked(mixers & (1u << i));
		connect(a, &QAction::toggled, this, [this, i](bool on) {
			OBSSourceAutoRelease src = obs_weak_source_get_source(weakSource);
			if (!src)
				return;
			uint32_t m = obs_source_get_audio_mixers(src);
			obs_source_set_audio_mixers(src, on ? (m | (1u << i)) : (m & ~(1u << i)));
		});
	}

	/* Balance */
	menu.addSection(QTStr("Audio.Balance"));
	auto *balanceWidget = new QWidget(&menu);
	auto *balanceLayout = new QHBoxLayout(balanceWidget);
	balanceLayout->setContentsMargins(8, 2, 8, 2);
	auto *left = new QLabel(QTStr("Audio.Balance.Left"), balanceWidget);
	auto *balance = new QSlider(Qt::Horizontal, balanceWidget);
	auto *right = new QLabel(QTStr("Audio.Balance.Right"), balanceWidget);
	balance->setRange(0, 100);
	balance->setMinimumWidth(120);
	balance->setValue(int(std::lround(obs_source_get_balance_value(source) * 100.0f)));
	balance->setAccessibleName(QTStr("Audio.Balance"));
	balanceLayout->addWidget(left);
	balanceLayout->addWidget(balance, 1);
	balanceLayout->addWidget(right);
	auto *balanceAction = new QWidgetAction(&menu);
	balanceAction->setDefaultWidget(balanceWidget);
	menu.addAction(balanceAction);
	connect(balance, &QSlider::valueChanged, this, [this](int v) {
		OBSSourceAutoRelease src = obs_weak_source_get_source(weakSource);
		if (src)
			obs_source_set_balance_value(src, float(v) / 100.0f);
	});
	menu.addAction(QTStr("Audio.Balance.Center"), this, [this, balance]() { balance->setValue(50); });

	menu.addSeparator();
	menu.addAction(MainStr("Basic.Filters"), this, [this]() {
		OBSSourceAutoRelease src = obs_weak_source_get_source(weakSource);
		if (src)
			obs_frontend_open_source_filters(src);
	});

	menu.exec(more->mapToGlobal(QPoint(0, more->height())));
}

#include "moc_AudioControls.cpp"
