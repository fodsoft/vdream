// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_LANGUAGE_H
#define VDREAM_LANGUAGE_H

#include <QString>

namespace Language
{
/* Installs the translators for the saved language ("auto" follows the system).
 * Call it once, before any window exists. */
void Install();

/* The locale names V.Dream is translated into, besides English. */
QStringList Available();
} // namespace Language

#endif
