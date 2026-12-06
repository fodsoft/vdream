// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "key_names.h"
#include <QKeyEvent>
#include <QHash>

namespace
{
struct Named
{
	int key;
	const char* name;
};

const Named kPlain[] = {
	{Qt::Key_Up, "Up"},
	{Qt::Key_Down, "Down"},
	{Qt::Key_Left, "Left"},
	{Qt::Key_Right, "Right"},
	{Qt::Key_Return, "Return"},
	{Qt::Key_Escape, "Escape"},
	{Qt::Key_Space, "Space"},
	{Qt::Key_Tab, "Tab"},
	{Qt::Key_Backspace, "Backspace"},
	{Qt::Key_Delete, "Delete"},
	{Qt::Key_Insert, "Insert"},
	{Qt::Key_Home, "Home"},
	{Qt::Key_End, "End"},
	{Qt::Key_PageUp, "PageUp"},
	{Qt::Key_PageDown, "PageDown"},
	{Qt::Key_Shift, "Left Shift"},
	{Qt::Key_Control, "Left Ctrl"},
	{Qt::Key_Alt, "Left Alt"},
	{Qt::Key_CapsLock, "CapsLock"},
	{Qt::Key_Minus, "-"},
	{Qt::Key_Equal, "="},
	{Qt::Key_Plus, "="},
	{Qt::Key_Semicolon, ";"},
	{Qt::Key_Apostrophe, "'"},
	{Qt::Key_BracketLeft, "["},
	{Qt::Key_BracketRight, "]"},
	{Qt::Key_Backslash, "\\"},
	{Qt::Key_QuoteLeft, "`"},
	{Qt::Key_Period, "."},
	{Qt::Key_Slash, "/"},
};

/* Same keys when they come from the numeric keypad. */
const Named kKeypad[] = {
	{Qt::Key_Enter, "Keypad Enter"}, {Qt::Key_Return, "Keypad Enter"}, {Qt::Key_Plus, "Keypad +"},
	{Qt::Key_Minus, "Keypad -"},	 {Qt::Key_Asterisk, "Keypad *"},   {Qt::Key_Slash, "Keypad /"},
	{Qt::Key_Period, "Keypad ."},	 {Qt::Key_Comma, "Keypad ."},
};
} // namespace

QString KeyNames::FromEvent(const QKeyEvent* event)
{
	const int key	  = event->key();
	const bool keypad = event->modifiers() & Qt::KeypadModifier;

	if (key >= Qt::Key_A && key <= Qt::Key_Z)
		return (QString(QChar(key)));
	if (key >= Qt::Key_0 && key <= Qt::Key_9)
		return (keypad ? QString("Keypad %1").arg(key - Qt::Key_0) : QString::number(key - Qt::Key_0));
	if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
		return (QString("F%1").arg(key - Qt::Key_F1 + 1));
	if (key == Qt::Key_Enter)
		return ("Keypad Enter");
	if (keypad)
	{
		for (const Named& n : kKeypad)
		{
			if (n.key == key)
				return (QString::fromLatin1(n.name));
		}
	}
	for (const Named& n : kPlain)
	{
		if (n.key == key)
			return (QString::fromLatin1(n.name));
	}
	return (QString());
}

QString KeyNames::MouseButtonName(int qtButton)
{
	switch (qtButton)
	{
		case Qt::LeftButton:
			return ("Left");
		case Qt::MiddleButton:
			return ("Middle");
		case Qt::RightButton:
			return ("Right");
		case Qt::BackButton:
			return ("X1");
		case Qt::ForwardButton:
			return ("X2");
		default:
			return (QString());
	}
}
