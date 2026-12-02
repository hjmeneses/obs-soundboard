#include "Soundboard.hpp"
#include "ui_Soundboard.h"

#include <obs-frontend-api.h>
#include <obs-hotkey.h>
#include <obs-module.h>
#include <util/platform.h>
#include <util/util.hpp>

#include "plugin-support.h"

#include "components/SceneTree.hpp"
#include "components/MediaControls.hpp"
#include "components/AudioControls.hpp"
#include "dialogs/MediaEdit.hpp"
#include "models/MediaData.hpp"
#include "audio/SoundGain.hpp"
#include "utils/ReopenPath.hpp"

#include <QAction>
#include <QTimer>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QObject>

#include "moc_Soundboard.cpp"

#define QT_UTF8(str) QString::fromUtf8(str, -1)
#define QT_TO_UTF8(str) str.toUtf8().constData()
#define QTStr(str) QString(obs_module_text(str))
#define MainStr(str) QString(obs_frontend_get_locale_string(str))

namespace {
QString getDefaultString(QString name = "")
{
	if (name.isEmpty())
		name = QTStr("Sound");

	if (!MediaObj::findByName(name))
		return name;

	int i = 2;

	for (;;) {
		QString out = name + " " + QString::number(i);

		if (!MediaObj::findByName(out))
			return out;

		i++;
	}
}

void onSave(obs_data_t *saveData, bool saving, void *data)
{
	Soundboard *sb = static_cast<Soundboard *>(data);

	if (saving)
		sb->save(saveData);
	else
		sb->load(saveData);
}

void onEvent(enum obs_frontend_event event, void *data)
{
	static_cast<Soundboard *>(data)->onFrontendEvent(event);
}

/* The players are only started from the dock. With the Media Source default
 * (restart when activated) anything that activates the source again, such as
 * a scene switch, replays the last sound, and the restarted audio arrives
 * with an old timestamp, so OBS maxes out its audio buffering. */
void setPlayerSettings(obs_data_t *settings)
{
	obs_data_set_bool(settings, "restart_on_activate", false);
	obs_data_set_bool(settings, "close_when_inactive", false);
}

/* Output channels: the main player uses 63, the overlap voices the ones below */
constexpr uint32_t MAIN_CHANNEL = 63;
constexpr uint32_t VOICE_COUNT = 4;
constexpr uint32_t FIRST_VOICE_CHANNEL = MAIN_CHANNEL - VOICE_COUNT;
} // namespace

void Soundboard::onFrontendEvent(enum obs_frontend_event event)
{
	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		createSource();
		hookTransitions();
		/* Loading a collection sets its scene: that is not a scene change to react to */
		QTimer::singleShot(1500, this, [this]() { triggersArmed = true; });
		break;
	case OBS_FRONTEND_EVENT_TRANSITION_LIST_CHANGED:
		hookTransitions();
		break;
	case OBS_FRONTEND_EVENT_SCENE_CHANGED: {
		OBSSourceAutoRelease scene = obs_frontend_get_current_scene();
		if (scene)
			playTriggered(TRIGGER_SCENE, QT_UTF8(obs_source_get_name(scene)));
		break;
	}
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
		triggersArmed = false;
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
		triggersArmed = false;
		transitionSignals.clear();
		clear();
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		transitionSignals.clear();
		releaseVoices();
		break;
	default:
		break;
	};
}

Soundboard::Soundboard(QWidget *parent) : QWidget(parent), ui(new Ui_Soundboard)
{
	ui->setupUi(this);
	ui->list->SetGridMode(true);

	for (QAction *x : ui->toolbar->actions()) {
		QWidget *temp = ui->toolbar->widgetForAction(x);

		for (QByteArray &y : x->dynamicPropertyNames()) {
			temp->setProperty(y, x->property(y));
		}
	}

	obs_frontend_add_event_callback(onEvent, this);
	obs_frontend_add_save_callback(onSave, this);

	ui->list->setItemDelegate(new MediaRenameDelegate(ui->list));

	renameMedia = new QAction(MainStr("Rename"), this);
	renameMedia->setShortcutContext(Qt::WidgetWithChildrenShortcut);
	connect(renameMedia, &QAction::triggered, this, &Soundboard::editMediaName);

#ifdef __APPLE__
	renameMedia->setShortcut({Qt::Key_Return});
#else
	renameMedia->setShortcut({Qt::Key_F2});
#endif

	addAction(renameMedia);

	connect(ui->list->itemDelegate(), &QAbstractItemDelegate::closeEditor, this, &Soundboard::mediaNameEdited);

	stopAllHotkey = obs_hotkey_register_frontend(
		"Soundboard.StopAll", obs_module_text("StopAllHotkey"),
		[](void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				QMetaObject::invokeMethod(static_cast<Soundboard *>(data), "stopAll",
							  Qt::QueuedConnection);
		},
		this);

	/* The player is a private source, so it isn't in the OBS mixer: its volume,
	 * mute, monitoring, tracks and balance are controlled from the dock */
	audioControls = new AudioControls(this);
	if (auto *box = qobject_cast<QBoxLayout *>(ui->mediaControls->parentWidget()->layout()))
		box->insertWidget(box->indexOf(ui->mediaControls) + 1, audioControls);

	muteHotkeys = obs_hotkey_pair_register_frontend(
		"Soundboard.Mute", obs_module_text("MuteHotkey"), "Soundboard.Unmute", obs_module_text("UnmuteHotkey"),
		[](void *data, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed) {
			obs_source_t *s = static_cast<Soundboard *>(data)->source;
			if (!pressed || !s || obs_source_muted(s))
				return false;
			obs_source_set_muted(s, true);
			return true;
		},
		[](void *data, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed) {
			obs_source_t *s = static_cast<Soundboard *>(data)->source;
			if (!pressed || !s || !obs_source_muted(s))
				return false;
			obs_source_set_muted(s, false);
			return true;
		},
		this, this);

	monitorHotkeys = obs_hotkey_pair_register_frontend(
		"Soundboard.MonitorOn", obs_module_text("MonitorOnHotkey"), "Soundboard.MonitorOff",
		obs_module_text("MonitorOffHotkey"),
		[](void *data, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed) {
			obs_source_t *s = static_cast<Soundboard *>(data)->source;
			if (!pressed || !s || obs_source_get_monitoring_enabled(s))
				return false;
			obs_source_set_monitoring_enabled(s, true);
			return true;
		},
		[](void *data, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed) {
			obs_source_t *s = static_cast<Soundboard *>(data)->source;
			if (!pressed || !s || !obs_source_get_monitoring_enabled(s))
				return false;
			obs_source_set_monitoring_enabled(s, false);
			return true;
		},
		this, this);

	voices.resize(VOICE_COUNT);
}

Soundboard::~Soundboard()
{
	obs_frontend_remove_event_callback(onEvent, this);
	obs_frontend_remove_save_callback(onSave, this);
	obs_hotkey_unregister(stopAllHotkey);
	obs_hotkey_pair_unregister(muteHotkeys);
	obs_hotkey_pair_unregister(monitorHotkeys);
}

MediaObj *Soundboard::getCurrentMediaObj()
{
	QListWidgetItem *item = ui->list->currentItem();

	if (!item)
		return nullptr;

	QString uuid = item->data(Qt::UserRole).toString();
	return MediaObj::findByUUID(uuid);
}

QListWidgetItem *Soundboard::findItem(MediaObj *obj)
{
	for (int i = 0; i < ui->list->count(); i++) {
		QListWidgetItem *item = ui->list->item(i);
		QString uuid = item->data(Qt::UserRole).toString();

		if (uuid == obj->getUUID())
			return item;
	}

	return nullptr;
}

void Soundboard::createSource()
{
	if (obs_obj_invalid(source)) {
		OBSDataAutoRelease settings = obs_data_create();
		setPlayerSettings(settings);
		source = obs_source_create_private("ffmpeg_source", obs_module_text("Soundboard"), settings);

		ui->mediaControls->SetSource(source.Get());
		audioControls->SetSource(source.Get());
	}

	obs_set_output_source(MAIN_CHANNEL, source);
	if (!source)
		return;

	/* Per-sound volume and fades go through our own filter, so the mixer
	 * fader stays the master volume of the soundboard */
	SoundGainGet(source);

	/* Voices follow the main source's fader and mute */
	mainSignals.clear();
	signal_handler_t *sh = obs_source_get_signal_handler(source);
	auto follow = [](void *data, calldata_t *) {
		QMetaObject::invokeMethod(static_cast<Soundboard *>(data),
					  [sb = static_cast<Soundboard *>(data)]() { sb->syncVoices(); });
	};
	mainSignals.emplace_back(sh, "volume", follow, this);
	mainSignals.emplace_back(sh, "mute", follow, this);
	mainSignals.emplace_back(sh, "audio_monitoring", follow, this);
	mainSignals.emplace_back(sh, "audio_mixers", follow, this);
	mainSignals.emplace_back(sh, "audio_balance", follow, this);
}

// ------------------------------------------------------------------------------------------------
// Overlap voices

void Soundboard::syncVoice(Voice &v)
{
	if (!v.source || !source)
		return;

	obs_source_set_volume(v.source, obs_source_get_volume(source));
	obs_source_set_muted(v.source, obs_source_muted(source));
	obs_source_set_monitoring_enabled(v.source, obs_source_get_monitoring_enabled(source));
	obs_source_set_audio_mixers(v.source, obs_source_get_audio_mixers(source));
	obs_source_set_balance_value(v.source, obs_source_get_balance_value(source));

	/* Same filters as the main source (a limiter, for example), copied only
	 * when they change */
	struct Collect {
		QString sig;
		std::vector<obs_source_t *> filters;
	} c;
	obs_source_enum_filters(
		source,
		[](obs_source_t *, obs_source_t *f, void *p) {
			Collect *c = static_cast<Collect *>(p);
			if (strcmp(obs_source_get_unversioned_id(f), SOUND_GAIN_FILTER_ID) == 0)
				return;
			OBSDataAutoRelease s = obs_source_get_settings(f);
			c->sig += QT_UTF8(obs_source_get_unversioned_id(f)) + (obs_source_enabled(f) ? "+" : "-") +
				  QT_UTF8(obs_data_get_json(s)) + "|";
			c->filters.push_back(f);
		},
		&c);

	if (c.sig == v.filterSig)
		return;
	v.filterSig = c.sig;

	std::vector<obs_source_t *> old;
	obs_source_enum_filters(
		v.source,
		[](obs_source_t *, obs_source_t *f, void *p) {
			if (strcmp(obs_source_get_unversioned_id(f), SOUND_GAIN_FILTER_ID) != 0)
				static_cast<std::vector<obs_source_t *> *>(p)->push_back(f);
		},
		&old);
	for (obs_source_t *f : old)
		obs_source_filter_remove(v.source, f);

	SoundGainGet(v.source);
	for (obs_source_t *f : c.filters) {
		OBSDataAutoRelease s = obs_source_get_settings(f);
		OBSSourceAutoRelease dup = obs_source_create_private(obs_source_get_id(f), obs_source_get_name(f), s);
		if (!dup)
			continue;
		obs_source_set_enabled(dup, obs_source_enabled(f));
		obs_source_filter_add(v.source, dup);
	}
}

void Soundboard::syncVoices()
{
	for (Voice &v : voices)
		syncVoice(v);
}

void Soundboard::releaseVoices()
{
	for (uint32_t i = 0; i < voices.size(); i++) {
		if (voices[i].source)
			obs_set_output_source(FIRST_VOICE_CHANNEL + i, nullptr);
		voices[i] = Voice();
	}
}

void Soundboard::playOnVoice(MediaObj *obj)
{
	/* A free voice; if all are busy, the one that started first */
	uint32_t pick = 0;
	uint64_t oldest = UINT64_MAX;
	for (uint32_t i = 0; i < voices.size(); i++) {
		Voice &v = voices[i];
		if (!v.source) {
			pick = i;
			break;
		}
		obs_media_state st = obs_source_media_get_state(v.source);
		if (st != OBS_MEDIA_STATE_PLAYING && st != OBS_MEDIA_STATE_PAUSED && st != OBS_MEDIA_STATE_OPENING &&
		    st != OBS_MEDIA_STATE_BUFFERING) {
			pick = i;
			break;
		}
		if (v.started < oldest) {
			oldest = v.started;
			pick = i;
		}
	}

	Voice &v = voices[pick];
	if (!v.source) {
		QString name = QTStr("Soundboard") + " " + QString::number(pick + 2);
		v.source = obs_source_create_private("ffmpeg_source", QT_TO_UTF8(name), nullptr);
		if (!v.source)
			return;
		obs_set_output_source(FIRST_VOICE_CHANNEL + pick, v.source);
	}

	syncVoice(v);
	SoundGainSet(v.source, obj->getVolume());
	v.started = os_gettime_ns();

	v.path = PathToOpen(obj->getPath(), v.path);

	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_bool(settings, "is_local_file", true);
	obs_data_set_string(settings, "local_file", QT_TO_UTF8(v.path));
	obs_data_set_bool(settings, "looping", obj->loopEnabled());
	setPlayerSettings(settings);
	obs_source_update(v.source, settings);
}

// ------------------------------------------------------------------------------------------------
// Stop all

void Soundboard::stopAll()
{
	std::vector<obs_source_t *> players;
	if (source)
		players.push_back(source);
	for (Voice &v : voices)
		if (v.source)
			players.push_back(v.source);

	auto stopNow = [this]() {
		if (source)
			obs_source_media_stop(source);
		for (Voice &v : voices)
			if (v.source)
				obs_source_media_stop(v.source);
	};

	if (stopFadeMs == 0) {
		stopNow();
		return;
	}

	for (obs_source_t *p : players)
		SoundGainSet(p, 0.0f, stopFadeMs);

	/* A sound started during the fade cancels the stop */
	uint64_t gen = playGeneration;
	QTimer::singleShot(stopFadeMs + 30, this, [this, gen, stopNow]() {
		if (gen == playGeneration)
			stopNow();
	});
}

// ------------------------------------------------------------------------------------------------
// Triggers

void Soundboard::onTransitionStart(void *data, calldata_t *cd)
{
	obs_source_t *t = static_cast<obs_source_t *>(calldata_ptr(cd, "source"));
	if (!t)
		return;
	QString name = QT_UTF8(obs_source_get_name(t));
	Soundboard *sb = static_cast<Soundboard *>(data);
	QMetaObject::invokeMethod(sb, [sb, name]() { sb->playTriggered(TRIGGER_TRANSITION, name); });
}

void Soundboard::hookTransitions()
{
	transitionSignals.clear();
	struct obs_frontend_source_list list = {};
	obs_frontend_get_transitions(&list);
	for (size_t i = 0; i < list.sources.num; i++) {
		signal_handler_t *sh = obs_source_get_signal_handler(list.sources.array[i]);
		transitionSignals.emplace_back(sh, "transition_start", onTransitionStart, this);
	}
	obs_frontend_source_list_free(&list);
}

void Soundboard::playTriggered(int type, const QString &name)
{
	if (!triggersArmed)
		return;
	for (MediaObj *obj : MediaObj::all())
		if (obj->getTriggerType() == type && obj->getTriggerName() == name)
			play(obj);
}

OBSDataArray Soundboard::saveMedia()
{
	OBSDataArrayAutoRelease array = obs_data_array_create();

	for (int i = 0; i < ui->list->count(); i++) {
		QListWidgetItem *item = ui->list->item(i);
		QString uuid = item->data(Qt::UserRole).toString();

		MediaObj *obj = MediaObj::findByUUID(uuid);

		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_string(settings, "name", QT_TO_UTF8(obj->getName()));
		obs_data_set_string(settings, "path", QT_TO_UTF8(obj->getPath()));
		obs_data_set_bool(settings, "loop", obj->loopEnabled());
		obs_data_set_double(settings, "volume", (double)obj->getVolume());
		obs_data_set_bool(settings, "overlap", obj->overlapEnabled());
		obs_data_set_int(settings, "trigger_type", obj->getTriggerType());
		obs_data_set_string(settings, "trigger_name", QT_TO_UTF8(obj->getTriggerName()));

		OBSDataArrayAutoRelease hotkeyArray = obs_hotkey_save(obj->getHotkey());
		obs_data_set_array(settings, "sound_hotkey", hotkeyArray);

		obs_data_array_push_back(array, settings);
	};

	return array.Get();
}

void Soundboard::loadMedia(OBSDataArray array)
{
	for (size_t i = 0; i < obs_data_array_count(array); i++) {
		OBSDataAutoRelease settings = obs_data_array_item(array, i);

		obs_data_set_default_string(settings, "name", obs_module_text("Sound"));
		obs_data_set_default_double(settings, "volume", 1.0);

		QString name = obs_data_get_string(settings, "name");
		QString path = obs_data_get_string(settings, "path");
		bool loop = obs_data_get_bool(settings, "loop");
		float volume = (float)obs_data_get_double(settings, "volume");

		OBSDataArrayAutoRelease hotkeyArray = obs_data_get_array(settings, "sound_hotkey");

		MediaObj *obj = add(name, path);
		obs_hotkey_load(obj->getHotkey(), hotkeyArray);
		obj->setLoopEnabled(loop);
		obj->setVolume(volume);
		obj->setOverlap(obs_data_get_bool(settings, "overlap"));
		obj->setTrigger((int)obs_data_get_int(settings, "trigger_type"),
				QT_UTF8(obs_data_get_string(settings, "trigger_name")));
	}
}

void Soundboard::save(OBSData saveData)
{
	QMainWindow *window = (QMainWindow *)obs_frontend_get_main_window();
	QDockWidget *dock = static_cast<QDockWidget *>(parent());

	OBSDataArray array = saveMedia();
	obs_data_set_array(saveData, "soundboard_array", array);

	if (!obs_obj_invalid(source)) {
		OBSDataAutoRelease sourceData = obs_save_source(source);
		obs_data_set_obj(saveData, "soundboard_source", sourceData);
	}

	obs_data_set_bool(saveData, "dock_visible", dock->isVisible());
	obs_data_set_bool(saveData, "dock_floating", dock->isFloating());
	obs_data_set_string(saveData, "dock_geometry", dock->saveGeometry().toBase64().constData());
	obs_data_set_int(saveData, "dock_area", window->dockWidgetArea(dock));
	obs_data_set_bool(saveData, "grid_mode", ui->list->GetGridMode());

	MediaObj *obj = getCurrentMediaObj();

	if (obj)
		obs_data_set_string(saveData, "current_sound", QT_TO_UTF8(obj->getName()));

	obs_data_set_bool(saveData, "use_countdown", ui->mediaControls->countDownTimer);
	obs_data_set_int(saveData, "stop_fade_ms", stopFadeMs);

	OBSDataArrayAutoRelease stopKeys = obs_hotkey_save(stopAllHotkey);
	obs_data_set_array(saveData, "stop_all_hotkey", stopKeys);

	obs_data_array_t *on = nullptr, *off = nullptr;
	obs_hotkey_pair_save(muteHotkeys, &on, &off);
	obs_data_set_array(saveData, "audio_mute_hotkey", on);
	obs_data_set_array(saveData, "audio_unmute_hotkey", off);
	obs_data_array_release(on);
	obs_data_array_release(off);

	on = off = nullptr;
	obs_hotkey_pair_save(monitorHotkeys, &on, &off);
	obs_data_set_array(saveData, "monitor_on_hotkey", on);
	obs_data_set_array(saveData, "monitor_off_hotkey", off);
	obs_data_array_release(on);
	obs_data_array_release(off);
}

void Soundboard::loadSource(OBSData saveData)
{
	OBSDataAutoRelease sourceData = obs_data_get_obj(saveData, "soundboard_source");

	if (sourceData) {
		OBSDataAutoRelease settings = obs_data_create();
		setPlayerSettings(settings);
		obs_data_set_obj(sourceData, "settings", settings);
		/* Private: OBS doesn't save it in the scene collection (we do, here) and
		 * it isn't listed with the user's sources. Older versions saved the same
		 * data for a public source, so it loads as is (volume, mute, monitoring,
		 * tracks, balance and filters). */
		source = obs_load_private_source(sourceData);

		if (obs_obj_invalid(source))
			return;

		ui->mediaControls->SetSource(source.Get());
		audioControls->SetSource(source.Get());
	}
}

void Soundboard::load(OBSData saveData)
{
	QMainWindow *window = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	QDockWidget *dock = window->findChild<QDockWidget *>("SoundboardDock");

	loadSource(saveData);

	OBSDataArrayAutoRelease array = obs_data_get_array(saveData, "soundboard_array");
	loadMedia(array.Get());

	const char *geometry = obs_data_get_string(saveData, "dock_geometry");
	const auto dockArea = static_cast<Qt::DockWidgetArea>(obs_data_get_int(saveData, "dock_area"));

	obs_data_set_default_bool(saveData, "dock_floating", true);
	bool floating = obs_data_get_bool(saveData, "dock_floating");

	/* The dock is registered with obs_frontend_add_dock_by_id, so OBS has
	 * already restored its position and size from its own dock state by the
	 * time the scene collection is loaded. Only place the dock ourselves when
	 * it is floating (the saved geometry is only meaningful then) or when OBS
	 * did not dock it. Calling addDockWidget on a dock that is already docked
	 * moves it to the end of the area (bottom right) and resets its size. */
	if (floating) {
		if (!dock->isFloating())
			dock->setFloating(true);
		if (geometry && *geometry)
			dock->restoreGeometry(QByteArray::fromBase64(QByteArray(geometry)));
	} else if (dock->isFloating()) {
		if (dockArea)
			window->addDockWidget(dockArea, dock);
		dock->setFloating(false);
	}

	bool visible = obs_data_get_bool(saveData, "dock_visible");
	dock->setVisible(visible);

	obs_data_set_default_bool(saveData, "grid_mode", true);
	bool grid = obs_data_get_bool(saveData, "grid_mode");
	ui->list->SetGridMode(grid);

	QString lastSound = obs_data_get_string(saveData, "current_sound");

	if (!lastSound.isEmpty()) {
		MediaObj *obj = MediaObj::findByName(lastSound);
		QListWidgetItem *item = findItem(obj);

		if (item)
			ui->list->setCurrentItem(item);
		else
			ui->list->setCurrentRow(0);
	} else {
		ui->list->setCurrentRow(0);
	}

	bool countdown = obs_data_get_bool(saveData, "use_countdown");
	ui->mediaControls->countDownTimer = countdown;

	obs_data_set_default_int(saveData, "stop_fade_ms", 300);
	stopFadeMs = (uint32_t)obs_data_get_int(saveData, "stop_fade_ms");

	OBSDataArrayAutoRelease stopKeys = obs_data_get_array(saveData, "stop_all_hotkey");
	obs_hotkey_load(stopAllHotkey, stopKeys);

	/* Mute and monitoring hotkeys used to belong to the public source; take
	 * them from there the first time */
	OBSDataAutoRelease sourceData = obs_data_get_obj(saveData, "soundboard_source");
	OBSDataAutoRelease oldKeys = sourceData ? obs_data_get_obj(sourceData, "hotkeys") : nullptr;
	auto loadPair = [&](obs_hotkey_pair_id id, const char *on, const char *off, const char *oldOn,
			    const char *oldOff) {
		bool saved = obs_data_has_user_value(saveData, on);
		OBSDataArrayAutoRelease a = saved ? obs_data_get_array(saveData, on)
						  : (oldKeys ? obs_data_get_array(oldKeys, oldOn) : nullptr);
		OBSDataArrayAutoRelease b = saved ? obs_data_get_array(saveData, off)
						  : (oldKeys ? obs_data_get_array(oldKeys, oldOff) : nullptr);
		obs_hotkey_pair_load(id, a, b);
	};
	loadPair(muteHotkeys, "audio_mute_hotkey", "audio_unmute_hotkey", "libobs.mute", "libobs.unmute");
	loadPair(monitorHotkeys, "monitor_on_hotkey", "monitor_off_hotkey", "libobs.monitor-on", "libobs.monitor-off");
}

void Soundboard::clear()
{
	ui->mediaControls->countDownTimer = false;
	ui->mediaControls->SetSource(nullptr);
	audioControls->SetSource(nullptr);
	mainSignals.clear();
	releaseVoices();
	source = nullptr;

	for (int i = 0; i < ui->list->count(); i++) {
		QListWidgetItem *item = ui->list->item(i);
		QString uuid = item->data(Qt::UserRole).toString();

		MediaObj *obj = MediaObj::findByUUID(uuid);
		delete obj;
		obj = nullptr;
	}

	ui->list->clear();

	updateActions();
}

void Soundboard::play(MediaObj *obj)
{
	if (!obj)
		return;

	playGeneration++;

	if (obj->overlapEnabled()) {
		playOnVoice(obj);
		return;
	}

	if (!source)
		return;

	SoundGainSet(source, obj->getVolume());

	OBSDataAutoRelease current = obs_source_get_settings(source);
	QString path = PathToOpen(obj->getPath(), obs_data_get_string(current, "local_file"));

	QListWidgetItem *item = findItem(obj);

	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_bool(settings, "looping", obj->loopEnabled());
	obs_data_set_string(settings, "local_file", QT_TO_UTF8(path));
	obs_data_set_bool(settings, "is_local_file", true);
	setPlayerSettings(settings);
	obs_source_update(source, settings);

	ui->list->setCurrentItem(item);
}

void Soundboard::itemRenamed(MediaObj *obj)
{
	QListWidgetItem *item = findItem(obj);

	if (item)
		item->setText(obj->getName());
}

MediaObj *Soundboard::add(const QString &name_, const QString &path)
{
	QString name = getDefaultString(name_);

	MediaObj *obj = new MediaObj(name, path);

	QListWidgetItem *item = new QListWidgetItem(name);
	item->setData(Qt::UserRole, obj->getUUID());
	ui->list->addItem(item);
	ui->list->setCurrentItem(item);

	connect(obj, &MediaObj::hotkeyPressed, this, &Soundboard::play);
	connect(obj, &MediaObj::renamed, this, &Soundboard::itemRenamed);

	updateActions();

	return obj;
}

void Soundboard::on_actionAdd_triggered()
{
	MediaEdit edit(this);

	auto added = [&, this]() {
		QString name = edit.getName();
		QString path = edit.getPath();
		bool loop = edit.loopChecked();

		MediaObj *obj = add(name, path);
		obj->setLoopEnabled(loop);
		obj->setVolume(edit.getVolume());
		obj->setOverlap(edit.overlapChecked());
		obj->setTrigger(edit.getTriggerType(), edit.getTriggerName());
	};

	connect(&edit, &QDialog::accepted, this, added);

	edit.setName(getDefaultString());
	edit.exec();
}

void Soundboard::on_actionEdit_triggered()
{
	MediaObj *obj = getCurrentMediaObj();

	if (!obj)
		return;

	MediaEdit edit(this);

	auto edited = [&]() {
		QString name = edit.getName();
		QString path = edit.getPath();
		bool loop = edit.loopChecked();

		obj->setName(name);
		obj->setPath(path);
		obj->setLoopEnabled(loop);
		obj->setVolume(edit.getVolume());
		obj->setOverlap(edit.overlapChecked());
		obj->setTrigger(edit.getTriggerType(), edit.getTriggerName());
	};

	connect(&edit, &QDialog::accepted, this, edited);

	edit.setName(obj->getName());
	edit.setPath(obj->getPath());
	edit.setLoopChecked(obj->loopEnabled());
	edit.setVolume(obj->getVolume());
	edit.setOverlapChecked(obj->overlapEnabled());
	edit.setTrigger(obj->getTriggerType(), obj->getTriggerName());
	edit.exec();
}

void Soundboard::on_list_itemClicked()
{
	play(getCurrentMediaObj());
}

void Soundboard::updateActions()
{
	bool enable = ui->list->count() > 0;

	if (actionsEnabled == enable)
		return;

	ui->actionRemove->setEnabled(enable);
	ui->actionEdit->setEnabled(enable);

	for (QAction *action : ui->toolbar->actions()) {
		QWidget *widget = ui->toolbar->widgetForAction(action);

		if (!widget)
			continue;

		widget->style()->unpolish(widget);
		widget->style()->polish(widget);
	}

	actionsEnabled = enable;
}

void Soundboard::on_actionRemove_triggered()
{
	MediaObj *obj = getCurrentMediaObj();

	if (!obj)
		return;

	QString name = obj->getName();

	QMessageBox::StandardButton reply = QMessageBox::question(this, MainStr("ConfirmRemove.Title"),
								  MainStr("ConfirmRemove.Text").arg(name),
								  QMessageBox::Yes | QMessageBox::No);

	if (reply == QMessageBox::No)
		return;

	QListWidgetItem *item = findItem(obj);
	delete ui->list->takeItem(ui->list->row(item));
	obj->deleteLater();

	updateActions();
}

void Soundboard::on_actionDuplicate_triggered()
{
	MediaObj *obj = getCurrentMediaObj();

	if (!obj)
		return;

	QString name = getDefaultString(obj->getName());
	QString path = obj->getPath();
	bool loop = obj->loopEnabled();
	MediaObj *newObj = add(name, path);
	newObj->setLoopEnabled(loop);
	newObj->setVolume(obj->getVolume());
	newObj->setOverlap(obj->overlapEnabled());
	/* No trigger on the copy: two sounds on the same trigger is rarely intended */
}

void Soundboard::on_list_customContextMenuRequested(const QPoint &pos)
{
	QListWidgetItem *item = ui->list->itemAt(pos);

	QMenu popup(this);

	popup.addAction(ui->actionAdd);
	popup.addAction(MainStr("Basic.Filters"), this, [this]() { obs_frontend_open_source_filters(source); });
	popup.addSeparator();

	if (item) {
		popup.addAction(renameMedia);
		popup.addSeparator();
		popup.addAction(ui->actionEdit);
		popup.addAction(ui->actionRemove);
		popup.addAction(ui->actionDuplicate);
		popup.addSeparator();
	}

	popup.addSeparator();

	popup.addAction(QTStr("StopAll"), this, &Soundboard::stopAll);

	QMenu fadeMenu(QTStr("StopFade"));
	for (uint32_t ms : {0u, 150u, 300u, 600u, 1000u, 2000u}) {
		QString label = ms == 0 ? QTStr("StopFade.None") : QString::number(ms) + " ms";
		QAction *a = fadeMenu.addAction(label, this, [this, ms]() { stopFadeMs = ms; });
		a->setCheckable(true);
		a->setChecked(stopFadeMs == ms);
	}
	popup.addMenu(&fadeMenu);
	popup.addSeparator();

	QMenu subMenu(MainStr("Basic.Main.ListMode"));
	QAction *listAction = subMenu.addAction(MainStr("List"), this, [this]() { ui->list->SetGridMode(false); });
	listAction->setCheckable(true);
	QAction *gridAction = subMenu.addAction(MainStr("Grid"), this, [this]() { ui->list->SetGridMode(true); });
	gridAction->setCheckable(true);

	bool grid = ui->list->GetGridMode();

	if (grid)
		gridAction->setChecked(true);
	else
		listAction->setChecked(true);

	popup.addMenu(&subMenu);

	popup.exec(QCursor::pos());
}

void Soundboard::dragEnterEvent(QDragEnterEvent *event)
{
	// refuse drops of our own widgets
	if (event->source() != nullptr) {
		event->setDropAction(Qt::IgnoreAction);
		return;
	}

	if (event->mimeData()->hasUrls())
		event->acceptProposedAction();
}

void Soundboard::dragLeaveEvent(QDragLeaveEvent *event)
{
	event->accept();
}

void Soundboard::dragMoveEvent(QDragMoveEvent *event)
{
	event->acceptProposedAction();
}

void Soundboard::dropEvent(QDropEvent *event)
{
	QStringList supportedExt;
	supportedExt << "mp3"
		     << "aac"
		     << "ogg"
		     << "wav"
		     << "flac";

	foreach(const QUrl &url, event->mimeData()->urls())
	{
		QString path = url.toLocalFile();
		QFileInfo fi(path);
		QString name = fi.fileName();
		QString ext = fi.suffix();

		if (!supportedExt.contains(ext))
			continue;

		add(name, path);
	}
}

void Soundboard::editMediaName()
{
	removeAction(renameMedia);
	QListWidgetItem *item = ui->list->currentItem();
	Qt::ItemFlags flags = item->flags();

	item->setFlags(flags | Qt::ItemIsEditable);
	ui->list->editItem(item);
	item->setFlags(flags);
}

void Soundboard::mediaNameEdited(QWidget *editor)
{
	addAction(renameMedia);
	MediaObj *obj = getCurrentMediaObj();
	QLineEdit *edit = qobject_cast<QLineEdit *>(editor);
	QString name = edit->text().trimmed();

	if (!obj)
		return;

	QListWidgetItem *item = findItem(obj);
	QString origName = obj->getName();

	if (name == origName) {
		item->setText(origName);
		return;
	}

	if (name.isEmpty()) {
		item->setText(origName);
		QMessageBox::warning(this, MainStr("EmptyName.Title"), MainStr("EmptyName.Text"));
		return;
	}

	if (MediaObj::findByName(name)) {
		item->setText(origName);
		QMessageBox::warning(this, MainStr("NameExists.Title"), MainStr("NameExists.Text"));
		return;
	}

	obj->setName(name);
}

MediaRenameDelegate::MediaRenameDelegate(QObject *parent) : QStyledItemDelegate(parent) {}

void MediaRenameDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const
{
	QStyledItemDelegate::setEditorData(editor, index);
	QLineEdit *lineEdit = qobject_cast<QLineEdit *>(editor);
	if (lineEdit)
		lineEdit->selectAll();
}

bool MediaRenameDelegate::eventFilter(QObject *editor, QEvent *event)
{
	if (event->type() == QEvent::KeyPress) {
		QKeyEvent *keyEvent = static_cast<QKeyEvent *>(event);
		switch (keyEvent->key()) {
		case Qt::Key_Escape: {
			QLineEdit *lineEdit = qobject_cast<QLineEdit *>(editor);
			if (lineEdit)
				lineEdit->undo();
			break;
		}
		case Qt::Key_Tab:
		case Qt::Key_Backtab:
			return false;
		}
	}

	return QStyledItemDelegate::eventFilter(editor, event);
}

OBS_DECLARE_MODULE()
OBS_MODULE_AUTHOR("cg2121");
OBS_MODULE_USE_DEFAULT_LOCALE("Soundboard", "en-US")

bool obs_module_load(void)
{
	blog(LOG_INFO, "Soundboard plugin version %s is loaded", PLUGIN_VERSION);

	SoundGainRegister();

	return true;
}

void obs_module_post_load(void)
{
	obs_frontend_push_ui_translation(obs_module_get_string);

	Soundboard *sb = new Soundboard();
	obs_frontend_add_dock_by_id("SoundboardDock", obs_module_text("Soundboard"), sb);

	obs_frontend_pop_ui_translation();
}

void obs_module_unload(void) {}

MODULE_EXPORT const char *obs_module_description(void)
{
	return obs_module_text("Description");
}

MODULE_EXPORT const char *obs_module_name(void)
{
	return obs_module_text("Soundboard");
}
