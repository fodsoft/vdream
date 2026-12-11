// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "platform/dialogs.h"
#include "app_paths.h"
#include "embedded_game_widget.h"
#include "theme/blue_style.h"
#include "theme/theme_manager.h"
#include "busy_pump.h"
#include "debugger.h"
#include "input/gamepad_poller.h"
#include "input/touch_controls.h"
#include "library/cover_store.h"
#include "library/library_model.h"
#include "settings/core_settings.h"
#include "settings/game_settings.h"
#include "settings/settings_manager.h"
#include "threads.h"
#include "settings.h"

#include <QAudioFormat>
#include <QAudioSink>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMediaDevices>
#include <QMouseEvent>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <QPushButton>
#include <QWheelEvent>
#include <QTime>
#include <QTimer>

#ifdef VDREAM_GUI_GAMEPAD
#	include <SDL3/SDL.h>
#endif
#ifdef VDREAM_GUI_CUBEB
#	include <QMutex>
#	include <cubeb/cubeb.h>

namespace
{
/* Filled by the UI thread (PumpAudio), drained by Cubeb's audio thread. */
struct CubebFeed
{
	QMutex lock;
	QByteArray bytes;
};
CubebFeed s_cubebFeed;
cubeb* s_cubebContext = nullptr;

long CubebData(cubeb_stream*, void*, const void*, void* out, long frames)
{
	QMutexLocker locker(&s_cubebFeed.lock);
	const long want = frames * 4;
	const long have = qMin<long>(want, (long)s_cubebFeed.bytes.size());

	if (have > 0)
	{
		memcpy(out, s_cubebFeed.bytes.constData(), (size_t)have);
		s_cubebFeed.bytes.remove(0, (int)have);
	}
	if (have < want)
		memset(static_cast<char*>(out) + have, 0, (size_t)(want - have));
	return (frames);
}

void CubebState(cubeb_stream*, void*, cubeb_state) {}
} // namespace
#endif

namespace
{
constexpr int kSlots	= 10;
const int kSpeedSteps[] = {25, 50, 75, 100, 125, 150, 200, 300, 400, 800};

int Clamp(int v, int lo, int hi)
{
	return (v < lo ? lo : v > hi ? hi : v);
}

QString PrettyRenderer(const QString& name)
{
	if (name == "software")
		return (QObject::tr("Software"));
	if (name == "opengl")
		return ("OpenGL");
	if (name == "opengles")
		return ("OpenGL ES");
	if (name == "vulkan")
		return ("Vulkan");
	if (name == "d3d11" || name == "direct3d11")
		return ("Direct3D 11");
	if (name == "d3d12" || name == "direct3d12")
		return ("Direct3D 12");
	if (name == "metal")
		return ("Metal");
	if (name == "null")
		return (QObject::tr("Null"));
	return (name);
}
} // namespace

EmbeddedGameWidget::EmbeddedGameWidget(QWidget* parent) : QWidget(parent)
{
	setFocusPolicy(Qt::StrongFocus);
	setAttribute(Qt::WA_OpaquePaintEvent);
	setMouseTracking(true);

	m_timer = new QTimer(this);
	m_timer->setTimerType(Qt::PreciseTimer);
	m_timer->setInterval(2);
	connect(m_timer, &QTimer::timeout, this, &EmbeddedGameWidget::OnTick);

	m_scaler = Scaler_Create();

	connect(&CoverStore::Instance(), &CoverStore::CoversChanged, this,
			[this]()
			{
				if (m_quickMenuOpen)
				{
					RefreshMenuCover();
					update();
				}
			});

	m_touch = new TouchControls(this);
	m_touch->hide();
	connect(m_touch, &TouchControls::MenuRequested, this, [this]() { SetQuickMenu(true); });
	/* the free camera with fingers: what the right mouse button and the wheel do on a computer */
	connect(m_touch, &TouchControls::CameraDrag, this,
			[this](const QPointF& d)
			{
				if (!FreeCamOn() || m_quickMenuOpen)
					return;
				if (m_console == CONSOLE_VFLASH)
					Core_FreeCamRotate(qBound(-1.0f, (float)d.x() / 6.0f, 1.0f), qBound(-1.0f, (float)-d.y() / 6.0f, 1.0f));
				else
					Core_FreeCamMove(qBound(-1.0f, (float)-d.x() / 4.0f, 1.0f), qBound(-1.0f, (float)d.y() / 4.0f, 1.0f), 0);
			});
	connect(m_touch, &TouchControls::CameraZoom, this,
			[this](qreal delta)
			{
				if (FreeCamOn() && !m_quickMenuOpen && m_console == CONSOLE_VFLASH)
					Core_FreeCamMove(0, 0, qBound(-3.0f, (float)delta / 12.0f, 3.0f));
			});
	connect(m_touch, &TouchControls::EditFinished, this,
			[this]()
			{
				m_editingTouch = false;
				Core_SetPause(false);
				update();
			});
}

EmbeddedGameWidget::~EmbeddedGameWidget()
{
	StopGame();
	Scaler_Destroy(m_scaler);
}

/* Runs inside the auto-open each time it (re)starts a console, so every console
 * gets its own Graphics / Audio / Emulation settings. */
void EmbeddedGameWidget::PreOpenThunk(Console console, void* user)
{
	EmbeddedGameWidget* self = static_cast<EmbeddedGameWidget*>(user);

	self->LoadConsoleSettings(console, true);
	const QByteArray card = CoreSettings::GetString("Paths", "Card", QString()).toUtf8();

	if (console == CONSOLE_VFLASH)
		Core_SetMemoryCard(card.constData());
}

void EmbeddedGameWidget::LoadConsoleSettings(Console console, bool atStart)
{
	const bool changed			 = console != m_console;
	const ConsoleSettings before = m_cfg;

	m_console = console;
	ConsoleSettings_Load(console, &m_cfg);
	/* renderer + adapter, internal resolution, texture filter, null video, audio backend, CPU / DSP
	 * mode, disc options, volume, mute, resampler, frame skip and the thread pool: all while running */
	ConsoleSettings_ApplyToCore(console, &m_cfg);
	Core_SetAutoSkipIntro(m_cfg.skipIntro);

	m_speed			   = m_cfg.speed;
	m_fastSpeed		   = m_cfg.fastForwardSpeed;
	m_slowSpeed		   = m_cfg.slowSpeed;
	m_pauseOnFocusLoss = m_cfg.pauseOnFocusLoss;
	m_filter		   = m_cfg.filter;
	m_resolution	   = (int)Core_GetInternalResolution();
	m_stretchVideo	   = m_cfg.stretchVideo;
	m_integerScale	   = m_cfg.integerScale;
	m_aspect		   = m_cfg.aspect;
	m_aspectPortrait   = m_cfg.aspectPortrait;
	m_showFps		   = m_cfg.showFps;
	m_needsScale	   = true;
	if (m_cfg.nullVideo)
	{
		m_native = QImage();
		m_shown	 = QImage();
	}

	const QString device = QString::fromUtf8(m_cfg.device);
	const bool audioMoved = m_audioDeviceName != device || m_audioBackend != m_cfg.audioBackend;

	m_audioDeviceName = device;
	m_audioBackend	  = m_cfg.audioBackend;
	if (audioMoved && (m_audioSink || m_sdlStream || m_timer->isActive()))
		OpenAudioSink();
	if (!atStart || changed)
	{
		m_input.Load(console);
		if (atStart && m_inStartup)
		{
			/* the fallback moved a running game to another console */
			Debugger_Detach();
			Debugger_Attach(console);
			/* the on-screen controls are the other console's too (V.Smile Baby has its own layout) */
			if (m_touch && TouchControls::ShouldBeShown() && !m_editingTouch)
			{
				m_touch->SetConsole(console);
				m_touch->setGeometry(rect());
			}
			emit ConsoleChanged(console);
		}
	}
	if (!atStart)
	{
		if (before.fullscreen != m_cfg.fullscreen && window())
			m_cfg.fullscreen ? window()->showFullScreen() : window()->showNormal();
		if (m_touch)
		{
			if (TouchControls::ShouldBeShown() && !m_editingTouch)
			{
				m_touch->SetConsole(console);
				m_touch->setGeometry(rect());
				m_touch->setVisible(!m_quickMenuOpen);
				m_touch->raise();
			}
			else if (!TouchControls::ShouldBeShown())
				m_touch->hide();
		}
		if (m_quickMenuOpen)
			BuildMenu();
	}
	update();
}

void EmbeddedGameWidget::ApplyRewind()
{
	const QString key = QString::fromUtf8(Console_Key(m_console));
	const int rewind =
		Clamp(CoreSettings::GetInt("Emulation", "Rewind." + key, m_console == CONSOLE_VFLASH ? 0 : 20), 0, 120);

	Core_RewindDisable();
	if (rewind > 0 && !m_bootBios)
		Core_RewindEnable((uint32_t)rewind, m_console == CONSOLE_VFLASH ? 6 : 1);
}

/* Common end of StartGame / StartBootBios. */
CoreStatus EmbeddedGameWidget::Finish(CoreStatus status, Console console)
{
	if (status != CORE_OK)
	{
		Core_Shutdown();
		m_console = CONSOLE_NONE;
		return (status);
	}
	m_console	 = console;
	m_faultShown = false;
	m_inStartup	 = true;
	ApplyRewind();

	const QString base = AppPaths::DataDir();
	m_statesDir		   = CoreSettings::GetString("Paths", "States", base + "/states");
	m_shotsDir		   = CoreSettings::GetString("Paths", "Screenshots", base + "/screenshots");

	m_input.Load(console);
	m_framePeriodNs = 1e9 / Core_GetFrameRate();
	OpenAudioSink();
	m_pendingAudio.clear();

	m_quickMenuOpen = false;
	m_editingTouch	= false;
	m_credit		= 0;
	m_fastToggle	= false;
	m_sessionNs		= 0;
	m_flushedSecs	= 0;
	if (TouchControls::ShouldBeShown())
	{
		m_touch->SetConsole(console);
		m_touch->setGeometry(rect());
		m_touch->show();
		m_touch->raise();
	}
	else
		m_touch->hide();
	m_clock.start();
	m_lastNs = 0;
	m_fpsClock.start();
	m_fps		= 0;
	m_fpsFrames = 0;
	m_statusClock.start();
	m_timer->start();
	setFocus();
	EmitStatus(true);
	return (CORE_OK);
}

static void ConfigureBios()
{
	for (int c = CONSOLE_VSMILE; c < CONSOLE_COUNT; c++)
	{
		const QString key = QString::fromUtf8(Console_Key((Console)c));
		const QByteArray p = CoreSettings::GetString("Bios", key, QString()).toUtf8();

		Core_SetBiosConfig((Console)c, p.constData(), CoreSettings::GetBool("Bios", "Use." + key, c == CONSOLE_VFLASH));
	}
}

CoreStatus EmbeddedGameWidget::StartGame(Console console, const QString& path, bool homebrew)
{
	CoreSettings::Load();
	Core_SetDataDir(AppPaths::DataDir().toUtf8().constData());
	ConfigureBios();
	m_bootBios = false;
	m_console  = CONSOLE_NONE;
	Core_SetPreOpenHook(&EmbeddedGameWidget::PreOpenThunk, this);

	Console used			  = console;
	const QByteArray pathUtf8 = path.toUtf8();
	/* The core inits the console itself, and moves to another one when the file is not
	 * for the one asked for. */
	Core_SetHomebrew(homebrew);
	BusyPump busy;
	const CoreStatus status =
		Core_OpenGameAuto(console, pathUtf8.constData(), ConsoleSettings_AutoDetect(), ConsoleSettings_AutoFallback(), &used);

	if (status == CORE_OK)
		Debugger_Attach(used);
	m_romPath = path;
	return (Finish(status, used));
}

CoreStatus EmbeddedGameWidget::StartBootBios(const QString& image)
{
	CoreSettings::Load();
	Core_SetDataDir(AppPaths::DataDir().toUtf8().constData());
	ConfigureBios();
	m_console = CONSOLE_NONE;
	BusyPump busy;
	if (!Core_Init(CONSOLE_VFLASH))
		return (CORE_ERR_NO_CONSOLE);
	LoadConsoleSettings(CONSOLE_VFLASH, false);
	const QByteArray bios = (image.isEmpty() ? CoreSettings::GetString("Bios", "VFlash", QString()) : image).toUtf8();
	const CoreStatus status = Core_BootBios(bios.isEmpty() ? nullptr : bios.constData());

	m_bootBios = status == CORE_OK;
	m_romPath  = image.isEmpty() ? tr("BIOS menu") : tr("V.Flash Test ROM");
	if (status == CORE_OK)
		Debugger_Attach(CONSOLE_VFLASH);
	return (Finish(status, CONSOLE_VFLASH));
}

/* Everything vdcore.ini says that can take effect without restarting the game. */
void EmbeddedGameWidget::ApplySettings()
{
	if (m_console == CONSOLE_NONE)
		return;
	/* the busy pump keeps the window alive during a renderer switch or a disc preload, and would
	 * also run the frame timer inside it: stop that while the core is being reconfigured */
	const bool running = m_timer->isActive();

	m_timer->stop();
	{
		BusyPump busy;

		LoadConsoleSettings(m_console, false);
	}
	ApplyRewind();
	m_credit = 0;
	m_lastNs = m_clock.nsecsElapsed();
	if (running)
		m_timer->start();
	Message(tr("Settings applied"));
}

void EmbeddedGameWidget::ReportFault(const QString& fault)
{
	const bool hasBios = Core_HasRealBios() || m_console == CONSOLE_VFLASH;
	QString text;

	m_faultShown = true;
	Core_SetPause(true);
	if (hasBios)
		text = tr("The game stopped (%1).\n\nThis might not be a valid game or BIOS, or it may be corrupt.").arg(fault);
	else
		text = tr("The game stopped (%1).\n\nIt may need the console's real BIOS, which is not set up: add it in "
				  "Settings > BIOS. It may also not be a valid game, or be corrupt.")
				   .arg(fault);
	QMessageBox box(QMessageBox::Warning, hasBios ? tr("Invalid game or BIOS") : tr("BIOS missing"), text,
					QMessageBox::Ok, window());
	QPushButton* open = box.addButton(tr("Open BIOS settings"), QMessageBox::ActionRole);

	Dialogs::Exec(&box);
	if (box.clickedButton() == open)
		emit SettingsRequested();
}

void EmbeddedGameWidget::StopGame()
{
	if (m_console == CONSOLE_NONE)
		return;
	m_timer->stop();
	FlushPlaytime();
	m_inStartup = false;
	Core_SetPreOpenHook(nullptr, nullptr);
	m_touch->hide();
	CloseAudio();
	Debugger_Detach();
	Threads_Shutdown();
	Core_Shutdown();
	m_console  = CONSOLE_NONE;
	m_bootBios = false;
}

/* ------------------------------------------------------------------ audio */

/* Stops whatever is playing (the SDL stream or the Qt sink). */
void EmbeddedGameWidget::CloseAudio()
{
#ifdef VDREAM_GUI_GAMEPAD
	if (m_sdlStream)
	{
		SDL_DestroyAudioStream(m_sdlStream);
		m_sdlStream = nullptr;
	}
#endif
#ifdef VDREAM_GUI_CUBEB
	if (m_cubebStream)
	{
		cubeb_stream_stop(m_cubebStream);
		cubeb_stream_destroy(m_cubebStream);
		m_cubebStream = nullptr;
		QMutexLocker locker(&s_cubebFeed.lock);
		s_cubebFeed.bytes.clear();
	}
#endif
	if (m_audioSink)
	{
		m_audioSink->stop();
		delete m_audioSink;
		m_audioSink = nullptr;
	}
	m_audioDevice = nullptr;
	m_pendingAudio.clear();
}

#ifdef VDREAM_GUI_GAMEPAD
/* The playback device whose name matches the saved one (the Qt description may carry more or less text). */
static SDL_AudioDeviceID FindSdlDevice(const QString& name)
{
	SDL_AudioDeviceID found = 0;
	int count				= 0;
	SDL_AudioDeviceID* ids;

	if (name.isEmpty())
		return (0);
	ids = SDL_GetAudioPlaybackDevices(&count);
	for (int i = 0; ids && i < count && !found; i++)
	{
		const char* n = SDL_GetAudioDeviceName(ids[i]);

		if (n && QString::fromUtf8(n) == name)
			found = ids[i];
	}
	for (int i = 0; ids && i < count && !found; i++)
	{
		const QString n = QString::fromUtf8(SDL_GetAudioDeviceName(ids[i]));

		if (!n.isEmpty() && (n.contains(name, Qt::CaseInsensitive) || name.contains(n, Qt::CaseInsensitive)))
			found = ids[i];
	}
	SDL_free(ids);
	return (found);
}
#endif

/* The "SDL" audio backend: the same output the standalone launcher uses. False when this build has no SDL. */
bool EmbeddedGameWidget::OpenSdlAudio()
{
#ifdef VDREAM_GUI_GAMEPAD
	if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO))
		return (false);

	SDL_AudioSpec spec	  = {SDL_AUDIO_S16, 2, (int)Core_GetSampleRate()};
	SDL_AudioDeviceID dev = FindSdlDevice(m_audioDeviceName);

	m_sdlStream = SDL_OpenAudioDeviceStream(dev ? dev : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
	if (!m_sdlStream && dev) /* the named device refused: do not stay silent */
		m_sdlStream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
	if (!m_sdlStream)
		return (false);
	SDL_ResumeAudioStreamDevice(m_sdlStream);
	return (true);
#else
	return (false);
#endif
}

/* The "Cubeb" audio backend (the system's default output). False when this build has no Cubeb. */
bool EmbeddedGameWidget::OpenCubebAudio()
{
#ifdef VDREAM_GUI_CUBEB
	if (!s_cubebContext && cubeb_init(&s_cubebContext, "V.Dream", nullptr) != CUBEB_OK)
		return (false);

	cubeb_stream_params params = {};
	uint32_t latency		   = 0;

	params.format	= CUBEB_SAMPLE_S16NE;
	params.rate		= Core_GetSampleRate();
	params.channels = 2;
	params.layout	= CUBEB_LAYOUT_STEREO;
	params.prefs	= CUBEB_STREAM_PREF_NONE;
	if (cubeb_get_min_latency(s_cubebContext, &params, &latency) != CUBEB_OK)
		latency = 0;
	latency = qMax<uint32_t>(latency, params.rate / 20); /* at least 50 ms */
	if (cubeb_stream_init(s_cubebContext, &m_cubebStream, "V.Dream", nullptr, nullptr, nullptr, &params, latency,
						  &CubebData, &CubebState, nullptr) != CUBEB_OK)
	{
		m_cubebStream = nullptr;
		return (false);
	}
	cubeb_stream_start(m_cubebStream);
	return (true);
#else
	return (false);
#endif
}

/* (Re)opens the sound output for the chosen backend: Null plays nothing, SDL uses SDL's output (or the
 * system one through Qt when this build has no SDL), on the chosen device or the system's current
 * default when none is chosen or the chosen one is not connected. */
void EmbeddedGameWidget::OpenAudioSink()
{
	QAudioFormat format;
	QAudioDevice device = QMediaDevices::defaultAudioOutput();

	if (!m_mediaDevices)
	{
		m_mediaDevices = new QMediaDevices(this);
		/* An output was plugged in or removed: follow it. */
		connect(m_mediaDevices, &QMediaDevices::audioOutputsChanged, this,
				[this]()
				{
					if (m_console != CONSOLE_NONE)
						OpenAudioSink();
				});
	}
	CloseAudio();
	m_audioCheck.invalidate();
	if (m_audioBackend == AUDIO_NULL)
		return; /* the mixer is still drained in PumpAudio so it never backs up */
	/* a backend this build lacks (or that fails to start) falls back to the software output */
	if (m_audioBackend == AUDIO_SDL && OpenSdlAudio())
		return;
	if (m_audioBackend == AUDIO_CUBEB && OpenCubebAudio())
		return;
	if (!m_audioDeviceName.isEmpty())
	{
		for (const QAudioDevice& d : QMediaDevices::audioOutputs())
			if (d.description() == m_audioDeviceName)
				device = d;
	}
	format.setSampleRate((int)Core_GetSampleRate());
	format.setChannelCount(2);
	format.setSampleFormat(QAudioFormat::Int16);
	m_audioInUseId = QString::fromUtf8(device.id());
	m_audioSink	   = new QAudioSink(device, format, this);
	m_audioSink->setBufferSize((int)Core_GetSampleRate() * 4 / 8); /* ~125 ms */
	m_audioDevice = m_audioSink->start();
	m_audioCheck.start();
}

/* Sound that stopped by itself (the device went away) or an automatic output whose
 * system default changed: open it again. Checked twice a second. */
void EmbeddedGameWidget::CheckAudio()
{
	if (m_audioBackend == AUDIO_NULL || m_sdlStream || m_cubebStream || !m_audioCheck.isValid() || m_audioCheck.elapsed() < 500)
		return;
	m_audioCheck.restart();
	bool reopen = !m_audioSink || !m_audioDevice;

	if (m_audioSink)
	{
		const QAudio::Error err = m_audioSink->error();

		reopen = reopen || err == QAudio::IOError || err == QAudio::FatalError ||
				 (err == QAudio::UnderrunError && m_audioSink->state() == QAudio::StoppedState);
	}
	if (m_audioDeviceName.isEmpty() && QString::fromUtf8(QMediaDevices::defaultAudioOutput().id()) != m_audioInUseId)
		reopen = true;
	if (reopen)
		OpenAudioSink();
}

void EmbeddedGameWidget::PumpAudio(bool play)
{
	int16_t buffer[1024 * 2];
	uint32_t frames;
	const bool silent = m_audioBackend == AUDIO_NULL;

	do
	{
		frames = Core_GetAudio(buffer, 1024);
		if (play && !silent && frames > 0)
			m_pendingAudio.append(reinterpret_cast<const char*>(buffer), (int)(frames * 4));
	} while (frames == 1024);

	if (!play || silent)
		m_pendingAudio.clear();
#ifdef VDREAM_GUI_CUBEB
	if (m_cubebStream)
	{
		if (!m_pendingAudio.isEmpty())
		{
			QMutexLocker locker(&s_cubebFeed.lock);

			s_cubebFeed.bytes.append(m_pendingAudio);
			m_pendingAudio.clear();
			/* keep the newest quarter second if the host runs ahead */
			const int limit = (int)Core_GetSampleRate();

			if (s_cubebFeed.bytes.size() > limit)
				s_cubebFeed.bytes.remove(0, s_cubebFeed.bytes.size() - limit);
		}
		return;
	}
#endif
#ifdef VDREAM_GUI_GAMEPAD
	if (m_sdlStream)
	{
		if (!m_pendingAudio.isEmpty())
		{
			/* A host that runs a hair faster than real time would otherwise grow the delay without bound. */
			if (SDL_GetAudioStreamQueued(m_sdlStream) > (int)Core_GetSampleRate())
				SDL_ClearAudioStream(m_sdlStream);
			SDL_PutAudioStreamData(m_sdlStream, m_pendingAudio.constData(), m_pendingAudio.size());
			m_pendingAudio.clear();
		}
		return;
	}
#endif
	if (silent)
		return;
	if (!m_audioDevice)
	{
		CheckAudio();
		return;
	}
	CheckAudio();
	if (!m_audioDevice)
		return;
	/* Write only what the device can take; the rest waits for the next tick
	 * instead of being thrown away (which is what made music stutter). */
	const qint64 room = m_audioSink->bytesFree();

	if (room > 0 && !m_pendingAudio.isEmpty())
	{
		const qint64 written =
			m_audioDevice->write(m_pendingAudio.constData(), qMin<qint64>(room, m_pendingAudio.size()));

		if (written > 0)
			m_pendingAudio.remove(0, (int)written);
	}
	/* More than a quarter second waiting means the host cannot keep up: keep the newest. */
	const int limit = (int)Core_GetSampleRate() * 4 / 4;

	if (m_pendingAudio.size() > limit)
		m_pendingAudio.remove(0, m_pendingAudio.size() - limit);
}

/* ------------------------------------------------------------- frame loop */

void EmbeddedGameWidget::RunFrames(uint32_t frames)
{
	for (uint32_t i = 0; i < frames; i++)
	{
		QElapsedTimer cost;

		cost.start();
		Core_RunFrame();
		Core_RewindCapture();
		m_coreMs += ((double)cost.nsecsElapsed() / 1e6 - m_coreMs) * 0.05;
		if (m_fpsClock.elapsed() >= 500)
		{
			m_fps		= m_fpsFrames * 1000.0 / (double)m_fpsClock.restart();
			m_fpsFrames = 0;
		}
		m_fpsFrames++;
	}
}

void EmbeddedGameWidget::OnTick()
{
	GamepadPoller::Instance().Update();

	quint64 held = 0, pressed = 0;

	m_input.PollHotkeys(&held, &pressed);
	for (int k = 0; k < HK_COUNT; k++)
	{
		if (pressed & (1ull << k))
			HandleHotkey((Hotkey)k);
	}
	if (m_inStartup)
	{
		/* A game that halts at once may be for another console: the core retries it there. */
		CoreStatus st = CORE_OK;
		Console now	  = m_console;

		if (Core_FallbackIfStuck(&st, &now))
		{
			if (st != CORE_OK)
			{
				Core_SetPause(true);
				m_inStartup = false;
				const bool noBios = st == CORE_ERR_NO_BIOS;
				QTimer::singleShot(0, this,
								   [this, st, noBios]()
								   {
									   QMessageBox box(noBios ? QMessageBox::Critical : QMessageBox::Warning,
													   noBios ? tr("BIOS missing") : tr("Cannot open the game"),
													   QString::fromUtf8(Core_StatusText(st)), QMessageBox::Ok, window());
									   QPushButton* open = noBios ? box.addButton(tr("Open BIOS settings"), QMessageBox::ActionRole) : nullptr;

									   Dialogs::Exec(&box);
									   if (open && box.clickedButton() == open)
										   emit SettingsRequested();
								   });
			}
			else
			{
				Message(tr("Switching to %1").arg(Console_Name(now)));
				m_console = now;
			}
		}
		else if (!Core_InStartupWindow())
			m_inStartup = false;
	}
	if (FreeCamOn() && !m_quickMenuOpen && !Core_GetPaused())
		FreeCamPoll(held);

	if (!m_faultShown && !Core_InStartupWindow())
	{
		if (const char* fault = Core_GetFault())
		{
			const QString text = QString::fromUtf8(fault);

			m_faultShown = true; /* the popup runs its own event loop: do not re-enter */
			QTimer::singleShot(0, this, [this, text]() { ReportFault(text); });
		}
	}

	const qint64 now   = m_clock.nsecsElapsed();
	const qint64 delta = qMin<qint64>(now - m_lastNs, 100000000);

	m_lastNs = now;
	if (m_quickMenuOpen || Core_GetPaused())
	{
		/* Nothing moves: the menu repaints itself on hover and key presses, so a slow repaint (clock,
		 * messages) is all that is left to do. */
		const bool message = QDateTime::currentMSecsSinceEpoch() < m_messageUntilMs;

		if (!m_idlePaint.isValid() || m_idlePaint.elapsed() >= (message ? 50 : 1000))
		{
			m_idlePaint.restart();
			if (m_quickMenuOpen || message || m_messageShown)
				update();
		}
		EmitStatus(false);
		return;
	}
	m_sessionNs += delta;
	if (m_sessionNs / 1000000000 - m_flushedSecs >= 60)
		FlushPlaytime();

	int percent = m_speed;

	if (m_fastToggle || (held & (1ull << HK_FAST_FORWARD)))
		percent = m_fastSpeed;
	else if (held & (1ull << HK_SLOW_MOTION))
		percent = m_slowSpeed;

	/* Controls */
	uint32_t mask = m_input.ButtonMask(0);
	if (m_touch->isVisible())
		mask |= m_touch->ButtonMask();
	Core_SetInputPort(0, mask);
	if (m_console != CONSOLE_VFLASH)
	{
		const bool second = GamepadPoller::Instance().Count() >= 2;

		Core_SetPortConnected(1, second);
		if (second)
			Core_SetInputPort(1, m_input.ButtonMask(1));
	}

	const bool rewinding = (held & (1ull << HK_REWIND)) && Core_RewindDepth() > 0;
	bool produced		 = false;

	if (rewinding)
	{
		if (Core_RewindStep())
			Core_RunFrame();
		PumpAudio(false);
		m_credit = 0;
		produced = true;
	}
	else
	{
		/* Emulated time owed, in nanoseconds; unlimited speed runs for a slice. */
		m_credit += (double)delta * (percent > 0 ? percent / 100.0 : 1.0);
		if (percent == 0)
		{
			Core_SetFrameSkip(7);
			RunFrames(2);
			m_credit = 0;
			produced = true;
		}
		else
		{
			Core_SetFrameSkip(percent > 200 ? 7 : m_cfg.frameSkip);
			uint32_t frames = (uint32_t)(m_credit / m_framePeriodNs);

			if (frames > 8)
			{
				frames	 = 8;
				m_credit = 0;
			}
			m_credit -= (double)frames * m_framePeriodNs;
			RunFrames(frames);
			produced = frames > 0;
		}
		/* Sound only makes sense at native speed. */
		PumpAudio(percent == 100);
	}

	/* This tick fires every 2 ms but a frame is due every 16: copying, scaling and repainting only when
	 * the core produced one is what keeps big internal resolutions from eating the CPU. */
	const bool message = QDateTime::currentMSecsSinceEpoch() < m_messageUntilMs;

	if (produced)
		GrabFrame();
	if (produced || message || m_messageShown)
		update();
	EmitStatus(false);
}

/* The machine's frame into m_native; the scaler runs on the next paint. */
bool EmbeddedGameWidget::GrabFrame()
{
	if (Core_GetNullVideo())
	{
		m_native = QImage(); /* Null video: nothing is copied, scaled or drawn */
		return (false);
	}
	const Frame frame = Core_GetFrame();

	if (!frame.pixels || frame.width == 0 || frame.height == 0)
		return (false);
	if (m_native.width() != (int)frame.width || m_native.height() != (int)frame.height)
		m_native = QImage((int)frame.width, (int)frame.height, QImage::Format_RGBA8888);
	memcpy(m_native.bits(), frame.pixels, (size_t)frame.width * frame.height * sizeof(uint32_t));
	m_needsScale = true;
	return (true);
}

/* Play time goes to playtime.ini in whole seconds, now and then and when the game stops. */
void EmbeddedGameWidget::FlushPlaytime()
{
	const qint64 secs = m_sessionNs / 1000000000 - m_flushedSecs;

	if (secs < 1 || m_bootBios || m_romPath.isEmpty())
		return;
	GameStats::AddSession(m_romPath, secs);
	m_flushedSecs += secs;
}

/* The main window's status bar: graphics API, picture size with its multiplier, and the speed of play. */
void EmbeddedGameWidget::EmitStatus(bool force)
{
	if (!force && m_statusClock.isValid() && m_statusClock.elapsed() < 500)
		return;
	m_statusClock.restart();

	QString api;

	if (Core_GetNullVideo())
		api = tr("Null");
	else if (m_console == CONSOLE_VFLASH)
		api = PrettyRenderer(QString::fromUtf8(Rasterizer_Name(Core_GetRasterizer())));
	else
		api = tr("Software");

	const QSize size = m_native.size();
	const QString resolution =
		size.isEmpty() ? QString() : QString("%1x%2 (x%3)").arg(size.width()).arg(size.height()).arg(m_resolution);
	const bool paused = m_quickMenuOpen || Core_GetPaused();
	QString detail;

	if (m_showFps)
		detail = QString("core %1 ms   paint %2 ms").arg(m_coreMs, 0, 'f', 1).arg(m_paintMs, 0, 'f', 1);
	if (m_showFps && Core_GetGpuName()[0])
		detail += QString("   GPU: ") + QString::fromUtf8(Core_GetGpuName());
	emit StatusChanged(api, resolution, paused ? 0.0 : m_fps, detail, paused);
}

/* ---------------------------------------------------------------- hotkeys */

QString EmbeddedGameWidget::StatePath(int slot) const
{
	const QString folder = m_statesDir + "/" + QString::fromUtf8(Console_Key(m_console));

	QDir().mkpath(folder);
	return (folder + "/" + QFileInfo(m_romPath).completeBaseName() + "." + QString::number(slot) + ".vdstate");
}

void EmbeddedGameWidget::Message(const QString& text)
{
	m_message		 = text;
	m_messageUntilMs = QDateTime::currentMSecsSinceEpoch() + 2200;
}

void EmbeddedGameWidget::SaveSlot()
{
	const StateResult r = Core_SaveState(StatePath(m_slot).toUtf8().constData());

	Message(r == STATE_OK ? tr("State saved to slot %1").arg(m_slot) : tr("Save failed: %1").arg(State_ResultText(r)));
}

void EmbeddedGameWidget::LoadSlot()
{
	const StateResult r = Core_LoadState(StatePath(m_slot).toUtf8().constData());

	if (r == STATE_OK)
		Message(tr("State loaded from slot %1").arg(m_slot));
	else if (r == STATE_ERR_IO)
		Message(tr("Slot %1 is empty").arg(m_slot));
	else
		Message(tr("Cannot load slot %1: %2").arg(m_slot).arg(State_ResultText(r)));
}

void EmbeddedGameWidget::Screenshot()
{
	const QString folder = m_shotsDir + "/" + QString::fromUtf8(Console_Key(m_console));
	const QString file	 = folder + "/" + QFileInfo(m_romPath).completeBaseName() +
						 QDateTime::currentDateTime().toString("_yyyyMMdd_HHmmss") + ".png";

	QDir().mkpath(folder);
	/* Saved at the output resolution, like the launcher does. */
	Message(!m_shown.isNull() && m_shown.save(file) ? tr("Screenshot: %1").arg(QFileInfo(file).fileName())
													: tr("Screenshot failed"));
}

void EmbeddedGameWidget::ChangeResolution(int delta)
{
	if (Core_GetMaxInternalResolution() < 2)
		return;
	m_resolution = Clamp(m_resolution + delta, 1, (int)Core_GetMaxInternalResolution());
	Core_SetInternalResolution((uint32_t)m_resolution);
	m_needsScale = true;
	Message(tr("Resolution: %1").arg(m_resolution == 1 ? tr("Native x1") : QString("x%1").arg(m_resolution)));
}

void EmbeddedGameWidget::SetQuickMenu(bool open)
{
	if (open == m_quickMenuOpen)
		return;
	m_quickMenuOpen = open;
	Core_SetPause(open);
	if (open)
	{
		FlushPlaytime();
		m_menuFocus	 = 0;
		m_menuScroll = 0;
		BuildMenu();
		LayoutMenu();
		RefreshMenuCover();
	}
	else
	{
		m_menuCover = QPixmap();
		unsetCursor();
		m_lastNs = m_clock.nsecsElapsed();
	}
	m_input.ReleaseAll();
	EmitStatus(true);
	/* The on-screen pad would swallow the menu's taps. */
	if (m_touch && TouchControls::ShouldBeShown())
		m_touch->setVisible(!open && !m_editingTouch ? true : m_editingTouch);
	update();
}

void EmbeddedGameWidget::StartTouchEditing()
{
	m_quickMenuOpen = false;
	m_editingTouch	= true;
	m_touch->setGeometry(rect());
	m_touch->show();
	m_touch->raise();
	m_touch->SetEditMode(true);
	update();
}

void EmbeddedGameWidget::HandleHotkey(Hotkey key)
{
	auto stepSpeed = [this](int direction)
	{
		int index	= 0;
		const int n = (int)(sizeof(kSpeedSteps) / sizeof(kSpeedSteps[0]));

		for (int i = 0; i < n; i++)
			index = kSpeedSteps[i] <= m_speed ? i : index;
		m_speed = kSpeedSteps[Clamp(index + direction, 0, n - 1)];
		Message(tr("Speed %1%").arg(m_speed));
	};

	switch (key)
	{
		case HK_PAUSE:
			SetQuickMenu(!m_quickMenuOpen);
			break;
		case HK_RESET:
			ResetGame();
			break;
		case HK_FRAME_ADVANCE:
			Core_Step();
			PumpAudio(false);
			if (GrabFrame())
				update();
			break;
		case HK_FULLSCREEN:
			window()->isFullScreen() ? window()->showNormal() : window()->showFullScreen();
			break;
		case HK_SAVE_STATE:
			SaveSlot();
			break;
		case HK_LOAD_STATE:
			LoadSlot();
			break;
		case HK_NEXT_SLOT:
			m_slot = (m_slot + 1) % kSlots;
			Message(tr("Slot %1").arg(m_slot));
			break;
		case HK_PREV_SLOT:
			m_slot = (m_slot + kSlots - 1) % kSlots;
			Message(tr("Slot %1").arg(m_slot));
			break;
		case HK_SCREENSHOT:
			Screenshot();
			break;
		case HK_SPEED_UP:
			stepSpeed(1);
			break;
		case HK_SPEED_DOWN:
			stepSpeed(-1);
			break;
		case HK_SPEED_RESET:
			m_speed = 100;
			Message(tr("Speed 100%"));
			break;
		case HK_MUTE:
			Core_SetMuted(!Core_GetMuted());
			Message(Core_GetMuted() ? tr("Muted") : tr("Sound on"));
			break;
		case HK_VOLUME_UP:
		case HK_VOLUME_DOWN:
		{
			const int volume = Clamp((int)(Core_GetVolume() * 100.0f + 0.5f) + (key == HK_VOLUME_UP ? 5 : -5), 0, 100);

			Core_SetVolume(volume / 100.0f);
			Message(tr("Volume %1%").arg(volume));
			break;
		}
		case HK_NEXT_FILTER:
			m_filter	 = (ScreenFilter)((m_filter + 1) % FILTER_COUNT);
			m_needsScale = true;
			Message(tr("Filter: %1").arg(ScreenFilter_Name(m_filter)));
			break;
		case HK_RESOLUTION_UP:
			ChangeResolution(1);
			break;
		case HK_RESOLUTION_DOWN:
			ChangeResolution(-1);
			break;
		case HK_SHOW_FPS:
			m_showFps = !m_showFps;
			EmitStatus(true);
			break;
		case HK_FREECAM_TOGGLE:
			SetFreeCam(!FreeCamOn());
			break;
		case HK_FREECAM_RESET:
			Core_FreeCamReset();
			Message(tr("Free camera reset"));
			break;
		case HK_QUIT:
			emit StopRequested();
			break;
		default:
			break; /* held actions are read in OnTick; window scale hotkeys are launcher-only */
	}
}

bool EmbeddedGameWidget::IsPaused() const
{
	return m_console != CONSOLE_NONE && (m_quickMenuOpen || Core_GetPaused());
}

void EmbeddedGameWidget::SetPaused(bool paused)
{
	if (m_console == CONSOLE_NONE || paused == IsPaused())
		return;
	if (!paused && m_quickMenuOpen)
	{
		SetQuickMenu(false);
		return;
	}
	m_pausedByFocus = false;
	Core_SetPause(paused);
	if (paused)
		FlushPlaytime();
	else
		m_lastNs = m_clock.nsecsElapsed();
	m_input.ReleaseAll();
	Message(paused ? tr("Paused") : tr("Resumed"));
	EmitStatus(true);
	update();
}

void EmbeddedGameWidget::ResetGame()
{
	if (m_console == CONSOLE_NONE)
		return;
	Core_Reset();
	/* a reset leaves the machine running; with the menu open the game is still meant to be paused */
	if (m_quickMenuOpen)
		Core_SetPause(true);
	Message(tr("Reset"));
}

/* ---------------------------------------------------------------- free camera */

bool EmbeddedGameWidget::FreeCamOn() const
{
	return (m_console != CONSOLE_NONE && Core_FreeCamEnabled());
}

void EmbeddedGameWidget::SetFreeCam(bool on)
{
	if (m_console == CONSOLE_NONE)
		return;
	Core_FreeCamEnable(on);
	m_looking = false;
	if (m_touch)
		m_touch->SetFreeCam(on);
	if (on && TouchControls::ShouldBeShown())
		Message(m_console == CONSOLE_VFLASH ? tr("Free camera on: drag to look around, pinch to move forward and back")
											: tr("Free camera on: drag to move the picture"));
	else
		Message(on ? (m_console == CONSOLE_VFLASH
						  ? tr("Free camera on: move with I/J/K/L/U/O, look with the keypad or the right mouse button")
						  : tr("Free camera on: move the picture with I/J/K/L or the right mouse button"))
				   : tr("Free camera off"));
	emit FreeCamChanged(Core_FreeCamEnabled());
}

void EmbeddedGameWidget::FreeCamPoll(quint64 held)
{
#define HELD(k) (((held >> (k)) & 1ull) != 0)
	const float mx = (float)(HELD(HK_FREECAM_RIGHT) - HELD(HK_FREECAM_LEFT));
	const float my = (float)(HELD(HK_FREECAM_UP) - HELD(HK_FREECAM_DOWN));
	const float mz = (float)(HELD(HK_FREECAM_FORWARD) - HELD(HK_FREECAM_BACK));
	const float ry = (float)(HELD(HK_FREECAM_LOOK_RIGHT) - HELD(HK_FREECAM_LOOK_LEFT));
	const float rx = (float)(HELD(HK_FREECAM_LOOK_UP) - HELD(HK_FREECAM_LOOK_DOWN));
#undef HELD
	if (mx != 0 || my != 0 || mz != 0)
		Core_FreeCamMove(mx, my, mz);
	if (rx != 0 || ry != 0)
		Core_FreeCamRotate(ry, rx);
}

/* ------------------------------------------------------------------ input */

void EmbeddedGameWidget::keyPressEvent(QKeyEvent* event)
{
	event->accept(); /* an unhandled Back key would close the whole app on Android */
	if (event->key() == Qt::Key_Back && !event->isAutoRepeat() && !m_editingTouch)
	{
		/* the Back button of the phone opens the menu, and closes it again */
		SetQuickMenu(!m_quickMenuOpen);
		return;
	}
	if (m_quickMenuOpen)
	{
		/* The menu is driven from the keyboard too; those keys never reach the game. */
		switch (event->key())
		{
			case Qt::Key_Up:
				MenuMove(-1);
				update();
				return;
			case Qt::Key_Down:
				MenuMove(1);
				update();
				return;
			case Qt::Key_Left:
			case Qt::Key_Right:
			{
				const int direction = event->key() == Qt::Key_Right ? 1 : -1;

				if (m_menuFocus >= 0 && m_menuFocus < m_menu.size() && m_menu[m_menuFocus].cycles)
					MenuActivate(m_menuFocus, direction);
				update();
				return;
			}
			case Qt::Key_Return:
			case Qt::Key_Enter:
			case Qt::Key_Space:
				if (!event->isAutoRepeat())
					MenuActivate(m_menuFocus, 1);
				return;
			default:
				break;
		}
	}
	if (!event->isAutoRepeat())
		m_input.Key(event, true);
}

void EmbeddedGameWidget::keyReleaseEvent(QKeyEvent* event)
{
	if (!event->isAutoRepeat())
		m_input.Key(event, false);
}

/* A key released while another window had focus never reaches us. */
void EmbeddedGameWidget::focusOutEvent(QFocusEvent* event)
{
	m_input.ReleaseAll();
	if (m_pauseOnFocusLoss && !Core_GetPaused())
	{
		m_pausedByFocus = true;
		Core_SetPause(true);
	}
	QWidget::focusOutEvent(event);
}

void EmbeddedGameWidget::resizeEvent(QResizeEvent* event)
{
	QWidget::resizeEvent(event);
	if (m_touch)
		m_touch->setGeometry(rect());
	if (m_quickMenuOpen)
	{
		LayoutMenu();
		RefreshMenuCover();
	}
}

void EmbeddedGameWidget::mousePressEvent(QMouseEvent* event)
{
	if (m_pausedByFocus)
	{
		m_pausedByFocus = false;
		Core_SetPause(false);
	}
	if (!m_quickMenuOpen)
	{
		if (FreeCamOn() && event->button() == Qt::RightButton)
		{
			m_looking  = true;
			m_lastMouse = event->pos();
			return;
		}
		m_input.MouseButton(event->button(), true);
		return;
	}
	if (event->button() == Qt::RightButton)
	{
		/* a right click steps a value back, at once */
		MenuActivate(MenuItemAt(event->pos()), -1);
		update();
		return;
	}
	/* A touch can be the start of a scroll: the row is chosen when the finger is lifted without having moved. */
	if (m_menuGlide)
		m_menuGlide->stop();
	m_menuPress		  = event->pos();
	m_menuPressRow	  = MenuItemAt(event->pos());
	m_menuPressScroll = m_menuScroll;
	m_menuDragging	  = false;
	m_menuVelocity	  = 0.0;
	m_menuMoveClock.restart();
	if (m_menuPressRow >= 0)
		m_menuFocus = m_menuPressRow;
	update();
}

void EmbeddedGameWidget::mouseReleaseEvent(QMouseEvent* event)
{
	if (m_quickMenuOpen && event->button() == Qt::LeftButton)
	{
		if (m_menuDragging)
		{
			m_menuDragging = false;
			/* a fling goes on a little by itself */
			if (qAbs(m_menuVelocity) > 120.0 && m_menuMoveClock.elapsed() < 90)
			{
				if (!m_menuGlide)
				{
					m_menuGlide = new QTimer(this);
					m_menuGlide->setInterval(16);
					connect(m_menuGlide, &QTimer::timeout, this,
							[this]()
							{
								ScrollMenu(m_menuScroll - qRound(m_menuVelocity * 0.016));
								m_menuVelocity *= 0.93;
								if (qAbs(m_menuVelocity) < 25.0)
									m_menuGlide->stop();
								update();
							});
				}
				m_menuGlide->start();
			}
		}
		else if (m_menuPressRow >= 0 && MenuItemAt(event->pos()) == m_menuPressRow)
			MenuActivate(m_menuPressRow, 1);
		m_menuPressRow = -1;
		update();
		return;
	}
	if (m_looking && event->button() == Qt::RightButton)
	{
		m_looking = false;
		return;
	}
	m_input.MouseButton(event->button(), false);
}

/* Free camera: dragging with the right button looks around (V.Flash) or pans the picture. */
void EmbeddedGameWidget::mouseMoveEvent(QMouseEvent* event)
{
	if (m_quickMenuOpen && (event->buttons() & Qt::LeftButton))
	{
		const int moved = event->pos().y() - m_menuPress.y();

		if (!m_menuDragging && qAbs(moved) > qMax(10, height() / 60))
			m_menuDragging = true;
		if (m_menuDragging)
		{
			const qint64 ms	 = qMax<qint64>(1, m_menuMoveClock.restart());
			const int before = m_menuScroll;

			ScrollMenu(m_menuPressScroll - moved);
			m_menuVelocity = 0.6 * m_menuVelocity + 0.4 * (before - m_menuScroll) * 1000.0 / ms;
			update();
		}
		return;
	}
	if (m_quickMenuOpen)
	{
		const int hit = MenuItemAt(event->pos());

		if (hit >= 0 && hit != m_menuFocus)
		{
			m_menuFocus = hit;
			update();
		}
		setCursor(hit >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
		return;
	}
	if (m_looking && FreeCamOn())
	{
		const QPoint d = event->pos() - m_lastMouse;

		m_lastMouse = event->pos();
		if (m_console == CONSOLE_VFLASH)
			Core_FreeCamRotate(qBound(-1.0f, d.x() / 6.0f, 1.0f), qBound(-1.0f, -d.y() / 6.0f, 1.0f));
		else
			Core_FreeCamMove(qBound(-1.0f, -d.x() / 4.0f, 1.0f), qBound(-1.0f, d.y() / 4.0f, 1.0f), 0);
		return;
	}
	QWidget::mouseMoveEvent(event);
}

/* The wheel moves the free camera forward and back (V.Flash). */
void EmbeddedGameWidget::wheelEvent(QWheelEvent* event)
{
	if (m_quickMenuOpen)
	{
		ScrollMenu(m_menuScroll - event->angleDelta().y() / 2);
		event->accept();
		update();
		return;
	}
	if (FreeCamOn() && m_console == CONSOLE_VFLASH)
	{
		Core_FreeCamMove(0, 0, qBound(-3.0f, event->angleDelta().y() / 60.0f, 3.0f));
		event->accept();
		return;
	}
	QWidget::wheelEvent(event);
}

/* --------------------------------------------------------------- painting */

QRect EmbeddedGameWidget::PictureRect() const
{
	const QSize frame = m_native.size();

	const AspectMode mode = height() > width() ? m_aspectPortrait : m_aspect;

	/* stretch fills the whole window, with no borders at all */
	if (mode == ASPECT_STRETCH)
		return (rect());
	const double aspect = mode == ASPECT_4_3 ? 4.0 / 3.0 : (double)frame.width() / qMax(1, frame.height());
	double w = width(), h = w / aspect;

	if (h > height())
	{
		h = height();
		w = h * aspect;
	}
	if (m_integerScale && frame.height() > 0)
	{
		const double steps = qFloor(qMin(w / (frame.height() * aspect), h / frame.height()));

		if (steps >= 1)
		{
			w = frame.height() * aspect * steps;
			h = frame.height() * steps;
		}
	}
	return (QRect(QPoint((int)((width() - w) / 2), (int)((height() - h) / 2)), QSize((int)w, (int)h)));
}

void EmbeddedGameWidget::DrawOverlay(QPainter& painter)
{
	m_messageShown = false;
	if (QDateTime::currentMSecsSinceEpoch() >= m_messageUntilMs)
		return;
	m_messageShown = true;
	painter.setPen(Qt::white);
	const int textW = painter.fontMetrics().horizontalAdvance(m_message) + 24;
	/* over the menu the message goes above its footer, clear of the rows */
	const QRect bar = m_quickMenuOpen ? QRect((width() - textW) / 2, m_menuFooter.top() - 38, textW, 26) : QRect(0, 0, textW - 8, 24);

	painter.fillRect(bar, QColor(0, 0, 0, m_quickMenuOpen ? 190 : 140));
	painter.drawText(bar.adjusted(8, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, m_message);
}

void EmbeddedGameWidget::paintEvent(QPaintEvent*)
{
	QElapsedTimer cost;

	cost.start();
	QPainter painter(this);

	DrawGame(painter);
	if (m_quickMenuOpen)
	{
		DrawQuickMenu(painter);
		DrawOverlay(painter);
		return;
	}
	DrawOverlay(painter);
	m_paintMs += ((double)cost.nsecsElapsed() / 1e6 - m_paintMs) * 0.05;
}

/* The picture the game last produced, in the window; the menu is drawn over it. */
void EmbeddedGameWidget::DrawGame(QPainter& painter)
{
	if (Core_GetNullVideo())
	{
		painter.fillRect(rect(), Qt::black);
		painter.setPen(QColor(255, 255, 255, 70));
		painter.drawText(rect(), Qt::AlignCenter, tr("Video output: Null"));
	}
	else if (!m_native.isNull())
	{
		/* The scaler's buffer lives until its next call, which only happens here. */
		if (m_needsScale)
		{
			Frame in;
			in.pixels = reinterpret_cast<const uint32_t*>(m_native.constBits());
			in.width  = (uint32_t)m_native.width();
			in.height = (uint32_t)m_native.height();

			const Frame out = Scaler_Process(m_scaler, in, m_filter, Scaler_FilterFactor(m_filter));

			m_shown		 = QImage(reinterpret_cast<const uchar*>(out.pixels), (int)out.width, (int)out.height,
								  (int)(out.width * 4), QImage::Format_RGBA8888);
			m_needsScale = false;
		}
		const QRect picture = PictureRect();

		/* only the borders need clearing: the picture covers the rest */
		if (picture != rect())
		{
			painter.fillRect(QRect(0, 0, width(), picture.top()), Qt::black);
			painter.fillRect(QRect(0, picture.bottom() + 1, width(), height() - picture.bottom() - 1), Qt::black);
			painter.fillRect(QRect(0, picture.top(), picture.left(), picture.height()), Qt::black);
			painter.fillRect(QRect(picture.right() + 1, picture.top(), width() - picture.right() - 1, picture.height()), Qt::black);
		}
		painter.setRenderHint(QPainter::SmoothPixmapTransform, m_filter != FILTER_NEAREST && picture.size() != m_shown.size());
		painter.drawImage(picture, m_shown);
	}
	else
		painter.fillRect(rect(), Qt::black);
}

/* ------------------------------------------------------------- pause menu */

namespace
{
/* The menu follows the website's compatibility list: blue gradient buttons with a pale border and
 * a glow over translucent panels, with the paused game showing through a veil. */
constexpr int kMenuRadius = 12;

QColor Veil()
{
	return (ThemeManager::IsDark() ? QColor(6, 12, 28, 165) : QColor(226, 240, 252, 150));
}

QString DurationText(qint64 seconds)
{
	if (seconds < 60)
		return (QObject::tr("%1 seconds").arg(seconds));
	return (GameStats::FormatDuration(seconds));
}
} // namespace

void EmbeddedGameWidget::AddMenuItem(const QString& label, const QString& value, std::function<void(int)> action,
									 bool cycles)
{
	MenuItem item;

	item.label	= label;
	item.value	= value;
	item.action = std::move(action);
	item.cycles = cycles;
	m_menu.append(item);
}

void EmbeddedGameWidget::BuildMenu()
{
	m_menu.clear();
	BuildMainPage();
	m_menuFocus = Clamp(m_menuFocus, 0, (int)m_menu.size() - 1);
}

void EmbeddedGameWidget::BuildMainPage()
{
	auto onOff = [this](bool on) { return (on ? tr("On") : tr("Off")); };

	AddMenuItem(tr("Resume Game"), QString(), [this](int) { SetQuickMenu(false); });
	AddMenuItem(tr("Toggle Fast Forward"), onOff(m_fastToggle),
				[this](int)
				{
					m_fastToggle = !m_fastToggle;
					Message(m_fastToggle ? tr("Fast forward on") : tr("Fast forward off"));
					SetQuickMenu(false);
				});
	AddMenuItem(tr("State Slot"), QString::number(m_slot),
				[this](int direction)
				{
					m_slot = (m_slot + direction + kSlots) % kSlots;
					BuildMenu();
				},
				true);
	AddMenuItem(tr("Load Quick Save"), QString(),
				[this](int)
				{
					LoadSlot();
					SetQuickMenu(false);
				});
	AddMenuItem(tr("Create Quick Save"), QString(),
				[this](int)
				{
					SaveSlot();
					SetQuickMenu(false);
				});
	AddMenuItem(tr("Reset Game"), QString(),
				[this](int)
				{
					Core_Reset();
					SetQuickMenu(false);
				});
	AddMenuItem(tr("Take Screenshot"), QString(), [this](int) { Screenshot(); });
	AddMenuItem(tr("Volume"), QString("%1%").arg((int)(Core_GetVolume() * 100.0f + 0.5f)),
				[this](int direction)
				{
					const int volume = Clamp((int)(Core_GetVolume() * 100.0f + 0.5f) + direction * 10, 0, 100);

					Core_SetVolume(volume / 100.0f);
					BuildMenu();
				},
				true);
	AddMenuItem(tr("Full Screen"), onOff(window() && window()->isFullScreen()),
				[this](int)
				{
					HandleHotkey(HK_FULLSCREEN);
					/* the window changes size a moment later */
					QTimer::singleShot(150, this,
									   [this]()
									   {
										   if (m_quickMenuOpen)
										   {
											   BuildMenu();
											   update();
										   }
									   });
				},
				true);
	if (TouchControls::ShouldBeShown())
		AddMenuItem(tr("Edit Touch Controls"), QString(), [this](int) { StartTouchEditing(); });
	if (!m_bootBios)
		AddMenuItem(tr("Game Properties"), QString(),
					[this](int) { emit GamePropertiesRequested(m_console, m_romPath); });
	AddMenuItem(tr("Free Camera"), onOff(FreeCamOn()),
				[this](int)
				{
					SetFreeCam(!FreeCamOn());
					BuildMenu();
				},
				true);
	if (FreeCamOn())
		AddMenuItem(tr("Reset Camera"), QString(), [this](int) { Core_FreeCamReset(); });
	AddMenuItem(tr("Settings"), QString(), [this](int) { emit SettingsRequested(); });
	AddMenuItem(tr("Debugger"), QString(), [this](int) { emit DebuggerRequested(); });
	AddMenuItem(tr("Close Game"), QString(),
				[this](int)
				{
					SetQuickMenu(false);
					emit StopRequested();
				});
}

int EmbeddedGameWidget::MenuItemAt(const QPoint& pos) const
{
	if (!m_menuList.contains(pos))
		return (-1);
	for (int i = 0; i < m_menu.size(); i++)
	{
		if (m_menu[i].rect.contains(pos))
			return (i);
	}
	return (-1);
}

void EmbeddedGameWidget::MenuMove(int delta)
{
	const int n = (int)m_menu.size();

	if (n > 0)
		m_menuFocus = ((m_menuFocus + delta) % n + n) % n;
	ShowFocusedRow();
}

void EmbeddedGameWidget::MenuActivate(int index, int direction)
{
	if (index < 0 || index >= m_menu.size())
		return;
	m_menuFocus = index;
	if (direction < 0 && !m_menu[index].cycles)
		return;
	/* the action usually rebuilds the list it lives in: run a copy */
	const std::function<void(int)> action = m_menu[index].action;

	action(direction);
	update();
}

/* Header card on top, hint bar at the bottom, one column of full-width rows between them. */
void EmbeddedGameWidget::LayoutMenu()
{
	const int w		  = width();
	const int h		  = height();
	const int margin  = qBound(12, w / 60, 36);
	const int headerH = qBound(64, h / 9, 120);
	const int footerH = TouchControls::ShouldBeShown() ? 0 : qBound(34, h / 22, 54);
	const int n		  = (int)m_menu.size();

	m_menuHeader = QRect(margin, margin, w - 2 * margin, headerH);
	m_menuFooter = QRect(0, h - footerH, w, footerH);

	const int top	= m_menuHeader.bottom() + 1 + margin / 2;
	const int avail = qMax(0, m_menuFooter.top() - margin / 2 - top);
	/* rows a finger can hit; when they do not all fit the list scrolls */
	const int rowH = TouchControls::ShouldBeShown() ? qBound(54, h / 8, 84) : qBound(40, avail / qMax(1, n), 68);

	m_menuList	 = QRect(margin, top, w - 2 * margin, avail);
	m_menuScroll = qBound(0, m_menuScroll, qMax(0, rowH * n - avail));
	for (int i = 0; i < n; i++)
		m_menu[i].rect = QRect(margin, top - m_menuScroll + i * rowH, w - 2 * margin, rowH);
}

/* Moves the list to `offset` pixels from its top, within its ends. */
void EmbeddedGameWidget::ScrollMenu(int offset)
{
	if (m_menu.isEmpty())
		return;

	const int rowH	= m_menu.first().rect.height();
	const int total = rowH * (int)m_menu.size();
	const int top	= m_menuList.top();
	const int last	= qMax(0, total - m_menuList.height());

	m_menuScroll = qBound(0, offset, last);
	for (int i = 0; i < m_menu.size(); i++)
		m_menu[i].rect.moveTop(top - m_menuScroll + i * rowH);
	if (m_menuGlide && (m_menuScroll == 0 || m_menuScroll == last))
		m_menuGlide->stop();
}

/* The list moves only as far as needed to show the row the keys or the pad are on. */
void EmbeddedGameWidget::ShowFocusedRow()
{
	if (m_menuFocus < 0 || m_menuFocus >= m_menu.size())
		return;

	const QRect row = m_menu[m_menuFocus].rect;

	if (row.top() < m_menuList.top())
		ScrollMenu(m_menuScroll - (m_menuList.top() - row.top()));
	else if (row.bottom() > m_menuList.bottom())
		ScrollMenu(m_menuScroll + (row.bottom() - m_menuList.bottom()));
}

/* The game's cover next to its name, or the console's own picture when it has none. */
void EmbeddedGameWidget::RefreshMenuCover()
{
	const int side	= qMax(16, m_menuHeader.height() * 8 / 10);
	const qreal dpr = devicePixelRatioF();
	QImage image;

	m_menuCoverIsIcon = false;
	if (!m_bootBios && !m_romPath.isEmpty())
	{
		GameEntry game;

		game.filePath = m_romPath;
		game.fileName = QFileInfo(m_romPath).fileName();
		game.title	  = QFileInfo(m_romPath).completeBaseName();
		game.console  = m_console;
		image		  = CoverStore::Instance().Cover(game, CoverStore::Square);
		if (image.isNull())
			image = CoverStore::Instance().Cover(game, CoverStore::Vertical);
	}
	if (image.isNull())
	{
		const char* file = m_console == CONSOLE_VFLASH		 ? "vflash.png"
						   : m_console == CONSOLE_VSMILEBABY ? "vsmilebaby.png"
															 : "vsmile.png";

		image			  = QImage(AppPaths::AssetDir() + "/img/" + file);
		m_menuCoverIsIcon = true;
	}
	if (image.isNull())
	{
		m_menuCover = QPixmap();
		return;
	}
	m_menuCover = QPixmap::fromImage(image.scaled(QSize(qRound(side * dpr), qRound(side * dpr)), Qt::KeepAspectRatio,
												  Qt::SmoothTransformation));
	m_menuCover.setDevicePixelRatio(dpr);
}

void EmbeddedGameWidget::DrawQuickMenu(QPainter& painter)
{
	if (m_menu.isEmpty())
		BuildMenu();
	LayoutMenu();
	if (m_menuCover.isNull())
		RefreshMenuCover();

	const QColor text  = BlueStyle::PanelText();
	const QColor muted = BlueStyle::PanelMuted();

	painter.setRenderHint(QPainter::Antialiasing);
	painter.setRenderHint(QPainter::TextAntialiasing);
	painter.fillRect(rect(), Veil());

	/* ---- header card: cover, title and file on the left, clock and play time on the right */
	const QRect hd	  = m_menuHeader;
	const int headerH = hd.height();
	const int pad	  = qMax(8, headerH / 8);
	const int side	  = headerH - pad * 2;
	const QRect box(hd.left() + pad, hd.top() + pad, side, side);

	BlueStyle::PaintPanel(&painter, hd, kMenuRadius);

	if (!m_menuCover.isNull())
	{
		const QSize ps = m_menuCover.size() / m_menuCover.devicePixelRatio();
		QPainterPath clip;

		clip.addRoundedRect(box, m_menuCoverIsIcon ? 4 : 10, m_menuCoverIsIcon ? 4 : 10);
		painter.save();
		painter.setClipPath(clip);
		painter.drawPixmap(box.left() + (box.width() - ps.width()) / 2, box.top() + (box.height() - ps.height()) / 2,
						   m_menuCover);
		painter.restore();
	}

	QFont titleFont = painter.font();
	QFont subFont	= painter.font();

	titleFont.setBold(true);
	titleFont.setPixelSize(qBound(18, headerH * 34 / 100, 34));
	subFont.setBold(false);
	subFont.setPixelSize(qBound(12, headerH * 18 / 100, 18));

	const QFontMetrics titleMetrics(titleFont);
	const QFontMetrics subMetrics(subFont);
	const qint64 total = GameStats::PlayedSeconds(m_romPath);
	const int rightW   = qMax(subMetrics.horizontalAdvance(tr("Session: %1").arg(DurationText(m_sessionNs / 1000000000))),
							  subMetrics.horizontalAdvance(tr("Total: %1").arg(DurationText(total)))) +
					   pad;
	const int textX		 = box.right() + pad + 4;
	const int textW		 = qMax(40, hd.right() - textX - rightW - pad * 2);
	const QString custom = m_bootBios ? QString() : SettingsManager::Instance().GameTitle(m_romPath);
	const QString title	 = m_bootBios ? m_romPath : (custom.isEmpty() ? QFileInfo(m_romPath).completeBaseName() : custom);
	const QString sub	 = (m_bootBios ? QString() : QFileInfo(m_romPath).fileName() + "  -  ") +
					   QString::fromUtf8(Console_Name(m_console));
	const int blockH = titleMetrics.height() + subMetrics.height() + 2;
	int y			 = hd.top() + headerH / 2 - blockH / 2;

	painter.setFont(titleFont);
	painter.setPen(text);
	painter.drawText(QRect(textX, y, textW, titleMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
					 titleMetrics.elidedText(title, Qt::ElideRight, textW));
	y += titleMetrics.height() + 2;
	painter.setFont(subFont);
	painter.setPen(muted);
	painter.drawText(QRect(textX, y, textW, subMetrics.height()), Qt::AlignLeft | Qt::AlignVCenter,
					 subMetrics.elidedText(sub, Qt::ElideMiddle, textW));

	const int rightX = hd.right() - pad - 2;
	const int clockH = titleMetrics.height();
	const int stackH = clockH + (m_bootBios ? 1 : 2) * (subMetrics.height() + 1);
	int ry			 = hd.top() + headerH / 2 - stackH / 2;

	painter.setFont(titleFont);
	painter.setPen(text);
	painter.drawText(QRect(rightX - 400, ry, 400, clockH), Qt::AlignRight | Qt::AlignVCenter,
					 QTime::currentTime().toString("HH:mm"));
	ry += clockH;
	painter.setFont(subFont);
	painter.setPen(muted);
	painter.drawText(QRect(rightX - 400, ry, 400, subMetrics.height()), Qt::AlignRight | Qt::AlignVCenter,
					 tr("Session: %1").arg(DurationText(m_sessionNs / 1000000000)));
	if (!m_bootBios)
	{
		ry += subMetrics.height() + 1;
		painter.drawText(QRect(rightX - 400, ry, 400, subMetrics.height()), Qt::AlignRight | Qt::AlignVCenter,
						 tr("Total: %1").arg(DurationText(total)));
	}

	/* ---- rows: one library-style card each, across the whole width */
	painter.save();
	painter.setClipRect(m_menuList);
	for (int i = 0; i < m_menu.size(); i++)
	{
		const MenuItem& item = m_menu[i];

		if (!item.rect.intersects(m_menuList))
			continue;
		const bool focus	= i == m_menuFocus;
		const int rowH		= item.rect.height();
		const int inset		= qBound(14, rowH / 3, 28);
		const QRect button	= item.rect.adjusted(0, 3, 0, -3);
		QFont font			= painter.font();

		font.setPixelSize(qBound(14, rowH * 42 / 100, 26));
		font.setBold(true);
		painter.setFont(font);
		BlueStyle::PaintButton(&painter, button.adjusted(4, 2, -4, -2),
							   focus ? BlueStyle::State::Selected : BlueStyle::State::Normal, kMenuRadius - 3);

		const QFontMetrics fm(font);
		QString value = item.value;

		if (item.cycles && focus && !value.isEmpty())
			value = QString::fromUtf8("\xE2\x80\xB9  ") + value + QString::fromUtf8("  \xE2\x80\xBA");
		const int valueW = value.isEmpty() ? 0 : fm.horizontalAdvance(value);
		const int labelX = button.left() + inset;
		const QRect labelRect(labelX, button.top(), qMax(10, button.right() - inset - valueW - 12 - labelX),
							  button.height());

		painter.setPen(BlueStyle::ButtonText());
		painter.drawText(labelRect, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(item.label, Qt::ElideRight, labelRect.width()));
		if (valueW > 0)
		{
			painter.setPen(BlueStyle::ButtonMuted());
			painter.drawText(QRect(button.right() - inset - valueW, button.top(), valueW, button.height()),
							 Qt::AlignRight | Qt::AlignVCenter, value);
		}
	}
	painter.restore();

	/* ---- footer: what the keys do */
	if (m_menuFooter.height() <= 0)
		return;

	struct Hint
	{
		QStringList keys;
		QString text;
	};
	const Hint hints[] = {{{QString::fromUtf8("\xE2\x86\x91"), QString::fromUtf8("\xE2\x86\x93")}, tr("Change Selection")},
						  {{tr("Enter")}, tr("Select")},
						  {{tr("Esc")}, tr("Back to Game")}};
	QFont hintFont = painter.font();

	hintFont.setPixelSize(qBound(12, m_menuFooter.height() * 42 / 100, 22));
	painter.setFont(hintFont);

	const QFontMetrics hm(hintFont);
	const int capH = hm.height() + 4;
	int x		   = width() - 22;

	for (int i = 2; i >= 0; i--)
	{
		const Hint& hint = hints[i];
		const int textW	 = hm.horizontalAdvance(hint.text);

		x -= textW;
		painter.setPen(text);
		painter.drawText(QRect(x, m_menuFooter.top(), textW, m_menuFooter.height()), Qt::AlignLeft | Qt::AlignVCenter,
						 hint.text);
		x -= 8;
		for (int k = hint.keys.size() - 1; k >= 0; k--)
		{
			const int capW = qMax(capH, hm.horizontalAdvance(hint.keys[k]) + 10);
			const QRect cap(x - capW, m_menuFooter.center().y() - capH / 2, capW, capH);

			painter.setPen(QPen(text, 1.4));
			painter.setBrush(Qt::NoBrush);
			painter.drawRoundedRect(QRectF(cap).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
			painter.drawText(cap, Qt::AlignCenter, hint.keys[k]);
			x -= capW + 3;
		}
		x -= 26;
	}
}
