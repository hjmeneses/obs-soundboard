#include "MediaEdit.hpp"
#include "ui_MediaEdit.h"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include "models/MediaData.hpp"

#include <QMessageBox>
#include <QFileDialog>
#include <QStandardPaths>

#include <cmath>

#include "moc_MediaEdit.cpp"

#define QTStr(str) QString(obs_module_text(str))
#define MainStr(str) QString(obs_frontend_get_locale_string(str))

MediaEdit::MediaEdit(QWidget *parent) : QDialog(parent), ui(new Ui_MediaEdit)
{
	obs_frontend_push_ui_translation(obs_module_get_string);
	ui->setupUi(this);
	obs_frontend_pop_ui_translation();

	connect(ui->volume, &QSlider::valueChanged, this,
		[this](int v) { ui->volumeLabel->setText(QString::number(v) + "%"); });

	/* Trigger list: none, every transition, every scene. Data = "type\tname" */
	ui->trigger->addItem(QTStr("Trigger.None"), QString("0\t"));

	struct obs_frontend_source_list transitions = {};
	obs_frontend_get_transitions(&transitions);
	for (size_t i = 0; i < transitions.sources.num; i++) {
		QString name = QString::fromUtf8(obs_source_get_name(transitions.sources.array[i]));
		ui->trigger->addItem(QTStr("Trigger.Transition").arg(name),
				     QString::number(TRIGGER_TRANSITION) + "\t" + name);
	}
	obs_frontend_source_list_free(&transitions);

	char **scenes = obs_frontend_get_scene_names();
	for (char **s = scenes; s && *s; s++) {
		QString name = QString::fromUtf8(*s);
		ui->trigger->addItem(QTStr("Trigger.Scene").arg(name), QString::number(TRIGGER_SCENE) + "\t" + name);
	}
	bfree(scenes);
}

MediaEdit::~MediaEdit() {}

void MediaEdit::setName(const QString &name)
{
	ui->name->setText(name);

	if (origText.isNull())
		origText = name;
}

QString MediaEdit::getName()
{
	return ui->name->text();
}

void MediaEdit::setPath(const QString &path)
{
	ui->path->setText(path);
}

QString MediaEdit::getPath()
{
	return ui->path->text();
}

void MediaEdit::setLoopChecked(bool checked)
{
	ui->loop->setChecked(checked);
}

bool MediaEdit::loopChecked()
{
	return ui->loop->isChecked();
}

void MediaEdit::setVolume(float volume)
{
	ui->volume->setValue((int)std::lround(volume * 100.0f));
	ui->volumeLabel->setText(QString::number(ui->volume->value()) + "%");
}

float MediaEdit::getVolume()
{
	return (float)ui->volume->value() / 100.0f;
}

void MediaEdit::setOverlapChecked(bool checked)
{
	ui->overlap->setChecked(checked);
}

bool MediaEdit::overlapChecked()
{
	return ui->overlap->isChecked();
}

void MediaEdit::setTrigger(int type, const QString &name)
{
	QString key = QString::number(type) + "\t" + (type == TRIGGER_NONE ? QString() : name);
	int idx = ui->trigger->findData(key);
	if (idx < 0 && type != TRIGGER_NONE) {
		/* The transition or scene no longer exists: keep it visible so saving doesn't lose it */
		QString label = type == TRIGGER_TRANSITION ? QTStr("Trigger.Transition").arg(name)
							   : QTStr("Trigger.Scene").arg(name);
		ui->trigger->addItem(label + " " + QTStr("Trigger.Missing"), key);
		idx = ui->trigger->count() - 1;
	}
	ui->trigger->setCurrentIndex(idx < 0 ? 0 : idx);
}

int MediaEdit::getTriggerType()
{
	return ui->trigger->currentData().toString().section('\t', 0, 0).toInt();
}

QString MediaEdit::getTriggerName()
{
	return ui->trigger->currentData().toString().section('\t', 1);
}

void MediaEdit::on_browseButton_clicked()
{
	QString folder = ui->path->text();

	if (!folder.isEmpty())
		folder = QFileInfo(folder).absoluteDir().absolutePath();
	else
		folder = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);

	QString fileName = QFileDialog::getOpenFileName(this, QTStr("OpenAudioFile"), folder,
							("Audio (*.mp3 *.aac *.ogg *.wav *.flac)"));

	if (!fileName.isEmpty())
		ui->path->setText(fileName);
}

void MediaEdit::on_buttonBox_clicked(QAbstractButton *button)
{
	QDialogButtonBox::ButtonRole val = ui->buttonBox->buttonRole(button);

	if (val == QDialogButtonBox::RejectRole) {
		close();
	} else if (val == QDialogButtonBox::AcceptRole) {
		QString name = getName();

		if (name.isEmpty()) {
			QMessageBox::warning(this, MainStr("EmptyName.Title"), MainStr("EmptyName.Text"));
			return;
		}

		if (origText != name && MediaObj::findByName(name)) {
			QMessageBox::warning(this, MainStr("NameExists.Title"), MainStr("NameExists.Text"));
			return;
		}

		if (ui->path->text().isEmpty()) {
			QMessageBox::warning(this, QTStr("NoFile.Title"), QTStr("NoFile.Text"));
			return;
		}

		accept();
		close();
	}
}
