// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_DEVICE_ORIENTATION_H
#define VDREAM_DEVICE_ORIENTATION_H

#include <QString>

namespace DeviceOrientation
{
/* Mode: "auto", "portrait" or "landscape". Flip: "sensor", "normal" or "reverse". */
void Apply(const QString& mode, const QString& portraitFlip, const QString& landscapeFlip);

/* Reads the three saved values and applies them. Does nothing off Android. */
void ApplySaved();
} // namespace DeviceOrientation

#endif
