// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "dead_zone.h"
#include "settings/settings_manager.h"
#include <QtGlobal>

namespace DeadZone
{
namespace
{
int Side(const QString& key)
{
	return (qBound(0, SettingsManager::Instance().Value(key, 0).toInt(), kMaxSide));
}

/* Two sides that together are over the ceiling are both scaled down in proportion until they fit. */
void FitAxis(int* first, int* second)
{
	const int total = *first + *second;

	if (total <= kMaxAxis)
		return;
	*first	= *first * kMaxAxis / total;
	*second = *second * kMaxAxis / total;
}
} // namespace

Values Clamped(const Values& values)
{
	Values out = values;

	out.left   = qBound(0, out.left, kMaxSide);
	out.right  = qBound(0, out.right, kMaxSide);
	out.top	   = qBound(0, out.top, kMaxSide);
	out.bottom = qBound(0, out.bottom, kMaxSide);
	FitAxis(&out.left, &out.right);
	FitAxis(&out.top, &out.bottom);
	return (out);
}

Values Load()
{
	SettingsManager& settings = SettingsManager::Instance();
	Values values;

	values.enabled = settings.Value("Touch/DeadZoneEnabled", false).toBool();
	values.left	   = Side("Touch/DeadZoneLeft");
	values.top	   = Side("Touch/DeadZoneTop");
	values.right   = Side("Touch/DeadZoneRight");
	values.bottom  = Side("Touch/DeadZoneBottom");
	return (Clamped(values));
}

void Save(const Values& values)
{
	SettingsManager& settings = SettingsManager::Instance();
	const Values safe		  = Clamped(values);

	settings.SetValue("Touch/DeadZoneEnabled", safe.enabled);
	settings.SetValue("Touch/DeadZoneLeft", safe.left);
	settings.SetValue("Touch/DeadZoneTop", safe.top);
	settings.SetValue("Touch/DeadZoneRight", safe.right);
	settings.SetValue("Touch/DeadZoneBottom", safe.bottom);
}

QMargins Margins(const Values& values, const QSize& window)
{
	if (!values.enabled)
		return (QMargins());

	const Values safe = Clamped(values);

	return (QMargins(window.width() * safe.left / 100, window.height() * safe.top / 100, window.width() * safe.right / 100,
					 window.height() * safe.bottom / 100));
}
} // namespace DeadZone
