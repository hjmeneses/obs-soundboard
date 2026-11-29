#pragma once

#include <obs.hpp>

#include <QObject>
#include <vector>

enum MediaTrigger {
	TRIGGER_NONE = 0,
	TRIGGER_TRANSITION = 1, /* when this transition starts */
	TRIGGER_SCENE = 2,      /* when this scene goes to program */
};

class MediaObj : public QObject {
	Q_OBJECT

private:
	static std::vector<MediaObj *> mediaItems;

	QString uuid;

	QString name = "";
	QString path = "";
	bool loop = false;
	float volume = 1.0f;
	bool overlap = false;
	int triggerType = 0; /* MediaTrigger */
	QString triggerName;

	obs_hotkey_id hotkey = OBS_INVALID_HOTKEY_ID;

private slots:
	void pressed();
	void released();

public:
	MediaObj(const QString &name, const QString &path);
	~MediaObj();

	static MediaObj *findByUUID(const QString &uuid);
	static MediaObj *findByName(const QString &name);
	static const std::vector<MediaObj *> &all() { return mediaItems; }

	QString getUUID();

	void setName(const QString &newName);
	QString getName();

	void setPath(const QString &newPath);
	QString getPath();

	obs_hotkey_id getHotkey();

	void setLoopEnabled(bool enable);
	bool loopEnabled();

	void setVolume(float volume);
	float getVolume();

	/* Plays on its own voice, over whatever is already playing */
	void setOverlap(bool enable) { overlap = enable; }
	bool overlapEnabled() const { return overlap; }

	/* Plays by itself when a transition starts or a scene goes live */
	void setTrigger(int type, const QString &name)
	{
		triggerType = type;
		triggerName = name;
	}
	int getTriggerType() const { return triggerType; }
	QString getTriggerName() const { return triggerName; }

signals:
	void hotkeyPressed(MediaObj *obj);
	void hotkeyReleased(MediaObj *obj);

	void renamed(MediaObj *obj);
};
