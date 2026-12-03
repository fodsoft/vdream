// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_COVER_STORE_H
#define VDREAM_COVER_STORE_H

#include <QCache>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QString>

struct GameEntry;

/*
 * Box art for the games library.
 *
 * Images live next to the executable in covers/vertical/ and covers/square/,
 * one folder per shape, and are named after the game. Because two games can
 * share a title (the same game for two consoles, or in two folders), a cover
 * is tied to the game's path in covers/<shape>/index.ini, and a name that is
 * already taken by another game is never overwritten: the next one becomes
 * "Title [V.Flash].png" or "Title [V.Flash-3fa9c2].png".
 *
 * Pictures are never trusted: a file is checked before it is decoded (size on
 * disk, dimensions, decodable) and decoded on a worker thread, and one that
 * fails is remembered as bad until it changes, so a broken file can never make
 * the library retry it on every repaint.
 */
class CoverStore : public QObject
{
	Q_OBJECT

  public:
	enum Shape
	{
		Vertical = 0,
		Square
	};

	static CoverStore& Instance();

	static QString Folder(Shape shape);
	static QString ShapeName(Shape shape);

	/* The cover on disk for this game, or an empty string. */
	QString FindFile(const GameEntry& game, Shape shape) const;

	/* The decoded picture (at most 512 px on its long side), or a null image
	 * while it is still loading, missing or invalid. Never blocks. */
	QImage Cover(const GameEntry& game, Shape shape);

	/* Validates `source`, stores it for the game (re-encoded as PNG) and
	 * forgets any older picture. On failure returns false and says why. */
	bool SetCover(const GameEntry& game, Shape shape, const QString& source, QString* error);
	bool RemoveCover(const GameEntry& game, Shape shape);

	/* Called back (on the GUI thread) by the loader. */
	void Deliver(const QString& key, const QImage& image);

	/* Checks an image file without keeping it. */
	static bool Validate(const QString& path, QString* error);

  signals:
	void CoversChanged(); /* something finished loading or changed: repaint */

  private:
	CoverStore();

	QString FileFor(const GameEntry& game, Shape shape, bool forWriting) const;
	QString GameKey(const GameEntry& game) const;
	void StartLoad(const QString& key, const QString& file);

	QCache<QString, QImage> m_cache;
	QSet<QString> m_bad;	 /* "file|mtime" that failed to load */
	QSet<QString> m_loading; /* cache keys with a job in flight */
};

#endif
