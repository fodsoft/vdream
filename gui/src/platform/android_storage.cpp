// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "android_storage.h"
#include <QCoreApplication>
#include "app_paths.h"
#include <QDir>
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

QString ToLocalFile(const QString& asked, const std::function<bool(int)>& progress, bool keep)
{
	/* a file:// address is a plain path */
	const QUrl asUrl(asked);
	const QString location = asUrl.isLocalFile() ? asUrl.toLocalFile() : asked;
	const QString path	   = ToPath(location);

	if (!path.startsWith(QLatin1String("content://")) && CanRead(path))
		return (path);
	if (!location.startsWith(QLatin1String("content://")))
		return (QString());

	QFile in(location);

	if (!in.open(QIODevice::ReadOnly))
		return (QString());

	/* the display name decides the extension, which is how the core tells a disc from a cartridge */
	QString name = QUrl(location).fileName();

	if (!name.contains(QLatin1Char('.')))
		name = QFileInfo(location).fileName();
	name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|%]")), QStringLiteral("_"));
	if (name.isEmpty())
		name = QStringLiteral("game");
	if (!name.contains(QLatin1Char('.')))
		name += QStringLiteral(".bin");

	const QString folder = AppPaths::DataDir() + (keep ? QStringLiteral("/files") : QStringLiteral("/imports"));
	const QString target = folder + QLatin1Char('/') + name;

	QDir().mkpath(folder);
	/* a throw-away copy: only the last file opened this way is kept */
	if (!keep)
		for (const QFileInfo& old : QDir(folder).entryInfoList(QDir::Files))
			QFile::remove(old.absoluteFilePath());

	/* written beside the target and renamed at the end, so that a cancelled or failed copy leaves the old one */
	const QString partial = target + QStringLiteral(".part");
	QFile out(partial);

	if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return (QString());

	const qint64 total = in.size();
	qint64 done		   = 0;
	QByteArray chunk;

	while (!(chunk = in.read(4 * 1024 * 1024)).isEmpty())
	{
		if (out.write(chunk) != chunk.size())
		{
			out.close();
			QFile::remove(partial);
			return (QString());
		}
		done += chunk.size();
		if (progress && !progress(total > 0 ? int(done * 100 / total) : 0))
		{
			out.close();
			QFile::remove(partial);
			return (QString());
		}
	}
	out.close();
	QFile::remove(target);
	if (!QFile::rename(partial, target))
	{
		QFile::remove(partial);
		return (QString());
	}
	return (target);
}
} // namespace AndroidStorage
