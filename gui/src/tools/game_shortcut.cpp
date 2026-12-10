// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "platform/dialogs.h"
#include "game_shortcut.h"
#include "app_paths.h"
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QRegularExpression>
#include <QMessageBox>
#include <QRadioButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QVBoxLayout>

#if defined(Q_OS_WIN)
#	include <windows.h>
#	include <shlobj.h>
#	include <shobjidl.h>
#elif defined(Q_OS_ANDROID)
#	include <QJniEnvironment>
#	include <QJniObject>
#endif

namespace
{
QString FileSafe(const QString& title)
{
	QString name = title;

	name.replace(QRegularExpression("[\\\\/:*?\"<>|]"), "_");
	name = name.trimmed();
	return (name.isEmpty() ? QStringLiteral("Game") : name);
}

QString Quote(const QString& text)
{
	QString escaped = text;

	escaped.replace('"', "\\\"");
	return ("\"" + escaped + "\"");
}

QString ExecutablePath(GameShortcut::Target target)
{
	if (target == GameShortcut::Target::VDream)
	{
		const QString appImage = qEnvironmentVariable("APPIMAGE");

		return (appImage.isEmpty() ? QCoreApplication::applicationFilePath() : appImage);
	}
#ifdef Q_OS_WIN
	return (QCoreApplication::applicationDirPath() + "/vdcore.exe");
#else
	return (QCoreApplication::applicationDirPath() + "/vdcore");
#endif
}

#if defined(Q_OS_WIN)
/* A shortcut needs an .ico; one that holds the PNG as it is works from Vista on. */
QString WindowsIcon(Console console)
{
	QFile png(GameShortcut::IconPath(console));
	const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/shortcut_icons";
	const QString out = dir + "/" + QFileInfo(png).completeBaseName() + ".ico";
	const QImage image(png.fileName());

	if (image.isNull() || !QDir().mkpath(dir) || !png.open(QIODevice::ReadOnly))
		return (QCoreApplication::applicationFilePath());

	const QByteArray data = png.readAll();
	QByteArray ico;
	auto put16 = [&ico](quint16 v) { ico.append(char(v & 0xFF)).append(char(v >> 8)); };
	auto put32 = [&ico](quint32 v)
	{
		for (int i = 0; i < 4; i++)
			ico.append(char((v >> (8 * i)) & 0xFF));
	};

	put16(0);
	put16(1);
	put16(1);
	ico.append(char(image.width() >= 256 ? 0 : image.width()));
	ico.append(char(image.height() >= 256 ? 0 : image.height()));
	ico.append(char(0)).append(char(0));
	put16(1);
	put16(32);
	put32(quint32(data.size()));
	put32(22);
	ico.append(data);

	QSaveFile file(out);

	if (!file.open(QIODevice::WriteOnly) || file.write(ico) != ico.size() || !file.commit())
		return (QCoreApplication::applicationFilePath());
	return (out);
}

bool CreateNative(const GameShortcut::Request& request, QString* where, QString* error)
{
	const QString exe	   = QDir::toNativeSeparators(ExecutablePath(request.target));
	const QString folder   = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
	const QString linkPath = QDir::toNativeSeparators(folder + "/" + FileSafe(request.title) + ".lnk");
	QStringList quoted;
	IShellLinkW* link	   = nullptr;
	IPersistFile* file	   = nullptr;
	bool ok				   = false;
	const bool initialised = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));

	for (const QString& arg : GameShortcut::Arguments(request))
		quoted << (arg.contains(' ') ? Quote(QDir::toNativeSeparators(arg)) : arg);
	if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
								   reinterpret_cast<void**>(&link))))
	{
		link->SetPath(reinterpret_cast<const wchar_t*>(exe.utf16()));
		link->SetArguments(reinterpret_cast<const wchar_t*>(quoted.join(' ').utf16()));
		link->SetWorkingDirectory(
			reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(QFileInfo(exe).absolutePath()).utf16()));
		link->SetIconLocation(
			reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(WindowsIcon(request.console)).utf16()), 0);
		link->SetDescription(reinterpret_cast<const wchar_t*>(request.title.utf16()));
		if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))))
		{
			ok = SUCCEEDED(file->Save(reinterpret_cast<const wchar_t*>(linkPath.utf16()), TRUE));
			file->Release();
		}
		link->Release();
	}
	if (initialised)
		CoUninitialize();
	if (!ok)
		*error = QObject::tr("Windows could not create %1.").arg(linkPath);
	else
		*where = linkPath;
	return (ok);
}

#elif defined(Q_OS_ANDROID)
bool CreateNative(const GameShortcut::Request& request, QString* where, QString* error)
{
	QJniObject activity		 = QNativeInterface::QAndroidApplication::context();
	const QJniObject service = activity.callObjectMethod("getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;",
														 QJniObject::fromString("shortcut").object<jstring>());

	if (!service.isValid() || !service.callMethod<jboolean>("isRequestPinShortcutSupported"))
	{
		*error = QObject::tr("This launcher cannot pin shortcuts to the home screen.");
		return (false);
	}

	QImage icon =
		QImage(GameShortcut::IconPath(request.console)).scaled(192, 192, Qt::KeepAspectRatio, Qt::SmoothTransformation);

	icon = icon.convertToFormat(QImage::Format_ARGB32);

	QJniEnvironment env;
	jintArray pixels = env->NewIntArray(icon.width() * icon.height());

	env->SetIntArrayRegion(pixels, 0, icon.width() * icon.height(), reinterpret_cast<const jint*>(icon.constBits()));

	const QJniObject config = QJniObject::getStaticObjectField("android/graphics/Bitmap$Config", "ARGB_8888",
															   "Landroid/graphics/Bitmap$Config;");
	const QJniObject bitmap = QJniObject::callStaticObjectMethod(
		"android/graphics/Bitmap", "createBitmap", "([IIILandroid/graphics/Bitmap$Config;)Landroid/graphics/Bitmap;",
		pixels, icon.width(), icon.height(), config.object());

	env->DeleteLocalRef(pixels);

	const QJniObject packageManager =
		activity.callObjectMethod("getPackageManager", "()Landroid/content/pm/PackageManager;");
	const QJniObject packageName = activity.callObjectMethod("getPackageName", "()Ljava/lang/String;");
	const QJniObject intent		 = packageManager.callObjectMethod(
		 "getLaunchIntentForPackage", "(Ljava/lang/String;)Landroid/content/Intent;", packageName.object<jstring>());
	const QJniObject extraKey	= QJniObject::fromString("vdream_args");
	const QJniObject extraValue = QJniObject::fromString(GameShortcut::Arguments(request).join(' '));

	intent.callObjectMethod("putExtra", "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;",
							extraKey.object<jstring>(), extraValue.object<jstring>());

	const QJniObject id = QJniObject::fromString("vdream-" + QString::number(qHash(request.gamePath)));
	QJniObject builder("android/content/pm/ShortcutInfo$Builder", "(Landroid/content/Context;Ljava/lang/String;)V",
					   activity.object(), id.object<jstring>());
	const QJniObject label		= QJniObject::fromString(request.title);
	const QJniObject iconObject = QJniObject::callStaticObjectMethod(
		"android/graphics/drawable/Icon", "createWithBitmap",
		"(Landroid/graphics/Bitmap;)Landroid/graphics/drawable/Icon;", bitmap.object());

	builder.callObjectMethod("setShortLabel", "(Ljava/lang/CharSequence;)Landroid/content/pm/ShortcutInfo$Builder;",
							 label.object<jstring>());
	builder.callObjectMethod("setIcon", "(Landroid/graphics/drawable/Icon;)Landroid/content/pm/ShortcutInfo$Builder;",
							 iconObject.object());
	builder.callObjectMethod("setIntent", "(Landroid/content/Intent;)Landroid/content/pm/ShortcutInfo$Builder;",
							 intent.object());

	const QJniObject info = builder.callObjectMethod("build", "()Landroid/content/pm/ShortcutInfo;");
	const bool ok		  = service.callMethod<jboolean>("requestPinShortcut",
														 "(Landroid/content/pm/ShortcutInfo;Landroid/content/IntentSender;)Z",
														 info.object(), static_cast<jobject>(nullptr));

	if (!ok)
		*error = QObject::tr("Android refused the shortcut.");
	else
		*where = QObject::tr("the home screen (confirm the prompt shown by Android)");
	return (ok);
}

#else
QString DesktopExecValue(const QString& text)
{
	QString escaped = text;

	escaped.replace('\\', "\\\\\\\\")
		.replace('"', "\\\\\"")
		.replace('`', "\\\\`")
		.replace('$', "\\\\$")
		.replace('%', "%%");
	return ("\"" + escaped + "\"");
}

bool WriteDesktopFile(const QString& path, const GameShortcut::Request& request)
{
	QStringList exec;
	QSaveFile file(path);

	exec << DesktopExecValue(ExecutablePath(request.target));
	for (const QString& arg : GameShortcut::Arguments(request))
		exec << (arg.startsWith('-') ? arg : DesktopExecValue(arg));

	QString name = request.title;

	name.replace('\n', ' ');
	if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly))
		return (false);

	const QString text =
		QStringLiteral("[Desktop Entry]\nType=Application\nName=%1\nExec=%2\nPath=%3\nIcon=%4\n"
					   "Terminal=false\nCategories=Game;Emulator;\n")
			.arg(name, exec.join(' '), QCoreApplication::applicationDirPath(), GameShortcut::IconPath(request.console));

	if (file.write(text.toUtf8()) < 0 || !file.commit())
		return (false);
	return (QFile::setPermissions(path, QFile::permissions(path) | QFileDevice::ExeOwner | QFileDevice::ExeGroup |
											QFileDevice::ExeOther));
}

bool CreateNative(const GameShortcut::Request& request, QString* where, QString* error)
{
	const QString file	  = FileSafe(request.title) + ".desktop";
	const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
	const QString apps	  = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
	QStringList written;

	if (!desktop.isEmpty() && QDir(desktop).exists() && WriteDesktopFile(desktop + "/" + file, request))
		written << desktop + "/" + file;
	if (WriteDesktopFile(apps + "/" + file, request))
		written << apps + "/" + file;
	if (written.isEmpty())
	{
		*error = QObject::tr("Could not write %1.").arg(file);
		return (false);
	}
	*where = written.join('\n');
	return (true);
}
#endif
} // namespace

namespace GameShortcut
{
QString IconPath(Console console)
{
	const char* file = console == CONSOLE_VFLASH	   ? "vflash.png"
					   : console == CONSOLE_VSMILEBABY ? "vsmilebaby.png"
													   : "vsmile.png";

	return (AppPaths::AssetDir() + "/img/" + file);
}

QStringList Arguments(const Request& request)
{
	QStringList args;

	if (request.console != CONSOLE_NONE)
		args << QString::fromUtf8(Console_Flag(request.console));
	args << request.gamePath;
	return (args);
}

bool TargetAvailable(Target target, QString* reason)
{
#ifdef Q_OS_ANDROID
	if (target == Target::VDCore)
	{
		*reason = QObject::tr("Android has no separate vdcore program: the core runs inside V.Dream.");
		return (false);
	}
#else
	if (target == Target::VDCore && !QFile::exists(ExecutablePath(target)))
	{
		*reason = QObject::tr("vdcore was not found next to V.Dream.");
		return (false);
	}
#endif
	Q_UNUSED(reason)
	return (true);
}

bool Create(const Request& request, QString* where, QString* error)
{
	QString why;

	if (!TargetAvailable(request.target, &why))
	{
		*error = why;
		return (false);
	}
	return (CreateNative(request, where, error));
}

void Run(QWidget* parent, const QString& title, const QString& gamePath, Console console)
{
	QDialog dialog(parent);
	QVBoxLayout* layout = new QVBoxLayout(&dialog);
	QRadioButton* full	= new QRadioButton(QObject::tr("Launch with V.Dream (the full emulator)"), &dialog);
	QRadioButton* core =
		new QRadioButton(QObject::tr("Launch with vdcore (the standalone core, no library window)"), &dialog);
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	QString why;

	dialog.setWindowTitle(QObject::tr("Create shortcut"));
	layout->addWidget(new QLabel(QObject::tr("Shortcut for \"%1\":").arg(title), &dialog));
	layout->addWidget(full);
	layout->addWidget(core);
	layout->addWidget(buttons);
	full->setChecked(true);
	if (!TargetAvailable(Target::VDCore, &why))
	{
		core->setEnabled(false);
		core->setToolTip(why);
	}
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	if (Dialogs::Exec(&dialog) != QDialog::Accepted)
		return;

	Request request;
	QString where, error;

	request.title	 = title;
	request.gamePath = QFileInfo(gamePath).absoluteFilePath();
	request.console	 = console;
	request.target	 = core->isChecked() ? Target::VDCore : Target::VDream;
	if (Create(request, &where, &error))
		Dialogs::Information(parent, QObject::tr("Create shortcut"),
								 QObject::tr("Shortcut created in:\n%1").arg(where));
	else
		Dialogs::Warning(parent, QObject::tr("Create shortcut"), error);
}
} // namespace GameShortcut
