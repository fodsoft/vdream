// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "controller_view.h"
#include "input/key_names.h"

#include <QAction>
#include <QCoreApplication>
#include <QEvent>
#include <QFocusEvent>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QLineF>
#include <QPainter>
#include <QPolygonF>
#include <QPalette>
#include <QResizeEvent>

namespace
{
enum Group
{
	GroupLeft = 0,
	GroupRight,
	GroupTop,
	GroupBottom,
	GroupCount
};

const qreal kMargin = 10.0;
const qreal kGap	= 10.0;

bool IsDark(const QWidget* w)
{
	return w->palette().color(QPalette::Window).lightness() < 128;
}
} // namespace

ControllerView::ControllerView(QWidget* parent) : QWidget(parent)
{
	setMouseTracking(true);
	setFocusPolicy(Qt::StrongFocus);
	setMinimumSize(minimumSizeHint());
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QSize ControllerView::sizeHint() const
{
	return QSize(960, 600);
}

QSize ControllerView::minimumSizeHint() const
{
	return QSize(600, 400);
}

QString ControllerView::ImagePath(Console console)
{
	/* The V.Smile Baby picture is not drawn yet: its page shows a dash. */
	if (console == CONSOLE_VSMILEBABY)
		return QString();
	return QCoreApplication::applicationDirPath() + "/assets/img/controllers/" +
		   (console == CONSOLE_VFLASH ? "vflash.png" : "vsmile.png");
}

QString ControllerView::PadLabel(const QString& name)
{
	const QString n = name.trimmed().toLower();

	if (n.isEmpty())
		return QString();
	if (n == "a" || n == "b" || n == "x" || n == "y")
		return n.toUpper();
	if (n == "dpup")
		return QObject::tr("D-Pad Up");
	if (n == "dpdown")
		return QObject::tr("D-Pad Down");
	if (n == "dpleft")
		return QObject::tr("D-Pad Left");
	if (n == "dpright")
		return QObject::tr("D-Pad Right");
	if (n == "leftshoulder")
		return "L1";
	if (n == "rightshoulder")
		return "R1";
	if (n == "leftstick")
		return "L3";
	if (n == "rightstick")
		return "R3";
	if (n == "back")
		return QObject::tr("Select");
	if (n == "start")
		return QObject::tr("Start");
	if (n == "guide")
		return QObject::tr("Guide");
	return name;
}

void ControllerView::SetConsole(Console console, const QVector<Binding>& bindings)
{
	m_console  = console;
	m_bindings = bindings;
	m_hover	   = -1;
	m_capture  = -1;
	m_image	   = QPixmap(ImagePath(console));
	BuildSlots();
	Arrange();
	update();
}

void ControllerView::SetBinding(int index, const Binding& binding)
{
	if (index < 0 || index >= m_bindings.size())
		return;
	m_bindings[index] = binding;
	Arrange();
	update();
}

void ControllerView::SetDevice(Device device)
{
	m_device  = device;
	m_capture = -1;
	Arrange();
	update();
}

namespace
{
/* Where each button is in the picture, in pixels of that picture, and which side of it the
 * label goes on. Every group is listed in the order of its targets along the side it sits on
 * (top to bottom, or left to right) so the arrows never cross each other. */
struct Target
{
	const char* name;
	int group;
	double x, y;
};

/* vflash.png, 1156 x 665: the direction marks of the stick, the diamond of buttons, OK and
 * the three buttons on the top edge (? = Help, book = Menu, door = Exit). */
const Target kFlashTargets[] = {
	{"Up", GroupLeft, 230, 152},	   {"Left", GroupLeft, 105, 268},	  {"Down", GroupLeft, 217, 388},
	{"Yellow", GroupRight, 928, 190}, {"Green", GroupRight, 1010, 272}, {"Blue", GroupRight, 930, 355},
	{"Help", GroupTop, 440, 38},	   {"ABC", GroupTop, 586, 22},		  {"Exit", GroupTop, 725, 38},
	{"Right", GroupBottom, 397, 271}, {"Enter", GroupBottom, 580, 118},  {"Red", GroupBottom, 848, 274},
};
const QSizeF kFlashSize(1156, 665);

/* vsmile.png, 1129 x 690: the four edges of the stick's knob, the four lights, the OK pad and
 * the ?, door and ABC buttons. */
const Target kSmileTargets[] = {
	{"Red", GroupTop, 655, 98},		  {"Yellow", GroupTop, 788, 52}, {"Blue", GroupTop, 925, 62},
	{"Green", GroupTop, 1038, 118},	  {"Up", GroupLeft, 150, 52},	  {"Right", GroupLeft, 296, 150},
	{"Left", GroupLeft, 6, 185},	  {"Down", GroupLeft, 170, 303},  {"Enter", GroupRight, 900, 330},
	{"Help", GroupBottom, 570, 435},  {"Exit", GroupBottom, 615, 508}, {"ABC", GroupBottom, 775, 570},
};
const QSizeF kSmileSize(1129, 690);
} // namespace

void ControllerView::BuildSlots()
{
	QVector<bool> used(m_bindings.size(), false);

	m_slots.clear();
	if (m_console == CONSOLE_VSMILEBABY)
	{
		/* No picture yet, so no arrows: the buttons are listed by colour and then by name. */
		const QStringList top	 = {"Yellow", "Blue", "Orange", "Green", "Red"};
		const QStringList bottom = {"Cloud", "Ball", "Mode1", "Mode2", "Mode3", "Exit"};

		for (int g = 0; g < 2; g++)
			for (const QString& name : g == 0 ? top : bottom)
				for (int i = 0; i < m_bindings.size(); i++)
				{
					if (m_bindings[i].name != name || used[i])
						continue;
					Slot slot;

					slot.binding = i;
					slot.group	 = g == 0 ? GroupTop : GroupBottom;
					slot.target	 = QPointF(-1, -1);
					m_slots.append(slot);
					used[i] = true;
				}
	}
	else
	{
		const bool flash		= m_console == CONSOLE_VFLASH;
		const Target* targets	= flash ? kFlashTargets : kSmileTargets;
		const int targetCount	= flash ? int(sizeof(kFlashTargets) / sizeof(Target)) : int(sizeof(kSmileTargets) / sizeof(Target));
		const QSizeF size		= flash ? kFlashSize : kSmileSize;

		for (int g = 0; g < GroupCount; g++)
			for (int t = 0; t < targetCount; t++)
			{
				if (targets[t].group != g)
					continue;
				for (int i = 0; i < m_bindings.size(); i++)
				{
					if (m_bindings[i].name != targets[t].name || used[i])
						continue;
					Slot slot;

					slot.binding = i;
					slot.group	 = g;
					slot.target	 = QPointF(targets[t].x / size.width(), targets[t].y / size.height());
					m_slots.append(slot);
					used[i] = true;
				}
			}
	}
	/* A binding the picture has no button for still gets its place, without an arrow. */
	for (int i = 0; i < m_bindings.size(); i++)
	{
		if (used[i])
			continue;
		Slot slot;

		slot.binding = i;
		slot.group	 = GroupBottom;
		slot.target	 = QPointF(-1, -1);
		m_slots.append(slot);
	}
}

QString ControllerView::TextFor(const Binding& b) const
{
	QStringList parts;

	if (m_device == KeyboardMouse)
	{
		for (const QString& k : b.key)
			if (!k.trimmed().isEmpty())
				parts << k.trimmed();
		if (!b.mouse.trimmed().isEmpty())
			parts << tr("%1 click").arg(b.mouse.trimmed());
	}
	else
	{
		for (const QString& p : b.pad)
			if (!p.trimmed().isEmpty())
				parts << PadLabel(p);
	}
	return parts.join(" / ");
}

QString ControllerView::ToolTipFor(const Binding& b) const
{
	const QString text = TextFor(b);
	const QString hint = m_device == KeyboardMouse ? tr("Click, then press a key. Right click for more.")
												   : tr("Click to change");

	return QString("<b>%1</b><br>%2<br><i>%3</i>")
		.arg(b.Shown().toHtmlEscaped(), text.isEmpty() ? tr("Not assigned").toHtmlEscaped() : text.toHtmlEscaped(),
			 hint.toHtmlEscaped());
}

QColor ControllerView::ColorOf(const QString& name) const
{
	const QString n = name.toLower();

	if (n == "red")
		return QColor(226, 59, 59);
	if (n == "yellow")
		return QColor(242, 194, 48);
	if (n == "blue")
		return QColor(47, 111, 214);
	if (n == "green")
		return QColor(58, 168, 69);
	if (n == "orange")
		return QColor(242, 138, 30);
	return QColor();
}

void ControllerView::Arrange()
{
	const QFontMetricsF fm(font());
	const qreal labelH = fm.height() + 2;
	const qreal slotH  = labelH + fm.height() + 16;
	int count[GroupCount] = {0, 0, 0, 0};

	for (const Slot& s : m_slots)
		count[s.group]++;
	const qreal colW	= qBound<qreal>(120, width() * 0.17, 170);
	const qreal left	= kMargin + (count[GroupLeft] ? colW + kGap : 0);
	const qreal right	= width() - kMargin - (count[GroupRight] ? colW + kGap : 0);
	const qreal topY	= kMargin + (count[GroupTop] ? slotH + kGap : 0);
	const qreal bottomY = height() - kMargin - (count[GroupBottom] ? slotH + kGap : 0);
	const QRectF area(left, topY, qMax<qreal>(10, right - left), qMax<qreal>(10, bottomY - topY));

	if (m_image.isNull())
		m_imageRect = area;
	else
	{
		const QSizeF pic = QSizeF(m_image.size()) / m_image.devicePixelRatio();
		const qreal fit	 = qMin(qMin(area.width() / pic.width(), area.height() / pic.height()), 1.0);

		m_imageRect = QRectF(0, 0, pic.width() * fit, pic.height() * fit);
		m_imageRect.moveCenter(area.center());
	}
	int index[GroupCount] = {0, 0, 0, 0};

	for (Slot& s : m_slots)
	{
		const int g = s.group;
		const int i = index[g]++;
		const int n = count[g];

		if (g == GroupLeft || g == GroupRight)
		{
			const qreal total = n * slotH + (n - 1) * kGap;
			const qreal y	  = area.center().y() - total / 2 + i * (slotH + kGap);
			const qreal x	  = g == GroupLeft ? kMargin : width() - kMargin - colW;

			s.rect = QRectF(x, qMax(kMargin, y), colW, slotH);
		}
		else
		{
			const qreal w	  = qMin<qreal>(170, (width() - 2 * kMargin - (n - 1) * kGap) / n);
			const qreal total = n * w + (n - 1) * kGap;
			const qreal x	  = (width() - total) / 2 + i * (w + kGap);
			const qreal y	  = g == GroupTop ? kMargin : height() - kMargin - slotH;

			s.rect = QRectF(x, y, w, slotH);
		}
		s.text = TextFor(m_bindings[s.binding]);
	}
}

int ControllerView::SlotAt(const QPointF& pos) const
{
	for (int i = 0; i < m_slots.size(); i++)
		if (m_slots[i].rect.contains(pos))
			return i;
	return -1;
}

void ControllerView::StopCapture()
{
	if (m_capture < 0)
		return;
	m_capture = -1;
	update();
}

bool ControllerView::focusNextPrevChild(bool next)
{
	if (m_capture >= 0)
		return false;
	return QWidget::focusNextPrevChild(next);
}

void ControllerView::mouseMoveEvent(QMouseEvent* event)
{
	const int hit = SlotAt(event->position());

	if (hit == m_hover)
		return;
	m_hover = hit;
	setCursor(hit >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
	setToolTip(hit >= 0 ? ToolTipFor(m_bindings[m_slots[hit].binding]) : QString());
	update();
}

void ControllerView::mousePressEvent(QMouseEvent* event)
{
	const int hit = SlotAt(event->position());

	if (m_capture >= 0 && event->button() != Qt::LeftButton)
	{
		const QString name = KeyNames::MouseButtonName(static_cast<int>(event->button()));

		if (!name.isEmpty())
		{
			Binding b = m_bindings[m_slots[m_capture].binding];

			b.mouse = name;
			SetBinding(m_slots[m_capture].binding, b);
		}
		StopCapture();
		return;
	}
	if (hit < 0)
	{
		StopCapture();
		return;
	}
	const int index = m_slots[hit].binding;

	if (event->button() == Qt::RightButton)
	{
		StopCapture();
		QMenu menu(this);
		QAction* clear	  = menu.addAction(tr("Clear"));
		QAction* advanced = menu.addAction(tr("Advanced..."));
		QAction* chosen	  = menu.exec(event->globalPosition().toPoint());

		if (chosen == clear)
		{
			Binding b = m_bindings[index];

			if (m_device == KeyboardMouse)
			{
				b.key[0].clear();
				b.key[1].clear();
				b.mouse.clear();
			}
			else
			{
				b.pad[0].clear();
				b.pad[1].clear();
			}
			SetBinding(index, b);
		}
		else if (chosen == advanced)
			emit BindingActivated(index);
		return;
	}
	if (event->button() != Qt::LeftButton)
		return;
	if (m_device == KeyboardMouse)
	{
		m_capture = hit;
		setFocus();
		update();
	}
	else
		emit BindingActivated(index);
}

void ControllerView::keyPressEvent(QKeyEvent* event)
{
	if (m_capture < 0)
	{
		QWidget::keyPressEvent(event);
		return;
	}
	if (event->key() == Qt::Key_Escape)
	{
		StopCapture();
		return;
	}
	const QString name = KeyNames::FromEvent(event);

	if (name.isEmpty())
		return;
	const int index = m_slots[m_capture].binding;
	Binding b		= m_bindings[index];

	if (b.key[1] == name)
		b.key[1].clear();
	b.key[0] = name;
	m_capture = -1;
	SetBinding(index, b);
}

void ControllerView::resizeEvent(QResizeEvent* event)
{
	QWidget::resizeEvent(event);
	Arrange();
}

void ControllerView::leaveEvent(QEvent* event)
{
	m_hover = -1;
	update();
	QWidget::leaveEvent(event);
}

void ControllerView::focusOutEvent(QFocusEvent* event)
{
	StopCapture();
	QWidget::focusOutEvent(event);
}

void ControllerView::changeEvent(QEvent* event)
{
	if (event->type() == QEvent::PaletteChange || event->type() == QEvent::FontChange)
	{
		Arrange();
		update();
	}
	QWidget::changeEvent(event);
}

void ControllerView::DrawSlot(QPainter& p, const Slot& slot, bool hot, bool capturing) const
{
	const Binding& b	= m_bindings[slot.binding];
	const QFontMetricsF fm(font());
	const qreal labelH	= fm.height() + 2;
	const QColor accent = palette().color(QPalette::Highlight);
	const QColor tag	= ColorOf(b.name);
	const bool dark		= IsDark(this);
	const QRectF card	= slot.rect.adjusted(1, 1, -1, -1);
	const QRectF chip	= QRectF(card.left() + 8, card.top() + labelH + 6, card.width() - 16, card.height() - labelH - 14);

	QColor fill = palette().color(QPalette::Base);

	if (hot || capturing)
		fill = dark ? fill.lighter(125) : fill.darker(103);
	p.setBrush(fill);
	p.setPen(QPen(capturing ? accent : hot ? accent.lighter(115) : palette().color(QPalette::Mid), capturing ? 2.0 : 1.0));
	p.drawRoundedRect(card, 9, 9);

	p.save();
	p.setClipRect(card);
	if (tag.isValid())
	{
		p.setPen(Qt::NoPen);
		p.setBrush(tag);
		p.drawRect(QRectF(card.left(), card.top(), 4, card.height()));
	}
	p.restore();

	QFont bold = font();

	bold.setBold(true);
	p.setFont(bold);
	p.setPen(palette().color(QPalette::WindowText));
	p.drawText(QRectF(card.left() + 10, card.top() + 4, card.width() - 20, labelH), Qt::AlignVCenter | Qt::AlignLeft, b.Shown());
	p.setFont(font());

	const bool assigned = !slot.text.isEmpty();
	const QString shown = capturing	  ? tr("Press a key...")
						  : assigned ? fm.elidedText(slot.text, Qt::ElideRight, chip.width() - 14)
									 : QString::fromUtf8("\xE2\x80\x94");
	QColor chipFill		= palette().color(QPalette::Window);

	chipFill = dark ? chipFill.lighter(115) : chipFill.darker(104);
	p.setPen(Qt::NoPen);
	p.setBrush(capturing ? QColor(accent.red(), accent.green(), accent.blue(), 40) : chipFill);
	p.drawRoundedRect(chip, 6, 6);
	p.setPen(capturing	? accent
			 : assigned ? palette().color(QPalette::Text)
						: palette().color(QPalette::Disabled, QPalette::Text));
	p.drawText(chip.adjusted(6, 0, -6, 0), Qt::AlignCenter, shown);
}

QPointF ControllerView::TargetOnScreen(const Slot& slot) const
{
	return QPointF(m_imageRect.left() + slot.target.x() * m_imageRect.width(),
				   m_imageRect.top() + slot.target.y() * m_imageRect.height());
}

/* The middle of the edge of the label that faces the picture. */
QPointF ControllerView::ArrowStart(const Slot& slot) const
{
	switch (slot.group)
	{
	case GroupLeft:
		return QPointF(slot.rect.right(), slot.rect.center().y());
	case GroupRight:
		return QPointF(slot.rect.left(), slot.rect.center().y());
	case GroupTop:
		return QPointF(slot.rect.center().x(), slot.rect.bottom());
	default:
		return QPointF(slot.rect.center().x(), slot.rect.top());
	}
}

void ControllerView::DrawArrow(QPainter& p, const Slot& slot, bool hot, bool capturing) const
{
	if (slot.target.x() < 0 || m_image.isNull())
		return;
	const QPointF from	= ArrowStart(slot);
	const QPointF to	= TargetOnScreen(slot);
	const QLineF line(from, to);

	if (line.length() < 4)
		return;
	const bool lit		= hot || capturing;
	const QColor core	= lit ? palette().color(QPalette::Highlight).lighter(125) : QColor(255, 255, 255, 235);
	const QColor halo	= QColor(0, 0, 0, lit ? 150 : 120);
	const qreal head	= lit ? 11.0 : 9.0;
	const QPointF dir	= (to - from) / line.length();
	const QPointF side(-dir.y(), dir.x());
	const QPointF base	= to - dir * head;
	const QPolygonF tip({to, base + side * head * 0.45, base - side * head * 0.45});

	p.save();
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(halo, lit ? 5.0 : 4.0, Qt::SolidLine, Qt::RoundCap));
	p.drawLine(from, base);
	p.setPen(QPen(core, lit ? 2.6 : 1.8, Qt::SolidLine, Qt::RoundCap));
	p.drawLine(from, base);
	p.setPen(QPen(halo, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(core);
	p.drawPolygon(tip);
	p.restore();
}

void ControllerView::paintEvent(QPaintEvent*)
{
	QPainter p(this);

	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	if (!m_image.isNull())
		p.drawPixmap(m_imageRect, m_image, QRectF(m_image.rect()));
	else
	{
		/* No picture for this system yet */
		QFont big = font();

		big.setPixelSize(qRound(qMin(m_imageRect.width(), m_imageRect.height()) * 0.3));
		p.setFont(big);
		p.setPen(palette().color(QPalette::Disabled, QPalette::Text));
		p.drawText(m_imageRect, Qt::AlignCenter, QString::fromUtf8("\xE2\x80\x93"));
		p.setFont(font());
	}
	/* The arrows of the labels under the pointer or being captured go last, over the others */
	for (int i = 0; i < m_slots.size(); i++)
		if (i != m_hover && i != m_capture)
			DrawArrow(p, m_slots[i], false, false);
	for (int i = 0; i < m_slots.size(); i++)
		if (i == m_hover || i == m_capture)
			DrawArrow(p, m_slots[i], true, i == m_capture);
	for (int i = 0; i < m_slots.size(); i++)
		DrawSlot(p, m_slots[i], i == m_hover, i == m_capture);
}
