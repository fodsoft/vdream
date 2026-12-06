// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
extern "C"
{
#include "hash.h"
}
#include <QCoreApplication>
#include <QCursor>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QThread>

/* While alive, long core jobs started on the UI thread (hashing a disc,
 * loading it into memory) keep the window repainting and answering the system,
 * so it is not marked as not responding. Input is held back until the job ends,
 * and a busy cursor shows that something is going on. */
class BusyPump
{
public:
	BusyPump()
	{
		s_clock.start();
		QGuiApplication::setOverrideCursor(Qt::BusyCursor);
		Hash_SetBusyHook(&BusyPump::Pump, nullptr);
	}
	~BusyPump()
	{
		Hash_SetBusyHook(nullptr, nullptr);
		QGuiApplication::restoreOverrideCursor();
	}
	BusyPump(const BusyPump&)			 = delete;
	BusyPump& operator=(const BusyPump&) = delete;

private:
	static void Pump(void*)
	{
		if (QThread::currentThread() != QCoreApplication::instance()->thread() || s_clock.elapsed() < 30)
			return;
		QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
		s_clock.restart();
	}
	static inline QElapsedTimer s_clock;
};
