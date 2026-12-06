// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_LOG_HWINFO_PANEL_H
#define VDREAM_LOG_HWINFO_PANEL_H

#include <QWidget>

class QPlainTextEdit;
class QLabel;
class QTimer;

/*
 * Shown/hidden via Tools > "Log && System Info Panel". Two tabs: a
 * rolling log (fed by core/common/log.c through a sink registered in
 * main.cpp) and a static hardware/OS summary (CPU, detected SIMD
 * extensions, OS version, active render backend) in the spirit of
 * Vita3K's info panel.
 *
 * Not compiled into Android builds at all (see gui/CMakeLists.txt) --
 * a dockable desktop-style bottom strip doesn't fit a phone screen, and
 * several of the details it surfaces are desktop-oriented to begin with.
 */
class LogHwInfoPanel : public QWidget
{
	Q_OBJECT

  public:
	explicit LogHwInfoPanel(QWidget* parent = nullptr);
	~LogHwInfoPanel() override;

	/* Invoked through the meta-object system from the log sink, so it must be declared as such. */
	Q_INVOKABLE void AppendLogLine(const QString& line);

  private:
	QString BuildHardwareSummary() const;

	QPlainTextEdit* m_logView = nullptr;
	QLabel* m_hwInfoLabel	  = nullptr;
};

#endif // VDREAM_LOG_HWINFO_PANEL_H
