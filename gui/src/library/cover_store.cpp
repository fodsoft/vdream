// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "app_paths.h"
#include "cover_store.h"
#include "library_model.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QRunnable>
#include <QSettings>
#include <QThreadPool>

namespace
{
constexpr qint64 kMaxFileBytes  = 32ll * 1024 * 1024;
constexpr int kMaxDimension   = 8192;
constexpr int kMinDimension   = 16;
constexpr int kCacheLongSide  = 512;
constexpr int kStoredLongSide  = 1600;
const QStringList kExtensions  = {"png", "jpg", "jpeg", "webp", "bmp"};

QString SafeName(QString name)
{
	/* Characters Windows and the shells dislike in a file name. */
	for (QChar& c : name)
		if (QStringLiteral("<>:\"/\\\\|?*").contains(c) || c.unicode() < 32)
			c = QLatin1Char('_');
	name = name.trimmed();
	while (name.endsWith(QLatin1Char('.')))
		name.chop(1);
	return name.isEmpty() ? QStringLiteral("game") : name.left(120);
}

QString Stamp(const QString& file)
{
	const QFileInfo info(file);

	return file + QLatin1Char('|') + QString::number(info.lastModified().toMSecsSinceEpoch()) + QLatin1Char('|') +
		   QString::number(info.size());
}

/* Decodes on a pool thread and hands the result back through the event loop. */
class LoadJob : public QRunnable
{
  public:
	LoadJob(CoverStore* store, QString key, QString file) : m_store(store), m_key(std::move(key)), m_file(std::move(file)) {}

	void run() override
	{
		QImage image;
		QString error;

		if (CoverStore::Validate(m_file, &error))
		{
			QImageReader reader(m_file);

			reader.setAutoTransform(true);
			image = reader.read();
			if (!image.isNull() && qMax(image.width(), image.height()) > kCacheLongSide)
				image = image.scaled(kCacheLongSide, kCacheLongSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
		}
		QMetaObject::invokeMethod(
			m_store, [store = m_store, key = m_key, image]() { store->Deliver(key, image); }, Qt::QueuedConnection);
	}

  private:
	CoverStore* m_store;
	QString m_key, m_file;
};
} // namespace

CoverStore& CoverStore::Instance()
{
	static CoverStore instance;
	return instance;
}

CoverStore::CoverStore() : m_cache(48 * 1024) /* KiB */
{
	QImageReader::setAllocationLimit(256); /* MiB: a decompression bomb is refused, not decoded */
}

QString CoverStore::ShapeName(Shape shape)
{
	return shape == Square ? QStringLiteral("square") : QStringLiteral("vertical");
}

QString CoverStore::Folder(Shape shape)
{
	return QDir::cleanPath(AppPaths::DataDir() + QStringLiteral("/covers/") + ShapeName(shape));
}

QString CoverStore::GameKey(const GameEntry& game) const
{
	return QString::fromLatin1(
		QCryptographicHash::hash(QDir::cleanPath(game.filePath).toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
}

bool CoverStore::Validate(const QString& path, QString* error)
{
	const QFileInfo info(path);
	auto fail = [error](const QString& why)
	{
		if (error)
			*error = why;
		return false;
	};

	if (!info.exists() || !info.isFile())
		return fail(QObject::tr("The file does not exist."));
	if (info.size() <= 0 || info.size() > kMaxFileBytes)
		return fail(QObject::tr("The file is empty or larger than 32 MB."));

	QImageReader reader(path);

	if (!reader.canRead())
		return fail(QObject::tr("It is not a picture Qt can read (PNG, JPEG, WebP or BMP)."));

	const QSize size = reader.size();

	if (size.isValid() && (size.width() > kMaxDimension || size.height() > kMaxDimension))
		return fail(QObject::tr("The picture is larger than %1 pixels on a side.").arg(kMaxDimension));
	if (size.isValid() && (size.width() < kMinDimension || size.height() < kMinDimension))
		return fail(QObject::tr("The picture is too small."));
	return true;
}

/* The path of the file for a game; with forWriting a name nobody else owns. */
QString CoverStore::FileFor(const GameEntry& game, Shape shape, bool forWriting) const
{
	const QString folder = Folder(shape);
	QSettings index(folder + QStringLiteral("/index.ini"), QSettings::IniFormat);
	const QString key  = GameKey(game);
	const QString base  = SafeName(game.fileTitle.isEmpty() ? game.title : game.fileTitle); /* not the shown name: renaming must not lose the picture */
	QHash<QString, QString> owners; /* file name (lower case) -> game key */

	for (const QString& k : index.childKeys())
		owners.insert(index.value(k).toString().toLower(), k);

	if (!forWriting)
	{
		const QString mine = index.value(key).toString();

		if (!mine.isEmpty() && QFile::exists(folder + QLatin1Char('/') + mine))
			return folder + QLatin1Char('/') + mine;
		/* A picture dropped in by hand under the game's title, if no other game owns it. */
		for (const QString& ext : kExtensions)
		{
			const QString name = base + QLatin1Char('.') + ext;

			if (QFile::exists(folder + QLatin1Char('/') + name) &&
				(!owners.contains(name.toLower()) || owners.value(name.toLower()) == key))
				return folder + QLatin1Char('/') + name;
		}
		return QString();
	}

	const QString consoleName = QString::fromUtf8(Console_Name(game.console));
	const QStringList candidates = {base + QStringLiteral(".png"),
									base + QStringLiteral(" [") + consoleName + QStringLiteral("].png"),
									base + QStringLiteral(" [") + consoleName + QLatin1Char('-') + key.left(6) +
										QStringLiteral("].png")};

	for (const QString& name : candidates)
	{
		const QString owner = owners.value(name.toLower());

		if (owner == key || (owner.isEmpty() && !QFile::exists(folder + QLatin1Char('/') + name)))
			return folder + QLatin1Char('/') + name;
	}
	return folder + QLatin1Char('/') + candidates.last();
}

QString CoverStore::FindFile(const GameEntry& game, Shape shape) const
{
	return FileFor(game, shape, false);
}

QImage CoverStore::Cover(const GameEntry& game, Shape shape)
{
	const QString file = FindFile(game, shape);

	if (file.isEmpty())
		return QImage();

	const QString stamp = Stamp(file);

	if (m_bad.contains(stamp))
		return QImage();
	if (QImage* hit = m_cache.object(stamp))
		return *hit;
	if (!m_loading.contains(stamp))
		StartLoad(stamp, file);
	return QImage();
}

void CoverStore::StartLoad(const QString& key, const QString& file)
{
	m_loading.insert(key);
	QThreadPool::globalInstance()->start(new LoadJob(this, key, file));
}

void CoverStore::Deliver(const QString& key, const QImage& image)
{
	m_loading.remove(key);
	if (image.isNull())
	{
		m_bad.insert(key); /* never retried until the file changes */
		return;
	}
	m_cache.insert(key, new QImage(image), static_cast<int>(image.sizeInBytes() / 1024) + 1);
	emit CoversChanged();
}

bool CoverStore::SetCover(const GameEntry& game, Shape shape, const QString& source, QString* error)
{
	if (!Validate(source, error))
		return false;

	QImageReader reader(source);

	reader.setAutoTransform(true);

	QImage image = reader.read();

	if (image.isNull())
	{
		if (error)
			*error = tr("The picture could not be decoded: %1").arg(reader.errorString());
		return false;
	}
	if (qMax(image.width(), image.height()) > kStoredLongSide)
		image = image.scaled(kStoredLongSide, kStoredLongSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);

	const QString folder = Folder(shape);

	if (!QDir().mkpath(folder))
	{
		if (error)
			*error = tr("The covers folder cannot be created:\n%1").arg(folder);
		return false;
	}

	const QString target = FileFor(game, shape, true);
	QSettings index(folder + QStringLiteral("/index.ini"), QSettings::IniFormat);
	const QString old = index.value(GameKey(game)).toString();

	if (!image.save(target, "PNG"))
	{
		if (error)
			*error = tr("The cover could not be written to:\n%1").arg(target);
		return false;
	}
	if (!old.isEmpty() && old != QFileInfo(target).fileName())
		QFile::remove(folder + QLatin1Char('/') + old);
	index.setValue(GameKey(game), QFileInfo(target).fileName());
	index.sync();
	emit CoversChanged();
	return true;
}

bool CoverStore::RemoveCover(const GameEntry& game, Shape shape)
{
	const QString file = FindFile(game, shape);

	if (file.isEmpty())
		return false;

	QSettings index(Folder(shape) + QStringLiteral("/index.ini"), QSettings::IniFormat);

	index.remove(GameKey(game));
	index.sync();
	const bool removed = QFile::remove(file);
	emit CoversChanged();
	return removed;
}
