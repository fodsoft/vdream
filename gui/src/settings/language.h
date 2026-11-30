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
