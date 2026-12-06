// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "launch_options.h"
#include "settings/core_settings.h"
#include <QCoreApplication>

extern "C"
{
#include "settings.h"
}

bool LaunchOptions::HasGame() const
{
	return (bootBios || !romPath.isEmpty());
}

bool LaunchOptions::Parse(const QStringList& args, LaunchOptions* out, QString* error)
{
	*out = LaunchOptions();
	for (int i = 0; i < args.size(); i++)
	{
		const QString& arg	= args.at(i);
		const Console flag	= Console_FromFlag(arg.toUtf8().constData());
		const bool more		= i + 1 < args.size();
		const QString value = more ? args.at(i + 1) : QString();

		if (flag != CONSOLE_NONE)
			out->console = flag;
		else if (arg == "-h" || arg == "--help")
			out->help = true;
		else if (arg == "-bios" && more)
			out->bios = args.at(++i);
		else if (arg == "-card" && more)
			out->card = args.at(++i);
		else if (arg == "-backend" && more)
			out->backend = args.at(++i);
		else if (arg == "-filter" && more)
			out->filter = args.at(++i);
		else if (arg == "-res" && more)
			out->resolution = args.at(++i).toInt();
		else if (arg == "-speed" && more)
			out->speed = args.at(++i).toInt();
		else if (arg == "-homebrew")
			out->homebrew = true;
		else if (arg == "-bootbios")
			out->bootBios = true;
		else if (arg == "-fullscreen")
			out->fullscreen = true;
		else if (arg == "-ini" || arg == "-trace")
		{
			/* Only meaningful to vdcore: the settings file is always the one next
			 * to the program here, and the diagnostics need a terminal. */
			if (more)
				i++;
		}
		else if (arg == "-debug")
			continue;
		else if (!arg.startsWith('-'))
			out->romPath = arg;
		else
		{
			*error = QObject::tr("Unknown option or missing value: %1").arg(arg);
			return (false);
		}
	}
	if (out->bootBios)
	{
		if (out->console != CONSOLE_NONE && out->console != CONSOLE_VFLASH)
		{
			*error = QObject::tr("-bootbios only works with the V.Flash.");
			return (false);
		}
		out->console = CONSOLE_VFLASH;
	}
	return (true);
}

QString LaunchOptions::Usage()
{
	return (QObject::tr("Usage: vdream [-vsmile|-vsmilebaby|-vflash] [<rom_or_disc>] [options]\n"
						"\n"
						"  -bootbios     V.Flash: start the BIOS with no disc\n"
						"  -homebrew     skip the check of the game against the known-game lists\n"
						"  -bios <path>  BIOS file or folder\n"
						"  -card <file>  V.Flash: memory card image\n"
						"  -res <n>      V.Flash: internal resolution\n"
						"  -backend <n>  rendering backend\n"
						"  -filter <n>   nearest, linear, fxaa, xbrz2, xbrz3, xbrz4\n"
						"  -speed <pct>  emulation speed in percent\n"
						"  -fullscreen   start in full screen\n"
						"  -h, --help    show this help\n"
						"\n"
						"The options are the ones of vdcore; -ini, -trace and -debug are accepted and ignored.\n"
						"Without a console flag it is guessed from the file."));
}

void LaunchOptions::ApplyToCoreSettings() const
{
	const Console first = console == CONSOLE_NONE ? CONSOLE_VSMILE : console;
	const Console last	= console == CONSOLE_NONE ? CONSOLE_VFLASH : console;

	for (int c = first; c <= last; c++)
	{
		char gfx[48], emu[48];

		ConsoleSettings_Section("Graphics", (Console)c, gfx, sizeof(gfx));
		ConsoleSettings_Section("Emulation", (Console)c, emu, sizeof(emu));
		if (!backend.isEmpty())
			CoreSettings::SetString(gfx, "Backend", backend);
		if (!filter.isEmpty())
			CoreSettings::SetString(gfx, "Filter", filter);
		if (resolution > 0)
			CoreSettings::SetInt(gfx, "Resolution", resolution);
		if (fullscreen)
			CoreSettings::SetBool(gfx, "Fullscreen", true);
		if (speed > 0)
			CoreSettings::SetInt(emu, "Speed", speed);
		if (!bios.isEmpty())
		{
			const QString key = QString::fromUtf8(Console_Key((Console)c));

			CoreSettings::SetString("Bios", key, bios);
			CoreSettings::SetBool("Bios", "Use." + key, true);
		}
	}
	if (!card.isEmpty())
		CoreSettings::SetString("Paths", "Card", card);
}
