// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_DIALOGS_H
#define VDREAM_DIALOGS_H

#include <QLineEdit>
#include <QMessageBox>
#include <QString>
#include <functional>

class QDialog;
class QWidget;

/*
 * Every question, message and dialog of the program goes through here.
 *
 * On a desktop these are the usual QMessageBox / QDialog::exec calls. On the phone a dialog of its own is a
 * second native window, which Android places badly and sends touches to unreliably (the buttons of the first
 * "allow access" box did nothing), so there the same dialogs are shown inside the main window instead: a
 * message or a short form as a card over a dimmed window, a bigger dialog as a full page with a back arrow.
 * The calling code does not change: Exec() returns when the dialog is done, like exec() does.
 */
namespace Dialogs
{
/* QDialog::exec(), shown inside the window of its parent on the phone. */
int Exec(QDialog* dialog);

QMessageBox::StandardButton Information(QWidget* parent, const QString& title, const QString& text);
QMessageBox::StandardButton Warning(QWidget* parent, const QString& title, const QString& text);
QMessageBox::StandardButton Critical(QWidget* parent, const QString& title, const QString& text);

/* QInputDialog::getText(). */
QString GetText(QWidget* parent, const QString& title, const QString& label, QLineEdit::EchoMode mode = QLineEdit::Normal,
				const QString& text = QString(), bool* ok = nullptr);

/* A dialog that is shown and driven without exec() (a progress dialog) takes its place in the window for as long as
 * this object lives. */
class Presenter
{
  public:
	explicit Presenter(QDialog* dialog);
	~Presenter();
	Presenter(const Presenter&)			   = delete;
	Presenter& operator=(const Presenter&) = delete;

  private:
	void* m_session = nullptr;
};

/* A window that is not a dialog (the debugger) as a page of the main window on the phone; elsewhere it is simply
 * shown. The page closes with the back arrow or when the widget hides itself. */
void ShowPage(QWidget* from, QWidget* page, const QString& title);

/* Android's Back button and Esc close the layer on top. A layer that is not made here (a sheet) registers itself. */
void RegisterLayer(QWidget* layer, const std::function<void()>& back);
} // namespace Dialogs

#endif
