// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "device_orientation.h"
#include "settings/settings_manager.h"

#ifdef Q_OS_ANDROID
#	include <QCoreApplication>
#	include <QJniObject>

namespace
{
/* ActivityInfo.SCREEN_ORIENTATION_* */
enum
{
	Landscape		 = 0,
	Portrait		 = 1,
	ReverseLandscape = 8,
	ReversePortrait	 = 9,
	SensorLandscape	 = 6,
	SensorPortrait	 = 7,
	FullSensor		 = 10
};

int Requested(const QString& mode, const QString& portraitFlip, const QString& landscapeFlip)
{
	if (mode == "portrait")
		return (portraitFlip == "normal" ? Portrait : portraitFlip == "reverse" ? ReversePortrait : SensorPortrait);
	if (mode == "landscape")
		return (landscapeFlip == "normal" ? Landscape : landscapeFlip == "reverse" ? ReverseLandscape : SensorLandscape);
	return (FullSensor);
}
} // namespace
#endif

namespace DeviceOrientation
{
void Apply(const QString& mode, const QString& portraitFlip, const QString& landscapeFlip)
{
#ifdef Q_OS_ANDROID
	const int value = Requested(mode, portraitFlip, landscapeFlip);

	QNativeInterface::QAndroidApplication::runOnAndroidMainThread(
		[value]()
		{
			const QJniObject activity = QNativeInterface::QAndroidApplication::context();

			if (activity.isValid())
				activity.callMethod<void>("setRequestedOrientation", "(I)V", value);
		});
#else
	Q_UNUSED(mode);
	Q_UNUSED(portraitFlip);
	Q_UNUSED(landscapeFlip);
#endif
}

void ApplySaved()
{
	const SettingsManager& settings = SettingsManager::Instance();

	Apply(settings.DeviceOrientation(), settings.PortraitFlip(), settings.LandscapeFlip());
}
} // namespace DeviceOrientation
