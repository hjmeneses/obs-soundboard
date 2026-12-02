#pragma once

#include <QWidget>

#include <obs.hpp>
#include <obs-frontend-api.h>

#include <QPointer>
#include <QStyledItemDelegate>

#include <memory>
#include <vector>

class MediaControls;
class MediaObj;
class QListWidgetItem;
class SceneTree;
class Ui_Soundboard;

class Soundboard : public QWidget {
	Q_OBJECT

private:
	std::unique_ptr<Ui_Soundboard> ui;

	MediaObj *getCurrentMediaObj();
	QListWidgetItem *findItem(MediaObj *obj);

	OBSSourceAutoRelease source;

	bool actionsEnabled = false;

	QAction *renameMedia = nullptr;

	/* Extra players for sounds marked "overlap". They copy the main source's
	 * volume, mute, monitoring, tracks and filters, so they sound the same. */
	struct Voice {
		OBSSourceAutoRelease source;
		QString path;
		QString filterSig;
		uint64_t started = 0;
	};
	std::vector<Voice> voices;
	void playOnVoice(MediaObj *obj);
	void syncVoice(Voice &v);
	void syncVoices();
	void releaseVoices();
	std::vector<OBSSignal> mainSignals;

	/* Stop all, with an optional fade out */
	obs_hotkey_id stopAllHotkey = OBS_INVALID_HOTKEY_ID;

	/* Mute and monitoring of the player (a private source has no hotkeys of its own) */
	class AudioControls *audioControls = nullptr;
	obs_hotkey_pair_id muteHotkeys = OBS_INVALID_HOTKEY_PAIR_ID;
	obs_hotkey_pair_id monitorHotkeys = OBS_INVALID_HOTKEY_PAIR_ID;
	uint32_t stopFadeMs = 300;
	uint64_t playGeneration = 0;

	/* Sounds triggered by a transition or a scene */
	std::vector<OBSSignal> transitionSignals;
	bool triggersArmed = false;
	void hookTransitions();
	void playTriggered(int type, const QString &name);
	static void onTransitionStart(void *data, calldata_t *cd);

private slots:
	void on_list_itemClicked();
	void on_actionAdd_triggered();
	void on_actionRemove_triggered();
	void on_actionEdit_triggered();
	void updateActions();
	void on_list_customContextMenuRequested(const QPoint &pos);
	void on_actionDuplicate_triggered();

	MediaObj *add(const QString &name, const QString &path);
	void play(MediaObj *obj);

	void editMediaName();
	void mediaNameEdited(QWidget *editor);

	void itemRenamed(MediaObj *obj);

public:
	Soundboard(QWidget *parent = nullptr);
	~Soundboard();

	OBSDataArray saveMedia();
	void loadMedia(OBSDataArray array);
	void loadSource(OBSData saveData);
	void clear();

	void save(OBSData saveData);
	void load(OBSData saveData);

	void createSource();
	void onFrontendEvent(enum obs_frontend_event event);

public slots:
	void stopAll();

protected:
	virtual void dragEnterEvent(QDragEnterEvent *event) override;
	virtual void dragLeaveEvent(QDragLeaveEvent *event) override;
	virtual void dragMoveEvent(QDragMoveEvent *event) override;
	virtual void dropEvent(QDropEvent *event) override;
};

class MediaRenameDelegate : public QStyledItemDelegate {
	Q_OBJECT

public:
	MediaRenameDelegate(QObject *parent);
	virtual void setEditorData(QWidget *editor, const QModelIndex &index) const override;

protected:
	virtual bool eventFilter(QObject *editor, QEvent *event) override;
};
