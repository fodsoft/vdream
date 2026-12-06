// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "input_mapper.h"
#include "gamepad_poller.h"
#include "key_names.h"
#include "settings/core_settings.h"
#include <QKeyEvent>

QStringList InputMapper::Split(const QString& text)
{
	QStringList out;

	for (const QString& part : text.split(',', Qt::SkipEmptyParts))
		out << part.trimmed();
	return (out);
}

void InputMapper::Load(Console console)
{
	int count			   = 0;
	const BindingDef* defs = Bindings_Get(console, &count);
	const QString key	   = QString::fromUtf8(Console_Key(console));

	m_binds.clear();
	for (int i = 0; i < count; i++)
	{
		const QString name = QString::fromUtf8(defs[i].name);
		Bind bind;

		bind.bit   = defs[i].bit;
		bind.keys  = Split(CoreSettings::GetString("Keyboard." + key, name, QString::fromUtf8(defs[i].keys)).toLower());
		bind.pads  = Split(CoreSettings::GetString("Gamepad." + key, name, QString::fromUtf8(defs[i].pad)).toLower());
		bind.mouse = Split(CoreSettings::GetString("Mouse." + key, name, QString::fromUtf8(defs[i].mouse)).toLower());
		m_binds.append(bind);
	}

	const HotkeyDef* hot = Hotkeys_Get(&count);

	m_hotkeys.clear();
	for (int i = 0; i < count; i++)
	{
		HotBind bind;
		const QString name = QString::fromUtf8(hot[i].name);

		bind.keys = Split(CoreSettings::GetString("Hotkeys", name, QString::fromUtf8(hot[i].key)).toLower());
		for (const QString& alt :
			 Split(CoreSettings::GetString("HotkeysPad", name, QString::fromUtf8(hot[i].pad)).toLower()))
			bind.padCombos.append(alt.split('+', Qt::SkipEmptyParts));
		m_hotkeys.append(bind);
	}
	m_down.clear();
	m_previousHeld = 0;
}

void InputMapper::Key(const QKeyEvent* event, bool down)
{
	const QString name = KeyNames::FromEvent(event).toLower();

	if (name.isEmpty())
		return;
	if (down)
	{
		m_down.insert(name);
		m_tapped.insert(name);
	}
	else
		m_down.remove(name);
}

void InputMapper::MouseButton(int qtButton, bool down)
{
	const QString name = "mouse:" + KeyNames::MouseButtonName(qtButton).toLower();

	if (name.size() == 6)
		return;
	if (down)
		m_down.insert(name);
	else
		m_down.remove(name);
}

void InputMapper::ReleaseAll()
{
	m_down.clear();
	m_tapped.clear();
}

uint32_t InputMapper::ButtonMask(int player) const
{
	uint32_t mask = 0;

	for (const Bind& bind : m_binds)
	{
		bool held = false;

		if (player == 0)
		{
			for (const QString& k : bind.keys)
				held = held || m_down.contains(k);
			for (const QString& m : bind.mouse)
				held = held || m_down.contains("mouse:" + m);
		}
		for (const QString& p : bind.pads)
			held = held || GamepadPoller::Instance().Held(player, p);
		if (held)
			mask |= 1u << bind.bit;
	}
	return (mask);
}

void InputMapper::PollHotkeys(quint64* held, quint64* pressed)
{
	quint64 now = 0, tapped = 0;

	for (int h = 0; h < m_hotkeys.size(); h++)
	{
		bool down = false;

		for (const QString& k : m_hotkeys[h].keys)
		{
			down = down || m_down.contains(k);
			if (m_tapped.contains(k))
				tapped |= Q_UINT64_C(1) << h;
		}
		for (const QStringList& combo : m_hotkeys[h].padCombos)
		{
			for (int pad = 0; pad < 2 && !down; pad++)
			{
				bool all = !combo.isEmpty();

				for (const QString& button : combo)
					all = all && GamepadPoller::Instance().Held(pad, button);
				down = all;
			}
		}
		if (down)
			now |= Q_UINT64_C(1) << h;
	}
	m_tapped.clear();
	*held		   = now;
	*pressed	   = (now & ~m_previousHeld) | tapped;
	m_previousHeld = now;
}
