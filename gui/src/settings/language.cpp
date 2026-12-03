// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "language.h"
#include "settings_manager.h"
#include <QCoreApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

namespace
{
QString Resolve(const QString& saved)
{
	if (saved != "auto")
		return (saved);

	for (const QString& name : QLocale::system().uiLanguages())
	{
		const QString language = name.section('-', 0, 0);

		if (language == "es")
			return ("es_ES");
		if (language == "fr")
			return ("fr_FR");
		if (language == "en")
			break;
	}
	return ("en");
}
} // namespace

namespace Language
{
QStringList Available()
{
	return {"es_ES", "fr_FR"};
}

void Install()
{
	const QString name = Resolve(SettingsManager::Instance().Language());

	if (name == "en")
		return;

	/* Qt's own texts (standard buttons, file dialogs) */
	QTranslator* qt = new QTranslator(qApp);

	if (qt->load("qtbase_" + name.section('_', 0, 0), QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
		qApp->installTranslator(qt);
	else
		delete qt;

	QTranslator* own = new QTranslator(qApp);

	if (own->load(":/i18n/vdream_" + name + ".qm"))
		qApp->installTranslator(own);
	else
		delete own;

	QLocale::setDefault(QLocale(name));
}
} // namespace Language
