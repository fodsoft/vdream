// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "android_storage.h"
#include <QCoreApplication>
#include "app_paths.h"
#include <QDir>
#include <QDirIterator>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QUrl>
#ifdef Q_OS_ANDROID
#	include <QJniEnvironment>
#	include <QJniObject>
#endif

namespace AndroidStorage
{
#ifdef Q_OS_ANDROID
namespace
{
QJniObject Activity()
{
	return (QNativeInterface::QAndroidApplication::context());
}

QString PackageName()
{
	const QJniObject package = Activity().callObjectMethod("getPackageName", "()Ljava/lang/String;");

	return (package.isValid() ? package.toString() : QString());
}

/* The folders Android gives this app on every storage it knows (.../Android/data/<package>/files): the
 * first is on the internal storage, the others name the SD cards and USB drives. */
QStringList AppFolders()
{
	QStringList out;
	const QJniObject dirs = Activity().callObjectMethod("getExternalFilesDirs", "(Ljava/lang/String;)[Ljava/io/File;",
														static_cast<jstring>(nullptr));
	QJniEnvironment env;

	if (dirs.isValid())
	{
		const jobjectArray array = dirs.object<jobjectArray>();
		const jsize count		 = env->GetArrayLength(array);

		for (jsize i = 0; i < count; i++)
		{
			const QJniObject file = QJniObject::fromLocalRef(env->GetObjectArrayElement(array, i));

			if (!file.isValid())
				continue;
			const QJniObject path = file.callObjectMethod("getAbsolutePath", "()Ljava/lang/String;");

			if (path.isValid())
				out << path.toString();
		}
	}
	env.checkAndClearExceptions();
	return (out);
}

/* False when no activity of the system answers to the screen (a few devices lack the per-app page). */
bool StartSettingsScreen(const QString& action, const QString& package)
{
	const QJniObject activity = Activity();
	const QJniObject name	  = QJniObject::fromString(action);
	QJniObject intent;

	if (package.isEmpty())
		intent = QJniObject("android/content/Intent", "(Ljava/lang/String;)V", name.object<jstring>());
	else
	{
		const QJniObject text = QJniObject::fromString(QStringLiteral("package:") + package);
		const QJniObject uri  = QJniObject::callStaticObjectMethod("android/net/Uri", "parse",
																   "(Ljava/lang/String;)Landroid/net/Uri;",
																   text.object<jstring>());

		intent = QJniObject("android/content/Intent", "(Ljava/lang/String;Landroid/net/Uri;)V", name.object<jstring>(),
							uri.object());
	}
	const QJniObject manager = activity.callObjectMethod("getPackageManager", "()Landroid/content/pm/PackageManager;");
	const QJniObject target	 = intent.callObjectMethod("resolveActivity",
													   "(Landroid/content/pm/PackageManager;)Landroid/content/ComponentName;",
													   manager.object());

	if (!target.isValid())
		return (false);
	activity.callMethod<void>("startActivity", "(Landroid/content/Intent;)V", intent.object());
	return (true);
}

QJniObject ParseUri(const QString& text)
{
	const QJniObject string = QJniObject::fromString(text);

	return (QJniObject::callStaticObjectMethod("android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
											   string.object<jstring>()));
}

QJniObject Resolver()
{
	return (Activity().callObjectMethod("getContentResolver", "()Landroid/content/ContentResolver;"));
}
} // namespace
#endif

QList<Volume> Volumes()
{
	QList<Volume> out;
#ifdef Q_OS_ANDROID
	QString internal = QStringLiteral("/storage/emulated/0");

	if (!QFileInfo::exists(internal))
		internal = QStringLiteral("/sdcard");
	out << Volume{QObject::tr("Internal storage"), internal};

	QStringList roots;

	/* SD cards and USB drives show up as /storage/<serial>, whatever the app can or cannot read inside */
	const QFileInfoList mounts = QDir(QStringLiteral("/storage")).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);

	for (const QFileInfo& mount : mounts)
		if (mount.fileName() != QLatin1String("emulated") && mount.fileName() != QLatin1String("self"))
			roots << mount.absoluteFilePath();
	for (const QString& folder : AppFolders())
	{
		const int cut = folder.indexOf(QLatin1String("/Android/"));

		if (cut > 0 && !folder.startsWith(QLatin1String("/storage/emulated")) && !roots.contains(folder.left(cut)))
			roots << folder.left(cut);
	}
	for (const QString& root : roots)
		out << Volume{QObject::tr("SD card / USB drive (%1)").arg(QFileInfo(root).fileName()), root};
#else
	out << Volume{QObject::tr("Home"), QDir::homePath()};
#endif
	return (out);
}

bool HasAllFilesAccess()
{
#ifdef Q_OS_ANDROID
	if (QNativeInterface::QAndroidApplication::sdkVersion() >= 30)
		return (QJniObject::callStaticMethod<jboolean>("android/os/Environment", "isExternalStorageManager", "()Z") != 0);

	const QJniObject permission = QJniObject::fromString(QStringLiteral("android.permission.READ_EXTERNAL_STORAGE"));

	return (Activity().callMethod<jint>("checkSelfPermission", "(Ljava/lang/String;)I", permission.object<jstring>()) ==
			0);
#else
	return (true);
#endif
}

void RequestAllFilesAccess()
{
#ifdef Q_OS_ANDROID
	QNativeInterface::QAndroidApplication::runOnAndroidMainThread(
		[]()
		{
			QJniEnvironment env;

			if (QNativeInterface::QAndroidApplication::sdkVersion() >= 30)
			{
				/* this app's own page first; a few devices only have the general list */
				if (!StartSettingsScreen(QStringLiteral("android.settings.MANAGE_APP_ALL_FILES_ACCESS_PERMISSION"),
										 PackageName()))
					StartSettingsScreen(QStringLiteral("android.settings.MANAGE_ALL_FILES_ACCESS_PERMISSION"), QString());
				env.checkAndClearExceptions();
				return;
			}
			const jclass stringClass  = env.findClass("java/lang/String");
			const jobjectArray array  = env->NewObjectArray(1, stringClass, nullptr);
			const QJniObject permission = QJniObject::fromString(QStringLiteral("android.permission.READ_EXTERNAL_STORAGE"));

			env->SetObjectArrayElement(array, 0, permission.object<jstring>());
			Activity().callMethod<void>("requestPermissions", "([Ljava/lang/String;I)V", array, 4242);
			env->DeleteLocalRef(array);
			env.checkAndClearExceptions();
		});
#endif
}

namespace
{
/* The ids a content:// address of the documents system names: .../tree/<tree id>[/document/<document id>]. The
 * ids hold slashes (primary:Download/Games), which the address writes as %2F: the segments are split before they
 * are decoded, so that a folder inside a folder stays whole. */
struct DocumentIds
{
	QString tree;
	QString document;
};

DocumentIds ParseIds(const QUrl& url)
{
	DocumentIds ids;
	const QStringList parts = url.path(QUrl::FullyEncoded).split(QLatin1Char('/'), Qt::SkipEmptyParts);

	for (int i = 0; i + 1 < parts.size(); i++)
	{
		if (parts.at(i) == QLatin1String("tree") && ids.tree.isEmpty())
			ids.tree = QUrl::fromPercentEncoding(parts.at(i + 1).toUtf8());
		else if (parts.at(i) == QLatin1String("document") && ids.document.isEmpty())
			ids.document = QUrl::fromPercentEncoding(parts.at(i + 1).toUtf8());
	}
	return (ids);
}
} // namespace

QString ToPath(const QString& location)
{
	if (!location.startsWith(QLatin1String("content://")))
		return (location);

	const QUrl url(location);
	const DocumentIds ids = ParseIds(url);
	/* the document names the folder or file when there is one; the tree is where the picker was opened */
	const QString id = !ids.document.isEmpty() ? ids.document : ids.tree;

	if (id.isEmpty())
		return (location);
	if (id.startsWith(QLatin1String("raw:"))) /* the Downloads provider */
		return (QDir::cleanPath(id.mid(4)));

	if (url.host() != QLatin1String("com.android.externalstorage.documents"))
		return (location);
	const int colon = id.indexOf(QLatin1Char(':'));

	if (colon < 0)
		return (location);

	const QString volume = id.left(colon);
	const QString inside = id.mid(colon + 1);
	QString root;

	if (volume == QLatin1String("primary"))
		root = QStringLiteral("/storage/emulated/0");
	else if (volume == QLatin1String("home")) /* the "Documents" entry of the picker */
		root = QStringLiteral("/storage/emulated/0/Documents");
	else
		root = QStringLiteral("/storage/") + volume;
	return (QDir::cleanPath(root + QLatin1Char('/') + inside));
}

QString TakeIntentFile()
{
#ifdef Q_OS_ANDROID
	const QJniObject activity = QNativeInterface::QAndroidApplication::context();
	const QJniObject intent	  = activity.isValid() ? activity.callObjectMethod("getIntent", "()Landroid/content/Intent;")
												   : QJniObject();

	if (!intent.isValid())
		return (QString());

	const QJniObject action = intent.callObjectMethod("getAction", "()Ljava/lang/String;");

	if (!action.isValid() || action.toString() != QLatin1String("android.intent.action.VIEW"))
		return (QString());

	const QJniObject uri = intent.callObjectMethod("getData", "()Landroid/net/Uri;");

	if (!uri.isValid())
		return (QString());

	const QString text = uri.callObjectMethod("toString", "()Ljava/lang/String;").toString();

	/* taken: the next look at the intent finds nothing */
	intent.callObjectMethod("setData", "(Landroid/net/Uri;)Landroid/content/Intent;", static_cast<jobject>(nullptr));
	intent.callObjectMethod("setAction", "(Ljava/lang/String;)Landroid/content/Intent;",
							static_cast<jstring>(nullptr));
	QJniEnvironment().checkAndClearExceptions();
	return (text);
#else
	return (QString());
#endif
}

bool IsContent(const QString& location)
{
	return (location.startsWith(QLatin1String("content://")));
}

void KeepAccess(const QString& location)
{
#ifdef Q_OS_ANDROID
	if (!IsContent(location))
		return;

	const QJniObject uri = ParseUri(location);

	/* 1 = FLAG_GRANT_READ_URI_PERMISSION; refused (and ignored) when the picker did not offer it to keep */
	Resolver().callMethod<void>("takePersistableUriPermission", "(Landroid/net/Uri;I)V", uri.object(), jint(1));
	QJniEnvironment().checkAndClearExceptions();
#else
	Q_UNUSED(location);
#endif
}

QString Usable(const QString& location)
{
	if (!IsContent(location))
		return (location);

	const QString path = ToPath(location);

	if (IsContent(path))
		return (location);

	const QFileInfo info(path);

	/* a folder the system lists as empty is also one it hides: the other way is tried */
	if (info.isDir() && info.isReadable() && QDirIterator(path, QDir::AllEntries | QDir::NoDotAndDotDot).hasNext())
		return (path);
	return (location);
}

QString DisplayName(const QString& location)
{
	if (!IsContent(location))
		return (location);

	const DocumentIds ids = ParseIds(QUrl(location));
	const QString id	  = !ids.document.isEmpty() ? ids.document : ids.tree;
	const int colon		  = id.indexOf(QLatin1Char(':'));

	if (colon < 0)
		return (id.isEmpty() ? location : id);
	return (id.left(colon) + QLatin1String(": ") + id.mid(colon + 1));
}

QList<Document> ListTree(const QString& tree, bool recursive, const QStringList& suffixes,
						 const std::function<bool()>& cancelled)
{
	QList<Document> out;
#ifdef Q_OS_ANDROID
	constexpr int kMaxDepth = 6;
	const QJniObject resolver = Resolver();
	const QJniObject treeUri  = ParseUri(tree);

	if (!resolver.isValid() || !treeUri.isValid())
		return (out);

	QJniEnvironment env;
	const QJniObject rootId = QJniObject::callStaticObjectMethod("android/provider/DocumentsContract",
																 "getTreeDocumentId",
																 "(Landroid/net/Uri;)Ljava/lang/String;",
																 treeUri.object());

	if (env.checkAndClearExceptions() || !rootId.isValid())
		return (out);

	/* document_id, _display_name, mime_type, _size */
	const char* columns[]	= {"document_id", "_display_name", "mime_type", "_size"};
	const jclass stringClass = env.findClass("java/lang/String");
	jobjectArray projection	= env->NewObjectArray(4, stringClass, nullptr);

	for (jsize i = 0; i < 4; i++)
	{
		jstring column = env->NewStringUTF(columns[i]);

		env->SetObjectArrayElement(projection, i, column);
		env->DeleteLocalRef(column);
	}

	QList<QPair<QString, int>> queue;

	queue.append(qMakePair(rootId.toString(), 0));
	while (!queue.isEmpty() && !(cancelled && cancelled()))
	{
		const QPair<QString, int> folder = queue.takeFirst();
		const QJniObject parentId		 = QJniObject::fromString(folder.first);
		const QJniObject children		 = QJniObject::callStaticObjectMethod(
			  "android/provider/DocumentsContract", "buildChildDocumentsUriUsingTree",
			  "(Landroid/net/Uri;Ljava/lang/String;)Landroid/net/Uri;", treeUri.object(), parentId.object<jstring>());
		const QJniObject cursor = resolver.callObjectMethod(
			"query",
			"(Landroid/net/Uri;[Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)"
			"Landroid/database/Cursor;",
			children.object(), projection, static_cast<jstring>(nullptr), static_cast<jobjectArray>(nullptr),
			static_cast<jstring>(nullptr));

		if (env.checkAndClearExceptions() || !cursor.isValid())
			continue;

		while (cursor.callMethod<jboolean>("moveToNext", "()Z"))
		{
			const QString id   = cursor.callObjectMethod("getString", "(I)Ljava/lang/String;", jint(0)).toString();
			const QString name = cursor.callObjectMethod("getString", "(I)Ljava/lang/String;", jint(1)).toString();
			const QString mime = cursor.callObjectMethod("getString", "(I)Ljava/lang/String;", jint(2)).toString();

			if (id.isEmpty() || name.isEmpty() || name.startsWith(QLatin1Char('.')))
				continue;
			if (mime == QLatin1String("vnd.android.document/directory"))
			{
				if (recursive && folder.second < kMaxDepth)
					queue.append(qMakePair(id, folder.second + 1));
				continue;
			}

			const QString lower = name.toLower();
			bool wanted			= false;

			for (const QString& suffix : suffixes)
				if (lower.endsWith(QLatin1Char('.') + suffix))
				{
					wanted = true;
					break;
				}
			if (!wanted)
				continue;

			const QJniObject idText = QJniObject::fromString(id);
			const QJniObject uri	= QJniObject::callStaticObjectMethod(
				  "android/provider/DocumentsContract", "buildDocumentUriUsingTree",
				  "(Landroid/net/Uri;Ljava/lang/String;)Landroid/net/Uri;", treeUri.object(), idText.object<jstring>());
			Document document;

			document.name = name;
			document.uri  = uri.isValid() ? uri.callObjectMethod("toString", "()Ljava/lang/String;").toString()
										  : QString();
			document.size = cursor.callMethod<jlong>("getLong", "(I)J", jint(3));
			if (!document.uri.isEmpty())
				out.append(document);
		}
		cursor.callMethod<void>("close", "()V");
		env.checkAndClearExceptions();
	}
	env->DeleteLocalRef(projection);
#else
	Q_UNUSED(tree);
	Q_UNUSED(recursive);
	Q_UNUSED(suffixes);
	Q_UNUSED(cancelled);
#endif
	return (out);
}

bool CanRead(const QString& path)
{
	if (path.isEmpty() || path.startsWith(QLatin1String("content://")))
		return (false);

	/* exists() can say yes for what open() refuses (no permission), so the file is really opened */
	QFile file(path);

	return (QFileInfo(path).isFile() && file.open(QIODevice::ReadOnly));
}

QString Describe(const QString& path)
{
	const QFileInfo info(path);
	const QStringList mounts = QDir(QStringLiteral("/storage")).entryList(QDir::AllDirs | QDir::NoDotAndDotDot);
	auto yes				 = [](bool value) { return (value ? QObject::tr("yes") : QObject::tr("no")); };

	return (QObject::tr("Path: %1\nIt exists: %2\nIt can be read: %3\nAccess to all files: %4\nVolumes in /storage: %5")
				.arg(path, yes(info.exists()), yes(info.isReadable()), yes(HasAllFilesAccess()),
					 mounts.isEmpty() ? QObject::tr("(none visible)") : mounts.join(QLatin1String(", "))));
}

namespace
{
/* Copies a document into `target`, reporting the share of it between `from` and `to` percent. Files that are
 * already there with the same size are kept: a disc image takes a while. */
bool CopyDocument(const QString& source, const QString& target, const std::function<bool(int)>& progress, int from,
				  int to)
{
	QFile in(source);

	if (!in.open(QIODevice::ReadOnly))
		return (false);
	if (QFileInfo(target).isFile() && QFileInfo(target).size() == in.size() && in.size() > 0)
		return (true);

	/* written beside the target and renamed at the end, so that a cancelled or failed copy leaves the old one */
	const QString partial = target + QStringLiteral(".part");
	QFile out(partial);

	if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return (false);

	const qint64 total = in.size();
	qint64 done		   = 0;
	QByteArray chunk;

	while (!(chunk = in.read(4 * 1024 * 1024)).isEmpty())
	{
		if (out.write(chunk) != chunk.size())
		{
			out.close();
			QFile::remove(partial);
			return (false);
		}
		done += chunk.size();
		if (progress && !progress(from + (total > 0 ? int((to - from) * done / total) : 0)))
		{
			out.close();
			QFile::remove(partial);
			return (false);
		}
	}
	out.close();
	QFile::remove(target);
	if (!QFile::rename(partial, target))
	{
		QFile::remove(partial);
		return (false);
	}
	return (true);
}

/* The document next to `location` with another name (the .bin a .cue sheet names). Documents of the storage have
 * ids that are paths, so a neighbour is the id of the folder plus the name. */
QString Neighbour(const QString& location, const QString& name)
{
	const QUrl url(location);
	const DocumentIds ids = ParseIds(url);

	if (ids.tree.isEmpty() || ids.document.isEmpty())
		return (QString());

	const int slash = ids.document.lastIndexOf(QLatin1Char('/'));
	const int colon = ids.document.indexOf(QLatin1Char(':'));
	const QString id = slash >= 0 ? ids.document.left(slash + 1) + name
								  : (colon >= 0 ? ids.document.left(colon + 1) + name : QString());

	if (id.isEmpty())
		return (QString());
	return (QStringLiteral("content://") + url.host() + QStringLiteral("/tree/") +
			QString::fromLatin1(QUrl::toPercentEncoding(ids.tree)) + QStringLiteral("/document/") +
			QString::fromLatin1(QUrl::toPercentEncoding(id)));
}

QString SafeName(const QString& location)
{
	QString name = QUrl(location).fileName();

	if (!name.contains(QLatin1Char('.')))
		name = QFileInfo(location).fileName();
	name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|%]")), QStringLiteral("_"));
	if (name.isEmpty())
		name = QStringLiteral("game");
	if (!name.contains(QLatin1Char('.')))
		name += QStringLiteral(".bin");
	return (name);
}
} // namespace

QString ToLocalFile(const QString& asked, const std::function<bool(int)>& progress, bool keep)
{
	/* a file:// address is a plain path */
	const QUrl asUrl(asked);
	const QString location = asUrl.isLocalFile() ? asUrl.toLocalFile() : asked;
	const QString path	   = ToPath(location);

	if (!IsContent(path) && CanRead(path))
		return (path);
	if (!IsContent(location))
		return (QString());

	const QString name = SafeName(location);
	QString folder;

	if (keep)
		folder = AppPaths::DataDir() + QStringLiteral("/files");
	else
	{
		/* a throw-away copy: one folder per document, and only the last one is kept (the copy of a disc is reused
		 * when the same game is started again) */
		const QString key = QString::fromLatin1(QCryptographicHash::hash(location.toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
		const QString imports = AppPaths::DataDir() + QStringLiteral("/imports");

		for (const QFileInfo& old : QDir(imports).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
			if (old.fileName() != key)
				QDir(old.absoluteFilePath()).removeRecursively();
		for (const QFileInfo& old : QDir(imports).entryInfoList(QDir::Files))
			QFile::remove(old.absoluteFilePath());
		folder = imports + QLatin1Char('/') + key;
	}
	QDir().mkpath(folder);

	const QString target = folder + QLatin1Char('/') + name;
	const bool isCue	 = name.endsWith(QLatin1String(".cue"), Qt::CaseInsensitive);

	if (!CopyDocument(location, target, isCue ? nullptr : progress, 0, 100))
		return (QString());
	if (!isCue)
		return (target);

	/* a .cue sheet is nothing without the files it names, which sit beside it */
	QFile sheet(target);
	QStringList names;

	if (sheet.open(QIODevice::ReadOnly))
	{
		const QString text = QString::fromUtf8(sheet.readAll());
		QRegularExpression reference(QStringLiteral("^\\s*FILE\\s+(?:\"([^\"]+)\"|(\\S+))"),
									 QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
		QRegularExpressionMatchIterator matches = reference.globalMatch(text);

		while (matches.hasNext())
		{
			const QRegularExpressionMatch match = matches.next();
			const QString file = QFileInfo(match.captured(1).isEmpty() ? match.captured(2) : match.captured(1)).fileName();

			if (!file.isEmpty() && !names.contains(file))
				names << file;
		}
	}
	for (int i = 0; i < names.size(); i++)
	{
		const QString neighbour = Neighbour(location, names.at(i));

		if (neighbour.isEmpty() ||
			!CopyDocument(neighbour, folder + QLatin1Char('/') + names.at(i), progress, i * 100 / names.size(),
						  (i + 1) * 100 / names.size()))
			return (QString());
	}
	return (target);
}
} // namespace AndroidStorage
