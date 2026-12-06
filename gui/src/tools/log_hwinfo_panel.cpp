// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "log_hwinfo_panel.h"

extern "C"
{
#include "cpuinfo.h"
#include "log.h"
}

#include <QTabWidget>
#include <QPlainTextEdit>
#include <QLabel>
#include <QVBoxLayout>
#include <QSysInfo>
#include <QDateTime>

// The log sink bridges core/common/log.c's C callback API to this Qt
// widget. Only one LogHwInfoPanel is expected to exist at a time (it's
// owned by MainWindow's single dock), so a plain static pointer is
// enough rather than building out a signal/slot registry for one
// instance.
static LogHwInfoPanel* s_activePanel = nullptr;

static void QtLogSink(const LogEntry* entry, void* userData)
{
	(void)userData;
	if (!s_activePanel)
	{
		return;
	}
	static const char* levelNames[] = {"DEBUG", "INFO", "WARN", "ERROR"};
	QString line = QString("[%1][%2] %3").arg(levelNames[entry->level]).arg(entry->tag).arg(entry->text);
	QMetaObject::invokeMethod(s_activePanel, "AppendLogLine", Qt::QueuedConnection, Q_ARG(QString, line));
}

LogHwInfoPanel::LogHwInfoPanel(QWidget* parent) : QWidget(parent)
{
	s_activePanel = this;
	Log_AddSink(QtLogSink, nullptr);

	QTabWidget* tabs = new QTabWidget(this);

	m_logView = new QPlainTextEdit(this);
	m_logView->setReadOnly(true);
	m_logView->setMaximumBlockCount(4000);
	m_logView->setStyleSheet("font-family: Consolas, monospace; font-size: 11px;");
	tabs->addTab(m_logView, tr("Log"));

	m_hwInfoLabel = new QLabel(BuildHardwareSummary(), this);
	m_hwInfoLabel->setContentsMargins(10, 10, 10, 10);
	m_hwInfoLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
	tabs->addTab(m_hwInfoLabel, tr("System Info"));

	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->addWidget(tabs);
	setMaximumHeight(220);

	// Backfill whatever was already logged before this panel existed
	// (e.g. core init messages logged during startup, before the user
	// opens Tools > Log panel for the first time).
	LogEntry recent[256];
	uint32_t count = Log_GetRecent(recent, 256);
	for (uint32_t i = 0; i < count; i++)
	{
		static const char* levelNames[] = {"DEBUG", "INFO", "WARN", "ERROR"};
		AppendLogLine(QString("[%1][%2] %3").arg(levelNames[recent[i].level]).arg(recent[i].tag).arg(recent[i].text));
	}
}

LogHwInfoPanel::~LogHwInfoPanel()
{
	Log_RemoveSink(QtLogSink, nullptr);
	if (s_activePanel == this)
	{
		s_activePanel = nullptr;
	}
}

void LogHwInfoPanel::AppendLogLine(const QString& line)
{
	m_logView->appendPlainText(line);
}

QString LogHwInfoPanel::BuildHardwareSummary() const
{
	char simdSummary[128];
	HostCpu_Summary(simdSummary, sizeof(simdSummary));

	return (QString("<b>Operating System:</b> %1 (%2)<br>"
					"<b>Kernel:</b> %3 %4<br>"
					"<b>CPU architecture:</b> %5<br>"
					"<b>Detected SIMD extensions:</b> %6<br>"
					"<b>Build:</b> V.Dream (VDREAM_API_ABI_VERSION reported by core at runtime)<br>")
				.arg(QSysInfo::prettyProductName())
				.arg(QSysInfo::productType())
				.arg(QSysInfo::kernelType())
				.arg(QSysInfo::kernelVersion())
				.arg(QSysInfo::currentCpuArchitecture())
				.arg(QString::fromUtf8(simdSummary)));
}
