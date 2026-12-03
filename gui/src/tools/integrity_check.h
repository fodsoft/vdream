// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_INTEGRITY_CHECK_H
#define VDREAM_INTEGRITY_CHECK_H

#include <QString>
#include <QStringList>
#include <functional>

struct IntegrityResult
{
	bool manifestFound = false;
	bool cancelled	   = false;
	int checked		   = 0;
	QStringList modified;
	QStringList missing;
};

/* Compares the files next to the executable with the SHA-256 manifest written when V.Dream was built. */
class IntegrityCheck
{
  public:
	static QString ManifestPath();
	/* progress(done, total) returns false to stop. */
	static IntegrityResult Run(const std::function<bool(int, int)>& progress);
};

#endif
