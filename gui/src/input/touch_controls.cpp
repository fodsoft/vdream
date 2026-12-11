// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include <QLineF>
#include "touch_controls.h"
#include "app_paths.h"
#include "settings/settings_manager.h"

#include <QCoreApplication>
#include <QFile>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDevice>
#include <QLabel>
#include <QMouseEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QPushButton>
#include <QSlider>
#include <QTouchEvent>
#include <QVBoxLayout>
#include <cmath>

namespace
{
constexpr qreal kHitMargin = 1.15; /* fingers are bigger than the art */
constexpr qreal kPi		   = 3.14159265358979323846;
/* The layouts are drawn for a window at least this much wider than tall. Narrower than that the
 * whole set shrinks, uniformly, instead of being squeezed sideways into overlapping shapes. */
constexpr qreal kDesignAspect = 1.5;

QString ConsoleKey(Console console)
{
	return (QString::fromUtf8(Console_Key(console)));
}
} // namespace

TouchControls::TouchControls(QWidget* parent) : QWidget(parent)
{
	setAttribute(Qt::WA_AcceptTouchEvents);
	setAttribute(Qt::WA_TranslucentBackground);
	setMouseTracking(false);
	setFocusPolicy(Qt::NoFocus);
	BuildEditPanel();
}

bool TouchControls::ShouldBeShown()
{
	const QString mode = SettingsManager::Instance().Value("Touch/Visibility", "auto").toString();

	if (mode == "always")
		return (true);
	if (mode == "never")
		return (false);
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
	return (true);
#else
	for (const QInputDevice* device : QInputDevice::devices())
	{
		if (device->type() == QInputDevice::DeviceType::TouchScreen)
			return (true);
	}
	return (false);
#endif
}

/* ---------------------------------------------------------------- layouts */

QVector<TouchControls::Control> TouchControls::DefaultLayout(Console console) const
{
	QVector<Control> list;

	auto add = [&list](const char* id, const char* label, const char* shape, const QColor& color, Kind kind, int bit,
					   qreal x, qreal y, qreal size, bool pill = false)
	{
		Control c;

		c.id	= id;
		c.label = label;
		c.image = id;
		c.shape = shape;
		c.color = color;
		c.kind	= kind;
		c.bit	= bit;
		c.pill	= pill;
		c.pos = c.defaultPos = QPointF(x, y);
		c.size				 = size;
		list.append(c);
	};
	const QColor red(226, 59, 59), yellow(242, 194, 48), blue(47, 111, 214), green(58, 168, 69),
		orange(242, 138, 30), purple(106, 85, 184), slate(74, 86, 116), silver(176, 182, 192);
	/* a glyph from assets/mobile/touch drawn on the last control added, instead of a word */
	auto icon = [&list](const char* name) { list.last().icon = name; };

	if (console == CONSOLE_VSMILEBABY)
	{
		/* As on the toy: star, triangle, circle, square and heart in a row, a
		 * cloud ball and a plain ball under them. */
		add("Yellow", "", "star", yellow, Kind::Button, INPUT_BABY_YELLOW, 0.18, 0.56, 0.17);
		add("Blue", "", "triangle", blue, Kind::Button, INPUT_BABY_BLUE, 0.34, 0.56, 0.17);
		add("Orange", "", "circle", orange, Kind::Button, INPUT_BABY_ORANGE, 0.50, 0.56, 0.17);
		add("Green", "", "square", green, Kind::Button, INPUT_BABY_GREEN, 0.66, 0.56, 0.17);
		add("Red", "", "heart", red, Kind::Button, INPUT_BABY_RED, 0.82, 0.56, 0.17);
		add("Cloud", "", "cloud", purple, Kind::Button, INPUT_BABY_CLOUD, 0.22, 0.82, 0.20);
		icon("cloud_button");
		add("Ball", "", "ball", purple, Kind::Button, INPUT_BABY_BALL, 0.78, 0.82, 0.20);
		add("Mode1", "1", "round", slate, Kind::Button, INPUT_BABY_MODE1, 0.40, 0.86, 0.095);
		add("Mode2", "2", "round", slate, Kind::Button, INPUT_BABY_MODE2, 0.50, 0.86, 0.095);
		add("Mode3", "3", "round", slate, Kind::Button, INPUT_BABY_MODE3, 0.60, 0.86, 0.095);
		add("Exit", "", "round", slate, Kind::Button, INPUT_BABY_EXIT, 0.92, 0.11, 0.10);
		icon("exit_button");
	}
	else if (console == CONSOLE_VFLASH)
	{
		/* The V.Flash pad: stick on the left, the four colours as a diamond on the
		 * right (yellow on top, red left, green right, blue below) and the orange
		 * Enter button in the middle. Help, Menu (the book, which sends the ABC bit) and
		 * Exit are the three small buttons on the pad's top edge. */
		add("DPad", "", "stick", purple, Kind::DPad, -1, 0.15, 0.68, 0.36);
		add("Yellow", "", "gem", yellow, Kind::Button, INPUT_YELLOW, 0.84, 0.54, 0.14);
		add("Red", "", "gem", red, Kind::Button, INPUT_RED, 0.766, 0.68, 0.14);
		add("Green", "", "gem", green, Kind::Button, INPUT_GREEN, 0.914, 0.68, 0.14);
		add("Blue", "", "gem", blue, Kind::Button, INPUT_BLUE, 0.84, 0.82, 0.14);
		add("Enter", "", "enter", orange, Kind::Button, INPUT_ENTER, 0.50, 0.84, 0.15);
		add("Help", "", "round", slate, Kind::Button, INPUT_HELP, 0.43, 0.11, 0.095);
		icon("help_button");
		add("ABC", "", "round", slate, Kind::Button, INPUT_ABC, 0.50, 0.11, 0.095);
		icon("menu_button");
		add("Exit", "", "round", slate, Kind::Button, INPUT_EXIT, 0.57, 0.11, 0.095);
		icon("exit_button");
	}
	else
	{
		/* V.Smile: the stick on the left; red, yellow, blue and green in an arc that rises in the
		 * middle with the big orange Enter below it, as on the pad (assets/img/controllers/vsmile.png);
		 * Help, Exit and ABC in a row along the bottom between the two. */
		add("DPad", "", "stick", purple, Kind::DPad, -1, 0.16, 0.66, 0.36);
		add("Red", "", "gem", red, Kind::Button, INPUT_RED, 0.62, 0.52, 0.12);
		add("Yellow", "", "gem", yellow, Kind::Button, INPUT_YELLOW, 0.71, 0.45, 0.12);
		add("Blue", "", "gem", blue, Kind::Button, INPUT_BLUE, 0.81, 0.45, 0.12);
		add("Green", "", "gem", green, Kind::Button, INPUT_GREEN, 0.90, 0.52, 0.12);
		add("Enter", "", "enter", orange, Kind::Button, INPUT_ENTER, 0.77, 0.78, 0.22);
		add("Help", "", "round", slate, Kind::Button, INPUT_HELP, 0.40, 0.86, 0.095);
		icon("help_button");
		add("Exit", "", "round", slate, Kind::Button, INPUT_EXIT, 0.47, 0.86, 0.095);
		icon("exit_button");
		add("ABC", "", "pill", slate, Kind::Button, INPUT_ABC, 0.575, 0.86, 0.10, true);
		icon("abc_button");
	}
	add("Menu", "", "menu", silver, Kind::Menu, -1, 0.09, 0.09, 0.09, true);
	return (list);
}

QString TouchControls::Key(const Control& control, const char* field) const
{
	return (QString("Touch.%1/%2.%3").arg(ConsoleKey(m_console), control.id, field));
}

void TouchControls::LoadLayout()
{
	SettingsManager& settings = SettingsManager::Instance();

	/* Layouts saved by older versions had other positions and the wrong colour order. */
	if (settings.Value("Touch/LayoutVersion", 1).toInt() < 2)
	{
		for (int c = CONSOLE_VSMILE; c < CONSOLE_COUNT; c++)
			settings.Remove("Touch." + ConsoleKey((Console)c));
		settings.SetValue("Touch/LayoutVersion", 2);
	}
	/* The V.Smile layout was redone after the pad's picture: positions saved for the old one no longer fit. */
	if (settings.Value("Touch/LayoutVersion", 1).toInt() < 3)
	{
		settings.Remove("Touch." + ConsoleKey(CONSOLE_VSMILE));
		settings.SetValue("Touch/LayoutVersion", 3);
	}
	/* The V.Smile Baby pills 1, 2 and 3 were spaced so that they overlapped. */
	if (settings.Value("Touch/LayoutVersion", 1).toInt() < 4)
	{
		settings.Remove("Touch." + ConsoleKey(CONSOLE_VSMILEBABY));
		settings.SetValue("Touch/LayoutVersion", 4);
	}
	/* V.Smile and V.Smile Baby were laid out again, with pictures on the small buttons. */
	if (settings.Value("Touch/LayoutVersion", 1).toInt() < 5)
	{
		settings.Remove("Touch." + ConsoleKey(CONSOLE_VSMILE));
		settings.Remove("Touch." + ConsoleKey(CONSOLE_VSMILEBABY));
		settings.SetValue("Touch/LayoutVersion", 5);
	}
	m_joystick = settings.Value("Touch/DirectionControl", "joystick").toString() != "dpad";
	m_stickId  = -2;
	m_stickOffset = QPointF();
	m_controls = DefaultLayout(m_console);
	for (Control& c : m_controls)
	{
		c.pos.setX(qBound(0.0, settings.Value(Key(c, "x"), c.defaultPos.x()).toDouble(), 1.0));
		c.pos.setY(qBound(0.0, settings.Value(Key(c, "y"), c.defaultPos.y()).toDouble(), 1.0));
		c.scale	  = qBound(0.4, settings.Value(Key(c, "scale"), c.defaultScale).toDouble(), 3.0);
		c.opacity = qBound(0.1, settings.Value(Key(c, "opacity"), c.defaultOpacity).toDouble(), 1.0);
	}
	m_globalOpacity = qBound(0.1, settings.Value("Touch/GlobalOpacity", 0.7).toDouble(), 1.0);
	m_menuHeld		= QVector<bool>(m_controls.size(), false);
}

void TouchControls::SaveLayout() const
{
	SettingsManager& settings = SettingsManager::Instance();

	for (const Control& c : m_controls)
	{
		settings.SetValue(Key(c, "x"), qRound(c.pos.x() * 1000) / 1000.0);
		settings.SetValue(Key(c, "y"), qRound(c.pos.y() * 1000) / 1000.0);
		settings.SetValue(Key(c, "scale"), qRound(c.scale * 100) / 100.0);
		settings.SetValue(Key(c, "opacity"), qRound(c.opacity * 100) / 100.0);
	}
	settings.SetValue("Touch/GlobalOpacity", qRound(m_globalOpacity * 100) / 100.0);
	settings.Sync();
}

void TouchControls::SetConsole(Console console)
{
	m_console = console;
	LoadLayout();
	m_points.clear();
	m_mask = 0;
	SetEditMode(false);
	update();
}

/* --------------------------------------------------------------- geometry */

/* What sizes are measured against: the window's height, or less when the window is narrow. */
qreal TouchControls::Reference() const
{
	return (qMin<qreal>(height(), width() / kDesignAspect));
}

/* In a narrow window the layout keeps its proportions: what sits in the lower part of the
 * layout hugs the bottom edge, what sits at the top (the menu button) hugs the top. */
QPointF TouchControls::CentreOf(const Control& control) const
{
	const qreal ref = Reference();

	if (ref >= height())
		return (QPointF(control.pos.x() * width(), control.pos.y() * height()));
	if (control.defaultPos.y() < 0.2)
		return (QPointF(control.pos.x() * width(), control.pos.y() * ref));
	return (QPointF(control.pos.x() * width(), height() - (1.0 - control.pos.y()) * ref));
}

QPointF TouchControls::PosOf(const Control& control, const QPointF& centre) const
{
	const qreal ref = Reference();
	qreal y			= centre.y() / height();

	if (ref < height())
		y = control.defaultPos.y() < 0.2 ? centre.y() / ref : 1.0 - (height() - centre.y()) / ref;
	return (QPointF(qBound(0.02, centre.x() / width(), 0.98), qBound(0.02, y, 0.98)));
}

QRectF TouchControls::RectOf(const Control& control) const
{
	const qreal d = control.size * control.scale * Reference();
	const qreal w = control.pill ? d * 1.8 : d;
	const qreal h = control.pill ? d * 0.75 : d;
	const QPointF mid = CentreOf(control);

	return (QRectF(mid.x() - w / 2, mid.y() - h / 2, w, h));
}

QPixmap TouchControls::Art(const QString& name) const
{
	auto found = m_art.constFind(name);

	if (found != m_art.constEnd())
		return (*found);

	/* Art dropped next to the program wins over the drawn controls. */
	/* "custom_" keeps the old placeholder files (dpad.png, menu.png...) from matching:
	 * file names are not case-sensitive on Windows. */
	const QString disk = AppPaths::AssetDir() + "/mobile/touch/custom_" + name + ".png";
	QPixmap pixmap(QFile::exists(disk) ? disk : QString());

	m_art.insert(name, pixmap);
	return (pixmap);
}

QPixmap TouchControls::Icon(const QString& name) const
{
	auto found = m_icons.constFind(name);

	if (found != m_icons.constEnd())
		return (*found);

	/* compiled into the program; the folder of the assets and the copy of it in the Android package are tried too,
	 * and the glyph is drawn by DrawIcon when none of them has it */
	QPixmap pixmap(":/touch/" + name + ".png");

	if (pixmap.isNull())
		pixmap = QPixmap(":/assets/mobile/touch/" + name + ".png");
	if (pixmap.isNull())
		pixmap = QPixmap(AppPaths::AssetDir() + "/mobile/touch/" + name + ".png");
	m_icons.insert(name, pixmap);
	return (pixmap);
}

/* The same glyphs, drawn with lines, for when the pictures cannot be loaded */
void TouchControls::DrawFallbackIcon(QPainter& painter, const QRectF& body, const QString& name, qreal fraction) const
{
	const qreal side = qMin(body.width(), body.height()) * fraction;
	const QRectF r(body.center().x() - side / 2, body.center().y() - side / 2, side, side);
	QPen pen(Qt::white, qMax(1.5, side * 0.12), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);

	painter.save();
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setPen(pen);
	painter.setBrush(Qt::NoBrush);
	if (name == QLatin1String("exit_button"))
	{
		/* a door with an arrow going out */
		painter.drawLine(QPointF(r.left() + r.width() * 0.1, r.top()), QPointF(r.left() + r.width() * 0.1, r.bottom()));
		painter.drawLine(QPointF(r.left() + r.width() * 0.1, r.top()), QPointF(r.left() + r.width() * 0.55, r.top()));
		painter.drawLine(QPointF(r.left() + r.width() * 0.1, r.bottom()), QPointF(r.left() + r.width() * 0.55, r.bottom()));
		painter.drawLine(QPointF(r.left() + r.width() * 0.35, r.center().y()), QPointF(r.right(), r.center().y()));
		painter.drawLine(QPointF(r.right() - r.width() * 0.22, r.center().y() - r.height() * 0.2), QPointF(r.right(), r.center().y()));
		painter.drawLine(QPointF(r.right() - r.width() * 0.22, r.center().y() + r.height() * 0.2), QPointF(r.right(), r.center().y()));
	}
	else if (name == QLatin1String("help_button"))
	{
		QFont font = painter.font();

		font.setBold(true);
		font.setPixelSize(qMax(8, int(side)));
		painter.setFont(font);
		painter.drawText(r, Qt::AlignCenter, QStringLiteral("?"));
	}
	else if (name == QLatin1String("menu_button"))
	{
		for (int i = 0; i < 3; i++)
		{
			const qreal y = r.top() + r.height() * (0.2 + i * 0.3);

			painter.drawLine(QPointF(r.left() + r.width() * 0.1, y), QPointF(r.right() - r.width() * 0.1, y));
		}
	}
	else if (name == QLatin1String("abc_button"))
	{
		QFont font = painter.font();

		font.setBold(true);
		font.setPixelSize(qMax(8, int(side * 0.62)));
		painter.setFont(font);
		painter.drawText(r, Qt::AlignCenter, QStringLiteral("ABC"));
	}
	else
	{
		/* the cloud: three round bumps over a flat base */
		QPainterPath cloud;

		cloud.moveTo(r.left() + r.width() * 0.18, r.bottom() - r.height() * 0.22);
		cloud.arcTo(QRectF(r.left(), r.top() + r.height() * 0.38, r.width() * 0.4, r.height() * 0.4), 270, -180);
		cloud.arcTo(QRectF(r.left() + r.width() * 0.2, r.top() + r.height() * 0.1, r.width() * 0.5, r.height() * 0.5), 180, -170);
		cloud.arcTo(QRectF(r.left() + r.width() * 0.52, r.top() + r.height() * 0.3, r.width() * 0.4, r.height() * 0.48), 100, -190);
		cloud.closeSubpath();
		painter.drawPath(cloud);
	}
	painter.restore();
}

/* The glyph, white, centred on a button and fitted into `fraction` of its width and height */
void TouchControls::DrawIcon(QPainter& painter, const QRectF& body, const QString& name, qreal fraction) const
{
	const QPixmap glyph = Icon(name);

	if (glyph.isNull())
	{
		DrawFallbackIcon(painter, body, name, fraction);
		return;
	}

	const qreal k = qMin(body.width() * fraction / glyph.width(), body.height() * fraction / glyph.height());
	const qreal w = glyph.width() * k;
	const qreal h = glyph.height() * k;
	const QRectF to(body.center().x() - w / 2, body.center().y() - h / 2, w, h);

	painter.save();
	painter.setRenderHint(QPainter::SmoothPixmapTransform);
	painter.drawPixmap(to, glyph, QRectF());
	painter.restore();
}

int TouchControls::ControlAt(const QPointF& point) const
{
	for (int i = m_controls.size() - 1; i >= 0; i--)
	{
		const QRectF r	= RectOf(m_controls[i]);
		const QPointF c = r.center();
		const QRectF grown(c.x() - r.width() * kHitMargin / 2, c.y() - r.height() * kHitMargin / 2,
						   r.width() * kHitMargin, r.height() * kHitMargin);

		if (grown.contains(point))
			return (i);
	}
	return (-1);
}

/* ------------------------------------------------------------------ input */

void TouchControls::UpdateMask()
{
	uint32_t mask = 0;

	if (!m_points.contains(m_stickId))
	{
		m_stickId	  = -2;
		m_stickOffset = QPointF();
	}
	for (int i = 0; i < m_controls.size(); i++)
	{
		const Control& c = m_controls[i];
		bool menuDown	 = false;

		for (auto it = m_points.constBegin(); it != m_points.constEnd(); ++it)
		{
			const QRectF r		 = RectOf(c);
			const QPointF centre = r.center();
			const QPointF p		 = it.value();

			if (c.kind == Kind::DPad)
			{
				const qreal radius = r.width() / 2 * (m_joystick ? 1.0 : kHitMargin);
				qreal dx = (p.x() - centre.x()) / radius, dy = (p.y() - centre.y()) / radius;
				qreal limit = 0.3;

				if (m_joystick)
				{
					/* only the finger that took the stick; it may slide outside the base */
					if (it.key() != m_stickId)
						continue;
					const qreal len = std::sqrt(dx * dx + dy * dy);

					if (len > 1.0)
					{
						dx /= len;
						dy /= len;
					}
					m_stickOffset = QPointF(dx, dy);
					limit		  = 0.3;
				}
				else if (dx * dx + dy * dy > 1.0)
					continue;
				if (dy < -limit)
					mask |= 1u << INPUT_UP;
				if (dy > limit)
					mask |= 1u << INPUT_DOWN;
				if (dx < -limit)
					mask |= 1u << INPUT_LEFT;
				if (dx > limit)
					mask |= 1u << INPUT_RIGHT;
			}
			else
			{
				const QRectF grown(centre.x() - r.width() * kHitMargin / 2, centre.y() - r.height() * kHitMargin / 2,
								   r.width() * kHitMargin, r.height() * kHitMargin);

				if (it.key() == m_stickId || !grown.contains(p))
					continue;
				if (c.kind == Kind::Menu)
					menuDown = true;
				else
					mask |= 1u << c.bit;
			}
		}
		if (c.kind == Kind::Menu)
		{
			if (menuDown && !m_menuHeld[i])
				emit MenuRequested();
			m_menuHeld[i] = menuDown;
		}
	}
	m_mask = mask;
}

void TouchControls::PointerDown(int id, const QPointF& point)
{
	if (m_edit)
	{
		const int index = ControlAt(point);

		if (index >= 0)
		{
			SelectControl(index);
			m_dragId	 = id;
			m_dragOffset = point - CentreOf(m_controls[index]);
		}
		update();
		return;
	}
	if (m_freeCam && ControlAt(point) < 0)
	{
		m_camPoints.insert(id, point);
		return;
	}
	m_points.insert(id, point);
	if (m_joystick && m_stickId == -2)
	{
		const int hit = ControlAt(point);

		if (hit >= 0 && m_controls[hit].kind == Kind::DPad)
			m_stickId = id;
	}
	UpdateMask();
	update();
}

void TouchControls::PointerMove(int id, const QPointF& point)
{
	if (m_edit)
	{
		if (id == m_dragId && m_selected >= 0)
		{
			const QPointF centre = point - m_dragOffset;

			m_controls[m_selected].pos = PosOf(m_controls[m_selected], centre);
			update();
		}
		return;
	}
	if (m_camPoints.contains(id))
	{
		const QPointF before = m_camPoints.value(id);

		if (m_camPoints.size() == 1)
			emit CameraDrag(point - before);
		else
		{
			/* the distance to the other finger before and after */
			QPointF other = before;

			for (auto it = m_camPoints.constBegin(); it != m_camPoints.constEnd(); ++it)
				if (it.key() != id)
					other = it.value();

			auto distance = [&other](const QPointF& a) { return (QLineF(a, other).length()); };

			emit CameraZoom(distance(point) - distance(before));
		}
		m_camPoints[id] = point;
		return;
	}
	if (m_points.contains(id))
	{
		m_points[id] = point;
		UpdateMask();
		update();
	}
}

void TouchControls::PointerUp(int id)
{
	if (m_edit)
	{
		if (id == m_dragId)
		{
			m_dragId = -2;
			SaveLayout();
		}
		return;
	}
	if (m_camPoints.remove(id))
		return;
	m_points.remove(id);
	UpdateMask();
	update();
}

void TouchControls::SetFreeCam(bool on)
{
	m_freeCam = on;
	m_camPoints.clear();
}

bool TouchControls::event(QEvent* e)
{
	switch (e->type())
	{
		case QEvent::TouchBegin:
		case QEvent::TouchUpdate:
		case QEvent::TouchEnd:
		case QEvent::TouchCancel:
		{
			auto* touch = static_cast<QTouchEvent*>(e);

			for (const QEventPoint& p : touch->points())
			{
				if (p.state() == QEventPoint::Pressed)
					PointerDown(p.id(), p.position());
				else if (p.state() == QEventPoint::Updated)
					PointerMove(p.id(), p.position());
				else if (p.state() == QEventPoint::Released)
					PointerUp(p.id());
			}
			if (e->type() == QEvent::TouchCancel)
			{
				m_points.clear();
				UpdateMask();
			}
			e->accept();
			return (true);
		}
		default:
			return (QWidget::event(e));
	}
}

void TouchControls::mousePressEvent(QMouseEvent* e)
{
	PointerDown(-1, e->position());
}

void TouchControls::mouseMoveEvent(QMouseEvent* e)
{
	PointerMove(-1, e->position());
}

void TouchControls::mouseReleaseEvent(QMouseEvent*)
{
	PointerUp(-1);
}

void TouchControls::resizeEvent(QResizeEvent* e)
{
	QWidget::resizeEvent(e);
	if (m_panel)
		m_panel->move((width() - m_panel->width()) / 2, 8);
}

/* --------------------------------------------------------------- painting */

void TouchControls::paintEvent(QPaintEvent*)
{
	QPainter painter(this);

	painter.setRenderHint(QPainter::SmoothPixmapTransform);
	painter.setRenderHint(QPainter::Antialiasing);

	if (m_edit)
		painter.fillRect(rect(), QColor(0, 0, 0, 90));

	for (int i = 0; i < m_controls.size(); i++)
	{
		const Control& c = m_controls[i];
		QRectF r		 = RectOf(c);
		const bool pressed =
			!m_edit && ((c.kind == Kind::Menu && m_menuHeld[i]) || (c.bit >= 0 && (m_mask >> c.bit) & 1));
		qreal opacity = c.opacity * m_globalOpacity;

		if (m_edit)
			opacity = qMax(0.55, opacity);
		if (pressed)
		{
			opacity = qMin(1.0, opacity + 0.35);
			r		= r.adjusted(r.width() * 0.04, r.height() * 0.04, -r.width() * 0.04, -r.height() * 0.04);
		}
		painter.setOpacity(opacity);
		if (const QPixmap art = Art(c.image); !art.isNull())
		{
			painter.drawPixmap(r, art, QRectF());
			if (!c.label.isEmpty())
			{
				QFont font = painter.font();

				font.setBold(true);
				font.setPixelSize(qMax(8, int(r.height() * (c.pill ? 0.42 : 0.26))));
				painter.setFont(font);
				painter.setPen(Qt::white);
				painter.drawText(r, Qt::AlignCenter, c.label);
			}
		}
		else
			PaintControl(painter, c, r, pressed);
		if (m_edit)
		{
			painter.setOpacity(1.0);
			painter.setPen(QPen(i == m_selected ? QColor(255, 235, 59) : QColor(255, 255, 255, 170),
								i == m_selected ? 3 : 1, Qt::DashLine));
			painter.setBrush(Qt::NoBrush);
			painter.drawRoundedRect(r.adjusted(-3, -3, 3, 3), 8, 8);
		}
	}
}


/* ----------------------------------------------------- drawn controls */

namespace
{
/* Glossy body: light from the top left, a dark rim, a soft highlight. */
void FillGlossy(QPainter& p, const QPainterPath& path, const QRectF& r, const QColor& base, bool pressed)
{
	const qreal rim = qMax(1.5, r.width() * 0.035);
	QRadialGradient g(r.center() + QPointF(-r.width() * 0.16, -r.height() * 0.22), r.width() * 0.75);

	if (!pressed)
	{
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0, 0, 0, 80));
		p.drawPath(path.translated(0, r.height() * 0.045));
	}
	g.setColorAt(0.0, base.lighter(pressed ? 125 : 160));
	g.setColorAt(0.55, base);
	g.setColorAt(1.0, base.darker(pressed ? 190 : 165));
	p.setBrush(g);
	p.setPen(QPen(base.darker(200), rim, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.drawPath(path);

	p.save();
	p.setClipPath(path);
	QRectF shine(r.left() + r.width() * 0.16, r.top() + r.height() * 0.07, r.width() * 0.68, r.height() * 0.38);
	QLinearGradient sg(shine.topLeft(), shine.bottomLeft());

	sg.setColorAt(0.0, QColor(255, 255, 255, pressed ? 90 : 190));
	sg.setColorAt(1.0, QColor(255, 255, 255, 0));
	p.setPen(Qt::NoPen);
	p.setBrush(sg);
	p.drawEllipse(shine);
	p.restore();
}

QPainterPath CirclePath(const QRectF& r)
{
	QPainterPath path;

	path.addEllipse(r);
	return (path);
}

QPainterPath StarPath(const QRectF& r)
{
	QPainterPath path;
	const QPointF c = r.center();
	const qreal outer = r.width() * 0.5, inner = outer * 0.48;

	for (int i = 0; i < 10; i++)
	{
		const qreal angle = -kPi / 2 + i * kPi / 5;
		const qreal rad	  = i % 2 ? inner : outer;
		const QPointF pt(c.x() + std::cos(angle) * rad, c.y() + std::sin(angle) * rad + r.height() * 0.03);

		if (i == 0)
			path.moveTo(pt);
		else
			path.lineTo(pt);
	}
	path.closeSubpath();
	return (path);
}

QPainterPath TrianglePath(const QRectF& r)
{
	QPainterPath path;

	path.moveTo(r.center().x(), r.top() + r.height() * 0.06);
	path.lineTo(r.right() - r.width() * 0.04, r.bottom() - r.height() * 0.14);
	path.lineTo(r.left() + r.width() * 0.04, r.bottom() - r.height() * 0.14);
	path.closeSubpath();
	return (path);
}

QPainterPath SquarePath(const QRectF& r)
{
	QPainterPath path;

	path.addRoundedRect(r.adjusted(r.width() * 0.06, r.height() * 0.06, -r.width() * 0.06, -r.height() * 0.06),
						r.width() * 0.2, r.width() * 0.2);
	return (path);
}

QPainterPath HeartPath(const QRectF& r)
{
	auto at = [&r](qreal x, qreal y) { return (QPointF(r.left() + x * r.width(), r.top() + y * r.height())); };
	QPainterPath path;

	path.moveTo(at(0.5, 0.94));
	path.cubicTo(at(0.04, 0.62), at(0.0, 0.26), at(0.25, 0.12));
	path.cubicTo(at(0.40, 0.04), at(0.5, 0.16), at(0.5, 0.25));
	path.cubicTo(at(0.5, 0.16), at(0.60, 0.04), at(0.75, 0.12));
	path.cubicTo(at(1.0, 0.26), at(0.96, 0.62), at(0.5, 0.94));
	path.closeSubpath();
	return (path);
}

void Label(QPainter& p, const QRectF& r, const QString& text, qreal factor, const QColor& colour)
{
	QFont font = p.font();

	font.setBold(true);
	font.setPixelSize(qMax(8, int(r.height() * factor)));
	p.setFont(font);
	p.setPen(colour);
	p.drawText(r, Qt::AlignCenter, text);
}
} // namespace

void TouchControls::PaintControl(QPainter& painter, const Control& c, const QRectF& r, bool pressed) const
{
	if (c.kind == Kind::DPad)
	{
		if (m_joystick)
			PaintStick(painter, r);
		else
			PaintDPad(painter, r);
		return;
	}
	if (c.kind == Kind::Menu)
	{
		painter.setPen(Qt::NoPen);
		painter.setBrush(QColor(30, 40, 60, 210));
		painter.drawRoundedRect(r, r.height() * 0.3, r.height() * 0.3);
		painter.setBrush(QColor(235, 240, 250));
		for (int i = 0; i < 3; i++)
			painter.drawRoundedRect(QRectF(r.left() + r.width() * 0.22, r.top() + r.height() * (0.26 + i * 0.2),
										   r.width() * 0.56, r.height() * 0.1),
									2, 2);
		return;
	}
	if (c.shape == "pill" || c.shape == "round")
	{
		const bool round = c.shape == "round";
		/* a round button is as wide as it is tall, whatever the rectangle says */
		const QRectF body = round ? QRectF(r.center().x() - r.height() / 2, r.top(), r.height(), r.height()) : r;
		QPainterPath path;

		path.addRoundedRect(body, body.height() * 0.5, body.height() * 0.5);
		FillGlossy(painter, path, body, c.color, pressed);
		if (!c.icon.isEmpty())
			DrawIcon(painter, body, c.icon, round ? 0.58 : 0.72);
		else if (!c.label.isEmpty())
		{
			/* a soft shadow under the white word keeps it readable on the gloss */
			Label(painter, body.translated(0, body.height() * 0.03), c.label, 0.5, QColor(0, 0, 0, 90));
			Label(painter, body, c.label, 0.5, Qt::white);
		}
		return;
	}
	if (c.shape == "enter")
	{
		/* silver ring around the big orange button */
		QRectF ring = r;

		painter.setPen(Qt::NoPen);
		if (!pressed)
		{
			painter.setBrush(QColor(0, 0, 0, 80));
			painter.drawEllipse(ring.translated(0, ring.height() * 0.04));
		}
		QLinearGradient rg(ring.topLeft(), ring.bottomRight());
		rg.setColorAt(0, QColor(236, 240, 246));
		rg.setColorAt(1, QColor(130, 138, 152));
		painter.setBrush(rg);
		painter.setPen(QPen(QColor(70, 76, 90), qMax(1.5, r.width() * 0.02)));
		painter.drawEllipse(ring);
		const QRectF inner = ring.adjusted(ring.width() * 0.09, ring.height() * 0.09, -ring.width() * 0.09,
										   -ring.height() * 0.09);

		FillGlossy(painter, CirclePath(inner), inner, c.color, pressed);
		if (r.width() > 0)
		{
			/* the check mark and the word, as printed on the pad */
			QPainterPath check;

			check.moveTo(inner.left() + inner.width() * 0.40, inner.top() + inner.height() * 0.40);
			check.lineTo(inner.left() + inner.width() * 0.47, inner.top() + inner.height() * 0.47);
			check.lineTo(inner.left() + inner.width() * 0.60, inner.top() + inner.height() * 0.30);
			painter.setBrush(Qt::NoBrush);
			painter.setPen(QPen(QColor(255, 226, 120), qMax(1.5, inner.width() * 0.035), Qt::SolidLine, Qt::RoundCap,
								Qt::RoundJoin));
			painter.drawPath(check);
			Label(painter, QRectF(inner.left(), inner.top() + inner.height() * 0.46, inner.width(), inner.height() * 0.3),
				  tr("ENTER"), 0.9, QColor(255, 226, 120));
		}
		return;
	}
	QPainterPath path;

	if (c.shape == "star")
		path = StarPath(r);
	else if (c.shape == "triangle")
		path = TrianglePath(r);
	else if (c.shape == "square")
		path = SquarePath(r);
	else if (c.shape == "heart")
		path = HeartPath(r);
	else if (c.shape == "cloud")
	{
		/* the cloud button is a ball with the cloud glyph on it */
		FillGlossy(painter, CirclePath(r), r, c.color, pressed);
		DrawIcon(painter, r, c.icon, 0.62);
		return;
	}
	else
		path = CirclePath(r);
	FillGlossy(painter, path, r, c.color, pressed);
}

void TouchControls::PaintStick(QPainter& painter, const QRectF& r) const
{
	/* orange base with a dark well, and a ball that follows the finger */
	const QRectF base = r;
	QRadialGradient bg(base.center() + QPointF(-base.width() * 0.12, -base.height() * 0.18), base.width() * 0.7);

	painter.setPen(Qt::NoPen);
	painter.setBrush(QColor(0, 0, 0, 70));
	painter.drawEllipse(base.translated(0, base.height() * 0.03));
	bg.setColorAt(0, QColor(255, 190, 90));
	bg.setColorAt(0.6, QColor(238, 140, 32));
	bg.setColorAt(1, QColor(170, 90, 10));
	painter.setBrush(bg);
	painter.setPen(QPen(QColor(120, 62, 8), qMax(1.5, r.width() * 0.015)));
	painter.drawEllipse(base);

	const QRectF well = base.adjusted(base.width() * 0.14, base.height() * 0.14, -base.width() * 0.14, -base.height() * 0.14);
	QRadialGradient wg(well.center(), well.width() * 0.6);

	wg.setColorAt(0, QColor(60, 36, 20));
	wg.setColorAt(1, QColor(28, 16, 8));
	painter.setBrush(wg);
	painter.setPen(Qt::NoPen);
	painter.drawEllipse(well);

	const qreal reach = base.width() * 0.2;
	const qreal kd	  = base.width() * 0.46;
	const QPointF mid = base.center() + QPointF(m_stickOffset.x() * reach, m_stickOffset.y() * reach);
	const QRectF knob(mid.x() - kd / 2, mid.y() - kd / 2, kd, kd);

	FillGlossy(painter, CirclePath(knob), knob, QColor(88, 70, 176), m_stickId != -2);
}

void TouchControls::PaintDPad(QPainter& painter, const QRectF& r) const
{
	const qreal arm = r.width() * 0.34;
	const QPointF c = r.center();
	QPainterPath cross;

	cross.addRoundedRect(QRectF(c.x() - arm / 2, r.top(), arm, r.height()), arm * 0.3, arm * 0.3);
	cross.addRoundedRect(QRectF(r.left(), c.y() - arm / 2, r.width(), arm), arm * 0.3, arm * 0.3);
	cross = cross.simplified();

	painter.setPen(Qt::NoPen);
	painter.setBrush(QColor(0, 0, 0, 80));
	painter.drawPath(cross.translated(0, r.height() * 0.03));
	QLinearGradient g(r.topLeft(), r.bottomRight());

	g.setColorAt(0, QColor(120, 100, 200));
	g.setColorAt(1, QColor(56, 44, 120));
	painter.setBrush(g);
	painter.setPen(QPen(QColor(30, 22, 70), qMax(1.5, r.width() * 0.02), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	painter.drawPath(cross);

	struct Arm
	{
		int input;
		qreal dx, dy;
	} arms[] = {{INPUT_UP, 0, -1}, {INPUT_DOWN, 0, 1}, {INPUT_LEFT, -1, 0}, {INPUT_RIGHT, 1, 0}};

	for (const Arm& a : arms)
	{
		const bool down = !m_edit && ((m_mask >> a.input) & 1);
		const QPointF tip(c.x() + a.dx * r.width() * 0.36, c.y() + a.dy * r.height() * 0.36);
		const qreal t = arm * 0.3;
		QPainterPath tri;

		tri.moveTo(tip.x() + a.dx * t, tip.y() + a.dy * t);
		tri.lineTo(tip.x() - a.dx * t + a.dy * t, tip.y() - a.dy * t + a.dx * t);
		tri.lineTo(tip.x() - a.dx * t - a.dy * t, tip.y() - a.dy * t - a.dx * t);
		tri.closeSubpath();
		painter.setPen(Qt::NoPen);
		painter.setBrush(down ? QColor(255, 226, 120) : QColor(225, 220, 245, 210));
		painter.drawPath(tri);
	}
}

/* ------------------------------------------------------------- edit mode */

void TouchControls::BuildEditPanel()
{
	m_panel = new QFrame(this);
	m_panel->setObjectName("TouchEditPanel");
	m_panel->setStyleSheet(
		"#TouchEditPanel { background: rgba(20, 45, 80, 235); border: 1px solid #9cc8f0; border-radius: 8px; }"
		"QLabel { color: #eaf3fc; } QPushButton { padding: 6px 12px; }");
	m_panel->setFixedWidth(440);

	m_panelTitle = new QLabel(tr("Tap a control, then drag it"), m_panel);
	m_panelTitle->setAlignment(Qt::AlignCenter);

	auto makeSlider = [this](int low, int high)
	{
		QSlider* slider = new QSlider(Qt::Horizontal, m_panel);

		slider->setRange(low, high);
		return (slider);
	};
	m_sizeSlider	= makeSlider(40, 250);
	m_opacitySlider = makeSlider(10, 100);
	m_globalSlider	= makeSlider(10, 100);

	connect(m_sizeSlider, &QSlider::valueChanged, this,
			[this](int v)
			{
				if (m_selected >= 0)
				{
					m_controls[m_selected].scale = v / 100.0;
					update();
				}
			});
	connect(m_opacitySlider, &QSlider::valueChanged, this,
			[this](int v)
			{
				if (m_selected >= 0)
				{
					m_controls[m_selected].opacity = v / 100.0;
					update();
				}
			});
	connect(m_globalSlider, &QSlider::valueChanged, this,
			[this](int v)
			{
				m_globalOpacity = v / 100.0;
				update();
			});
	for (QSlider* s : {m_sizeSlider, m_opacitySlider, m_globalSlider})
		connect(s, &QSlider::sliderReleased, this, [this]() { SaveLayout(); });

	QPushButton* resetOne = new QPushButton(tr("Reset this"), m_panel);
	QPushButton* resetAll = new QPushButton(tr("Reset all"), m_panel);
	QPushButton* done	  = new QPushButton(tr("Done"), m_panel);

	m_styleButton = new QPushButton(m_panel);
	connect(m_styleButton, &QPushButton::clicked, this,
			[this]()
			{
				m_joystick = !m_joystick;
				SettingsManager::Instance().SetValue("Touch/DirectionControl", m_joystick ? "joystick" : "dpad");
				m_stickId	  = -2;
				m_stickOffset = QPointF();
				SyncPanel();
				update();
			});

	connect(resetOne, &QPushButton::clicked, this,
			[this]()
			{
				if (m_selected < 0)
					return;
				Control& c = m_controls[m_selected];

				c.pos	  = c.defaultPos;
				c.scale	  = c.defaultScale;
				c.opacity = c.defaultOpacity;
				SyncPanel();
				SaveLayout();
				update();
			});
	connect(resetAll, &QPushButton::clicked, this, &TouchControls::ResetAll);
	connect(done, &QPushButton::clicked, this,
			[this]()
			{
				SaveLayout();
				SetEditMode(false);
				emit EditFinished();
			});

	QGridLayout* grid = nullptr;
	(void)grid;
	QVBoxLayout* layout = new QVBoxLayout(m_panel);
	auto row			= [layout, this](const QString& text, QSlider* slider)
	{
		QHBoxLayout* r = new QHBoxLayout();
		QLabel* l	   = new QLabel(text, m_panel);

		l->setFixedWidth(110);
		r->addWidget(l);
		r->addWidget(slider, 1);
		layout->addLayout(r);
	};
	layout->addWidget(m_panelTitle);
	row(tr("Size"), m_sizeSlider);
	row(tr("Opacity"), m_opacitySlider);
	row(tr("All controls"), m_globalSlider);

	QHBoxLayout* buttons = new QHBoxLayout();
	buttons->addWidget(m_styleButton);
	buttons->addWidget(resetOne);
	buttons->addWidget(resetAll);
	buttons->addStretch(1);
	buttons->addWidget(done);
	layout->addLayout(buttons);
	m_panel->adjustSize();
	m_panel->hide();
}

void TouchControls::SelectControl(int index)
{
	m_selected = index;
	SyncPanel();
}

void TouchControls::SyncPanel()
{
	const bool has = m_selected >= 0 && m_selected < m_controls.size();

	m_styleButton->setText(m_joystick ? tr("Use D-pad") : tr("Use joystick"));
	m_sizeSlider->setEnabled(has);
	m_opacitySlider->setEnabled(has);
	m_panelTitle->setText(has ? tr("Editing: %1").arg(m_controls[m_selected].id) : tr("Tap a control, then drag it"));
	{
		QSignalBlocker a(m_sizeSlider), b(m_opacitySlider), c(m_globalSlider);

		if (has)
		{
			m_sizeSlider->setValue(qRound(m_controls[m_selected].scale * 100));
			m_opacitySlider->setValue(qRound(m_controls[m_selected].opacity * 100));
		}
		m_globalSlider->setValue(qRound(m_globalOpacity * 100));
	}
}

void TouchControls::SetEditMode(bool edit)
{
	m_edit = edit;
	m_points.clear();
	m_mask	 = 0;
	m_dragId = -2;
	if (edit && m_selected < 0 && !m_controls.isEmpty())
		m_selected = 0;
	if (!edit)
		m_selected = -1;
	m_panel->setVisible(edit);
	m_panel->move((width() - m_panel->width()) / 2, 8);
	if (edit)
	{
		m_panel->raise();
		SyncPanel();
	}
	update();
}

void TouchControls::ResetAll()
{
	for (Control& c : m_controls)
	{
		c.pos	  = c.defaultPos;
		c.scale	  = c.defaultScale;
		c.opacity = c.defaultOpacity;
	}
	m_globalOpacity = 0.7;
	SyncPanel();
	SaveLayout();
	update();
}
