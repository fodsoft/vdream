// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "android_storage.h"
#include <QCoreApplication>
#include <QDir>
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

QString ToPath(const QString& location)
{
	if (!location.startsWith(QLatin1String("content://")))
		return (location);

	const QUrl url(location);
	const QString path = url.path(); /* decoded: /tree/primary:Games/document/primary:Games/Sub */
	QString id;

	/* the document names the folder when there is one; the tree is where the picker was opened */
	const int document = path.indexOf(QLatin1String("/document/"));
	const int tree	   = path.indexOf(QLatin1String("/tree/"));

	if (document >= 0)
		id = path.mid(document + 10);
	else if (tree >= 0)
		id = path.mid(tree + 6);
	else
		return (location);
	if (id.contains(QLatin1Char('/')) && document < 0)
		id = id.left(id.indexOf(QLatin1Char('/')));

	if (id.startsWith(QLatin1String("raw:"))) /* the Downloads provider */
		return (QDir::cleanPath(id.mid(4)));

	if (url.host() != QLatin1String("com.android.externalstorage.documents"))
		return (location);
	const int colon = id.indexOf(QLatin1Char(':'));

	if (colon < 0)
		return (location);
	const QString volume = id.left(colon);
	const QString inside = id.mid(colon + 1);
	const QString root	 = volume == QLatin1String("primary") ? QStringLiteral("/storage/emulated/0")
															  : QStringLiteral("/storage/") + volume;

	return (QDir::cleanPath(root + QLatin1Char('/') + inside));
}
} // namespace AndroidStorage
