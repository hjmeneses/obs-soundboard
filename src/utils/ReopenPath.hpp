#pragma once

#include <QString>

#include <algorithm>

/* Restarting a sound that already ended (obs_source_media_restart) keeps the
 * media's old start time, so its audio arrives late by however long the player
 * was silent and OBS raises the audio buffering of everything to the maximum
 * (960 ms) until it is closed (obsproject/obs-studio#14288). Opening the file
 * again starts with fresh timestamps, but the Media Source only reopens when
 * the path changes, so a repeat alternates between "dir/file" and
 * "dir/./file", which are the same file. */

/* The other spelling of the same file */
inline QString AlternatePath(const QString &path)
{
	const qsizetype slash = std::max(path.lastIndexOf('/'), path.lastIndexOf('\\'));
	if (slash < 0)
		return "./" + path;
	if (slash >= 2 && path.mid(slash - 2, 2) == "/.")
		return path.left(slash - 2) + path.mid(slash);
	return path.left(slash) + "/." + path.mid(slash);
}

/* The path to give a player that currently has `current` open so that it
 * opens `path` from the start */
inline QString PathToOpen(const QString &path, const QString &current)
{
	return current == path ? AlternatePath(path) : path;
}
