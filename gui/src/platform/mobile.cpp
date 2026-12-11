// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "mobile.h"
#include "dialogs.h"
#include "theme/theme_manager.h"
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAbstractSlider>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QPointer>
#include <QScrollBar>
#include <QSplitter>
#include <QTimer>
#include <QApplication>
#include <QAbstractButton>
#include <QCheckBox>
#include <QTabBar>
#include <QColorDialog>
#include <QDialog>
#include <QErrorMessage>
#include <QFileDialog>
#include <QFontDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QProgressDialog>
#include <QComboBox>
#include <QFontMetrics>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QStandardPaths>
#include <QScrollArea>
#include <QTransform>
#include <QVBoxLayout>
#include <QRadioButton>
#include <QDir>
#include <QFile>
#include <QFormLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QStyleFactory>
#include <QWidget>
#include <cmath>
#ifdef Q_OS_ANDROID
#	include <QJniEnvironment>
#	include <QJniObject>
#endif

namespace Mobile
{
namespace
{
constexpr qreal kPi = 3.14159265358979323846;

/*
 * Dragging the finger scrolls whatever list or page is under it.
 *
 * This replaces QScroller on purpose: its mouse mode holds the press back until it knows what the gesture is,
 * which on a phone loses taps, and its overshoot moves the viewport past its edges, which leaves stale pixels
 * behind on Android's surface (the "mirror" trail). Here the press goes through untouched, so a tap is a tap;
 * only when the finger travels is the press cancelled and the scroll bars moved by hand.
 *
 * One filter on the application serves every scroll area that was marked with Touch(), whatever is inside it.
 */
class TouchScroller : public QObject
{
  public:
	static TouchScroller& Instance()
	{
		static TouchScroller* scroller = new TouchScroller(qApp);

		return (*scroller);
	}

	void Mark(QAbstractScrollArea* area) { area->setProperty("vdTouch", true); }

	bool eventFilter(QObject* watched, QEvent* event) override
	{
		const QEvent::Type type = event->type();

		if (m_sending || !watched->isWidgetType() ||
			(type != QEvent::MouseButtonPress && type != QEvent::MouseMove && type != QEvent::MouseButtonRelease))
			return (false);

		QMouseEvent* mouse = static_cast<QMouseEvent*>(event);
		QWidget* widget	   = static_cast<QWidget*>(watched);

		if (type == QEvent::MouseButtonPress)
			return (Press(widget, mouse));
		if (type == QEvent::MouseMove)
			return (Move(mouse));
		return (Release(mouse));
	}

  private:
	explicit TouchScroller(QObject* parent) : QObject(parent)
	{
		m_fling.setInterval(16);
		connect(&m_fling, &QTimer::timeout, this, [this]() { Step(); });
		qApp->installEventFilter(this);
	}

	/* The scroll areas, innermost first, whose viewport holds the widget. */
	static QList<QPointer<QAbstractScrollArea>> AreasOf(QWidget* widget)
	{
		QList<QPointer<QAbstractScrollArea>> areas;

		for (QWidget* w = widget; w; w = w->parentWidget())
		{
			auto* area = qobject_cast<QAbstractScrollArea*>(w->parentWidget());

			if (area && area->viewport() == w && area->property("vdTouch").toBool())
				areas.append(area);
			if (w->isWindow())
				break;
		}
		return (areas);
	}

	static bool Scrolls(QAbstractScrollArea* area, bool horizontal)
	{
		const QScrollBar* bar = horizontal ? area->horizontalScrollBar() : area->verticalScrollBar();

		return (bar && bar->maximum() > bar->minimum());
	}

	bool Press(QWidget* widget, QMouseEvent* mouse)
	{
		if (mouse->button() != Qt::LeftButton)
			return (false);
		/* the same press is offered again to each parent, after a child ignored it */
		if (m_target && !m_drag && mouse->globalPosition().toPoint() == m_press)
			return (false);

		/* a touch that lands on a flying list only stops it */
		m_swallow = m_fling.isActive();
		m_fling.stop();
		m_target.clear();
		m_deferred = false;
		m_drag	   = false;

		/* a slider is dragged by the finger itself, so it is never the page that moves */
		for (QWidget* w = widget; w; w = w->parentWidget())
			if (qobject_cast<QAbstractSlider*>(w))
				return (false);

		/* A combo box opens a popup window on the press, which Android places and routes touches to badly, and
		 * which would open on every scroll that starts over it. Instead a tap opens a sheet (see Replay). */
		QComboBox* combo = nullptr;

		if (!m_swallow)
			for (QWidget* w = widget; w && !w->isWindow(); w = w->parentWidget())
				if (auto* found = qobject_cast<QComboBox*>(w))
				{
					if (found->isEnabled() && !found->isEditable())
						combo = found;
					break;
				}

		m_areas = AreasOf(widget);
		if (m_areas.isEmpty() && !combo)
			return (false);

		m_target = widget;
		m_press = m_last = mouse->globalPosition().toPoint();
		m_clock.start();
		m_lastTime = 0;
		m_speed	   = 0;

		if (combo)
		{
			m_deferred	  = true;
			m_deferWidget = combo;
			return (true);
		}
		return (m_swallow);
	}

	bool Move(QMouseEvent* mouse)
	{
		if (!m_target || !(mouse->buttons() & Qt::LeftButton))
			return (false);

		const QPoint now	= mouse->globalPosition().toPoint();
		const QPoint total = now - m_press;

		if (!m_drag)
		{
			if (total.manhattanLength() < kSlop)
				return (m_swallow || m_deferred);

			const bool horizontal = qAbs(total.x()) > qAbs(total.y());

			m_area.clear();
			for (const bool axis : {horizontal, !horizontal})
			{
				for (const auto& area : m_areas)
					if (area && Scrolls(area, axis))
					{
						m_area	   = area;
						m_horizontal = axis;
						break;
					}
				if (m_area)
					break;
			}
			if (!m_area)
			{
				/* nothing here scrolls: leave the press to the widget */
				const bool held = m_swallow || m_deferred;

				if (m_deferred)
					Replay(false);
				m_target.clear();
				return (held);
			}

			m_drag = true;
			CancelPress();
			m_last = now;
			return (true);
		}

		const qint64 time = m_clock.elapsed();
		const QPoint step = now - m_last;
		const int amount  = m_horizontal ? step.x() : step.y();

		if (time > m_lastTime && amount != 0)
		{
			const qreal speed = amount * 1000.0 / qreal(time - m_lastTime);

			m_speed = m_speed * 0.4 + speed * 0.6;
		}
		m_lastTime = time;
		m_last	   = now;
		Scroll(-amount);
		return (true);
	}

	bool Release(QMouseEvent* mouse)
	{
		if (!m_target || mouse->button() != Qt::LeftButton)
			return (false);

		const bool dragged	= m_drag;
		const bool swallow	= m_swallow;
		const bool deferred = m_deferred;

		m_drag	   = false;
		m_swallow  = false;
		m_deferred = false;
		m_target.clear();

		if (dragged)
		{
			/* a finger that waited before lifting is not throwing the list */
			if (m_clock.elapsed() - m_lastTime > 90)
				m_speed = 0;
			if (qAbs(m_speed) > 150 && m_area)
			{
				m_flingSpeed = -m_speed;
				m_remainder	 = 0;
				m_flingClock.start();
				m_fling.start();
			}
			return (true);
		}
		if (deferred)
		{
			Replay(true);
			return (true);
		}
		return (swallow);
	}

	/* The press already reached the widget under the finger: tell it the touch went elsewhere. */
	void CancelPress()
	{
		if (m_swallow || m_deferred || !m_target)
			return;

		QMouseEvent release(QEvent::MouseButtonRelease, QPointF(-10000, -10000), QPointF(-10000, -10000),
							Qt::LeftButton, Qt::NoButton, Qt::NoModifier);

		m_sending = true;
		QCoreApplication::sendEvent(m_target, &release);
		m_sending = false;
		if (auto* view = qobject_cast<QAbstractItemView*>(m_area.data()))
			view->clearSelection();
	}

	/* The combo box press that was held back: a tap shows its entries in a sheet, a scroll drops it. */
	void Replay(bool tapped)
	{
		QComboBox* combo = qobject_cast<QComboBox*>(m_deferWidget.data());

		m_deferWidget.clear();
		if (!tapped || !combo)
			return;

		QList<SheetItem> items;
		const QPointer<QComboBox> guard(combo);

		for (int i = 0; i < combo->count(); i++)
		{
			const bool current = i == combo->currentIndex();
			QIcon icon		   = combo->itemIcon(i);

			if (icon.isNull() && current)
				icon = Icon(Glyph::Check, Palette().accent);
			items.append({icon, combo->itemText(i),
						  [guard, i]()
						  {
							  if (!guard)
								  return;
							  guard->setCurrentIndex(i);
							  QMetaObject::invokeMethod(guard.data(), "activated", Qt::DirectConnection, Q_ARG(int, i));
						  },
						  true, false});
		}
		Sheet(combo, QString(), items);
	}

	void Scroll(int amount)
	{
		if (!m_area)
			return;
		QScrollBar* bar = m_horizontal ? m_area->horizontalScrollBar() : m_area->verticalScrollBar();

		if (bar)
			bar->setValue(bar->value() + amount);
	}

	void Step()
	{
		if (!m_area)
		{
			m_fling.stop();
			return;
		}

		const qreal dt = qMin<qint64>(m_flingClock.restart(), 50) / 1000.0;
		QScrollBar* bar = m_horizontal ? m_area->horizontalScrollBar() : m_area->verticalScrollBar();

		m_remainder += m_flingSpeed * dt;
		m_flingSpeed *= std::pow(0.08, dt);

		const int whole = int(m_remainder);

		m_remainder -= whole;
		if (whole != 0)
		{
			const int before = bar->value();

			bar->setValue(before + whole);
			/* the end of the list stops it dead */
			if (bar->value() == before)
				m_flingSpeed = 0;
		}
		if (qAbs(m_flingSpeed) < 40)
			m_fling.stop();
	}

	static constexpr int kSlop = 14;

	QTimer m_fling;
	QElapsedTimer m_clock;
	QElapsedTimer m_flingClock;
	QList<QPointer<QAbstractScrollArea>> m_areas;
	QPointer<QAbstractScrollArea> m_area;
	QPointer<QWidget> m_target;
	QPointer<QWidget> m_deferWidget;
	QPoint m_press, m_last;
	qint64 m_lastTime	 = 0;
	qreal m_speed		 = 0;
	qreal m_flingSpeed	 = 0;
	qreal m_remainder	 = 0;
	bool m_drag			 = false;
	bool m_horizontal	 = false;
	bool m_swallow		 = false;
	bool m_deferred		 = false;
	bool m_sending		 = false;
};

/*
 * A check box cannot wrap its text, and the desktop's labels are long. The text is cut into lines that fit
 * the width of the dialog (a line break in the text of a button is honoured by its size hint), again whenever
 * the dialog changes size, for example when the phone is turned.
 */
class Rewrap : public QObject
{
  public:
	explicit Rewrap(QWidget* root) : QObject(root), m_root(root)
	{
		root->installEventFilter(this);
		Schedule();
	}

	bool eventFilter(QObject* watched, QEvent* event) override
	{
		if (watched == m_root && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
		{
			m_passes = 0;
			Schedule();
		}
		return (false);
	}

  private:
	static QString Wrapped(const QString& text, const QFontMetrics& metrics, int width)
	{
		QString out, line;

		for (const QString& word : text.split(QLatin1Char(' ')))
		{
			const QString joined = line.isEmpty() ? word : line + QLatin1Char(' ') + word;

			if (!line.isEmpty() && metrics.horizontalAdvance(joined) > width)
			{
				out += line + QLatin1Char('\n');
				line = word;
			}
			else
				line = joined;
		}
		return (out + line);
	}

	void Hook()
	{
		for (QTabBar* bar : m_root->findChildren<QTabBar*>())
		{
			if (bar->property("vdHooked").toBool())
				continue;
			bar->setProperty("vdHooked", true);
			connect(bar, &QTabBar::currentChanged, this,
					[this]()
					{
						m_passes = 0;
						Schedule();
					});
		}
	}

	void Schedule()
	{
		Hook();
		if (m_pending)
			return;
		m_pending = true;
		QTimer::singleShot(0, this,
						   [this]()
						   {
							   m_pending = false;
							   /* the widths a label has depend on the texts above it: settle in a few passes */
							   if (Run() && ++m_passes < 4)
								   Schedule();
							   else if (!m_late)
							   {
								   /* the pages are fitted a moment after they are shown: look once more when they have settled */
								   m_late = true;
								   QTimer::singleShot(150, this,
													  [this]()
													  {
														  m_late = false;
														  if (Run())
														  {
															  m_passes = 0;
															  Schedule();
														  }
													  });
							   }
						   });
	}

	bool Run()
	{
		bool changed = false;

		for (QAbstractButton* button : m_root->findChildren<QAbstractButton*>())
		{
			if (!qobject_cast<QCheckBox*>(button) && !qobject_cast<QRadioButton*>(button))
				continue;

			QString full = button->property("vdText").toString();

			if (full.isEmpty())
			{
				full = button->text();
				button->setProperty("vdText", full);
			}

			/* the box, the gap after it and a margin on the right */
			QWidget* limit = m_root;

			for (QWidget* up = button->parentWidget(); up && up != m_root; up = up->parentWidget())
			{
				if (auto* area = qobject_cast<QScrollArea*>(up))
				{
					limit = area->viewport();
					break;
				}
			}

			const int left	   = button->mapTo(limit, QPoint(0, 0)).x();
			const int width	   = qMax(120, limit->width() - left - 22 - 12 - 40);
			const QString text = Wrapped(full, button->fontMetrics(), width);

			if (text != button->text())
			{
				button->setText(text);
				changed = true;
			}
		}

		/* A page of a QStackedWidget is sized for the text on one line: a label that wraps on a narrow screen would grow
		 * over what is below it. Giving it the height its wrapped text needs makes the page ask for the room. */
		for (QLabel* label : m_root->findChildren<QLabel*>())
		{
			if (!label->wordWrap() || label->text().isEmpty() || label->width() < 40)
				continue;

			/* a text does not need more room than its lines: spare height goes to what is next to it */
			QSizePolicy policy = label->sizePolicy();

			if (policy.verticalPolicy() == QSizePolicy::Preferred)
			{
				policy.setVerticalPolicy(QSizePolicy::Maximum);
				label->setSizePolicy(policy);
			}

			const int height = label->heightForWidth(label->width());

			if (height > 0 && label->minimumHeight() != height)
			{
				label->setMinimumHeight(height);
				changed = true;
			}
		}
		return (changed);
	}

	QWidget* m_root;
	bool m_pending = false;
	bool m_late	   = false;
	int m_passes   = 0;
};

/* Every dialog of the program was drawn for a desktop: when one is shown it is given the whole screen and the
 * fix-ups of Adapt(). The small ones the system already sizes (messages, questions, progress) are left alone. */
class DialogFixer : public QObject
{
  public:
	static void Install()
	{
		static DialogFixer* fixer = new DialogFixer(qApp);

		Q_UNUSED(fixer);
	}

	bool eventFilter(QObject* watched, QEvent* event) override
	{
		if (event->type() != QEvent::Show)
			return (false);

		auto* dialog = qobject_cast<QDialog*>(watched);

		if (!dialog || !dialog->isWindow() || dialog->property("vdAdapted").toBool() || qobject_cast<QMessageBox*>(dialog) ||
			qobject_cast<QInputDialog*>(dialog) || qobject_cast<QProgressDialog*>(dialog) ||
			qobject_cast<QFileDialog*>(dialog) || qobject_cast<QColorDialog*>(dialog) ||
			qobject_cast<QFontDialog*>(dialog) || qobject_cast<QErrorMessage*>(dialog))
			return (false);

		Adapt(dialog);
		dialog->setWindowState(Qt::WindowMaximized);
		return (false);
	}

  private:
	explicit DialogFixer(QObject* parent) : QObject(parent) { qApp->installEventFilter(this); }
};

/* The window dimmed by nothing and covered at the bottom by the panel: see Sheet(). */
class SheetOverlay : public QWidget
{
  public:
	SheetOverlay(QWidget* window, const QString& title, const QList<SheetItem>& items) : QWidget(window), m_window(window)
	{
		setFocusPolicy(Qt::StrongFocus);

		m_panel = new QWidget(this);
		m_panel->setObjectName("SheetPanel");
		m_panel->setAttribute(Qt::WA_StyledBackground, true);

		QVBoxLayout* outer = new QVBoxLayout(m_panel);

		outer->setContentsMargins(0, 8, 0, 8);
		outer->setSpacing(0);
		if (!title.isEmpty())
		{
			m_title = new QLabel(title, m_panel);
			m_title->setObjectName("SheetTitle");
			outer->addWidget(m_title);
		}

		QScrollArea* scroll = new QScrollArea(m_panel);
		m_body				= new QWidget();
		QVBoxLayout* rows	= new QVBoxLayout(m_body);

		scroll->setObjectName("SheetScroll");
		scroll->setFrameShape(QFrame::NoFrame);
		scroll->setWidgetResizable(true);
		m_body->setObjectName("SheetBody");
		m_body->setAttribute(Qt::WA_StyledBackground, true);
		rows->setContentsMargins(0, 0, 0, 0);
		rows->setSpacing(0);

		for (const SheetItem& item : items)
		{
			if (item.separator)
			{
				QFrame* line = new QFrame(m_body);

				line->setObjectName("SheetLine");
				line->setFixedHeight(1);
				rows->addWidget(line);
			}

			QPushButton* row = new QPushButton(item.icon, item.text, m_body);
			const auto action = item.action;

			row->setObjectName("SheetRow");
			row->setIconSize(QSize(24, 24));
			row->setEnabled(item.enabled);
			connect(row, &QPushButton::clicked, this,
					[this, action]()
					{
						QWidget* window = m_window;

						Close();
						/* once the sheet is gone: the action may open a dialog of its own */
						if (action && window)
							QTimer::singleShot(0, window, action);
					});
			rows->addWidget(row);
		}
		/* the rows are the content of the scroll area: without this the sheet showed an empty panel */
		scroll->setWidget(m_body);
		outer->addWidget(scroll, 1);
		Touch(scroll);

		window->installEventFilter(this);
		Dialogs::RegisterLayer(this, [this]() { Close(); });
		Relayout();
		show();
		raise();
		setFocus();
	}

	bool eventFilter(QObject* watched, QEvent* event) override
	{
		if (watched == m_window && (event->type() == QEvent::Resize || event->type() == QEvent::ContentsRectChange))
			Relayout();
		return (false);
	}

  protected:
	void mousePressEvent(QMouseEvent* event) override
	{
		/* a tap on the dimmed part closes the sheet, a tap on the sheet itself is for its rows */
		if (!m_panel->geometry().contains(event->pos()))
			Close();
		event->accept();
	}

	void paintEvent(QPaintEvent*) override
	{
		QPainter painter(this);

		painter.fillRect(rect(), QColor(0, 0, 0, 120));
	}

	void keyPressEvent(QKeyEvent* event) override
	{
		if (event->key() == Qt::Key_Back || event->key() == Qt::Key_Escape)
			Close();
		else
			QWidget::keyPressEvent(event);
	}

  private:
	void Close()
	{
		if (m_closed)
			return;
		m_closed = true;
		hide();
		deleteLater();
	}

	void Relayout()
	{
		setGeometry(m_window->contentsRect());

		const int width = qMin(this->width(), 640);
		const int rows	= m_body->sizeHint().height();
		const int title = m_title ? m_title->sizeHint().height() : 0;
		const int fit	= rows + title + 16;
		const int high	= qMin(fit, int(this->height() * 0.82));

		m_panel->setGeometry((this->width() - width) / 2, this->height() - high, width, high);
	}

	QWidget* m_window;
	QWidget* m_panel = nullptr;
	QWidget* m_body	 = nullptr;
	QLabel* m_title	 = nullptr;
	bool m_closed	 = false;
};
}

Colors Palette()
{
	Colors c;

	/* V.Dream's own blues; the bar on top keeps the colour of the surfaces */
	if (ThemeManager::IsDark())
	{
		c.bg		 = QColor("#101418");
		c.surface	 = QColor("#1B2128");
		c.raised	 = QColor("#27303A");
		c.text		 = QColor("#ECEFF3");
		c.muted		 = QColor("#9AA4B0");
		c.accent	 = QColor("#4DA3FF");
		c.accentText = QColor("#06121F");
		c.outline	 = QColor("#323C47");
	}
	else
	{
		c.bg		 = QColor("#F3F5F8");
		c.surface	 = QColor("#FFFFFF");
		c.raised	 = QColor("#E8ECF1");
		c.text		 = QColor("#14181D");
		c.muted		 = QColor("#5C6773");
		c.accent	 = QColor("#0066D6");
		c.accentText = QColor("#FFFFFF");
		c.outline	 = QColor("#D3D9E1");
	}
	c.header	 = c.surface;
	c.headerText = c.text;
	return (c);
}

QIcon HeaderIcon(Glyph glyph, int size)
{
	return (Icon(glyph, Palette().headerText, size));
}

/* Every glyph is drawn on a 24 x 24 grid. */
QIcon Icon(Glyph glyph, const QColor& color, int size)
{
	const int ratio = 3;
	QPixmap pixmap(size * ratio, size * ratio);

	pixmap.setDevicePixelRatio(ratio);
	pixmap.fill(Qt::transparent);

	QPainter p(&pixmap);

	p.setRenderHint(QPainter::Antialiasing);
	p.scale(size / 24.0, size / 24.0);
	p.setPen(QPen(color, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(Qt::NoBrush);

	switch (glyph)
	{
		case Glyph::Add:
			p.drawLine(QPointF(12, 5), QPointF(12, 19));
			p.drawLine(QPointF(5, 12), QPointF(19, 12));
			break;
		case Glyph::More:
			p.setPen(Qt::NoPen);
			p.setBrush(color);
			for (const qreal y : {5.0, 12.0, 19.0})
				p.drawEllipse(QPointF(12, y), 1.9, 1.9);
			break;
		case Glyph::Settings:
		{
			QPainterPath gear;

			for (int i = 0; i < 8; i++)
			{
				const qreal a = i * kPi / 4;
				const qreal d[4][2] = {{-0.23, 6.8}, {-0.15, 9.4}, {0.15, 9.4}, {0.23, 6.8}};

				for (int k = 0; k < 4; k++)
				{
					const QPointF point(12 + d[k][1] * std::cos(a + d[k][0]), 12 + d[k][1] * std::sin(a + d[k][0]));

					if (i == 0 && k == 0)
						gear.moveTo(point);
					else
						gear.lineTo(point);
				}
			}
			gear.closeSubpath();
			gear.addEllipse(QPointF(12, 12), 3.2, 3.2);
			gear.setFillRule(Qt::OddEvenFill);
			p.setPen(Qt::NoPen);
			p.setBrush(color);
			p.drawPath(gear);
			break;
		}
		case Glyph::Search:
			p.drawEllipse(QPointF(10.5, 10.5), 5.5, 5.5);
			p.drawLine(QPointF(14.6, 14.6), QPointF(19.5, 19.5));
			break;
		case Glyph::Back:
			p.drawLine(QPointF(19, 12), QPointF(5, 12));
			p.drawPolyline(QPolygonF(QList<QPointF>{QPointF(11, 6), QPointF(5, 12), QPointF(11, 18)}));
			break;
		case Glyph::Up:
			p.drawLine(QPointF(12, 19), QPointF(12, 5));
			p.drawPolyline(QPolygonF(QList<QPointF>{QPointF(6, 11), QPointF(12, 5), QPointF(18, 11)}));
			break;
		case Glyph::List:
			for (const qreal y : {7.0, 12.0, 17.0})
				p.drawLine(QPointF(9, y), QPointF(20, y));
			p.setPen(Qt::NoPen);
			p.setBrush(color);
			for (const qreal y : {7.0, 12.0, 17.0})
				p.drawEllipse(QPointF(4.8, y), 1.3, 1.3);
			break;
		case Glyph::Grid:
			p.setPen(Qt::NoPen);
			p.setBrush(color);
			for (const qreal x : {4.0, 13.5})
				for (const qreal y : {4.0, 13.5})
					p.drawRoundedRect(QRectF(x, y, 6.5, 6.5), 1.6, 1.6);
			break;
		case Glyph::Refresh:
			p.drawArc(QRectF(5, 5, 14, 14), 50 * 16, 270 * 16);
			p.setPen(Qt::NoPen);
			p.setBrush(color);
			p.drawPolygon(QPolygonF(QList<QPointF>{QPointF(20.5, 3.5), QPointF(20.5, 10.5), QPointF(13.5, 10.5)}));
			break;
		case Glyph::Folder:
		{
			QPainterPath folder;

			folder.moveTo(3, 18.5);
			folder.lineTo(3, 5.5);
			folder.lineTo(9.5, 5.5);
			folder.lineTo(11.5, 8);
			folder.lineTo(21, 8);
			folder.lineTo(21, 18.5);
			folder.closeSubpath();
			p.drawPath(folder);
			break;
		}
		case Glyph::File:
		{
			QPainterPath file;

			file.moveTo(6, 3);
			file.lineTo(14, 3);
			file.lineTo(19, 8);
			file.lineTo(19, 21);
			file.lineTo(6, 21);
			file.closeSubpath();
			p.drawPath(file);
			p.drawPolyline(QPolygonF(QList<QPointF>{QPointF(14, 3), QPointF(14, 8), QPointF(19, 8)}));
			break;
		}
		case Glyph::Close:
			p.drawLine(QPointF(6, 6), QPointF(18, 18));
			p.drawLine(QPointF(18, 6), QPointF(6, 18));
			break;
		case Glyph::Check:
			p.drawPolyline(QPolygonF(QList<QPointF>{QPointF(5, 12.5), QPointF(10, 17.5), QPointF(19, 7)}));
			break;
		case Glyph::Chevron:
			p.drawPolyline(QPolygonF(QList<QPointF>{QPointF(9, 6), QPointF(15, 12), QPointF(9, 18)}));
			break;
	}
	p.end();
	return (QIcon(pixmap));
}

QIcon Icon(Glyph glyph, int size)
{
	return (Icon(glyph, Palette().text, size));
}

QString Stylesheet()
{
	QFile file(QStringLiteral(":/theme/theme_mobile.qss"));
	QString text;

	if (file.open(QIODevice::ReadOnly | QIODevice::Text))
		text = QString::fromUtf8(file.readAll());

	const Colors c = Palette();

	text.replace(QStringLiteral("@bg@"), c.bg.name());
	text.replace(QStringLiteral("@surface@"), c.surface.name());
	text.replace(QStringLiteral("@raised@"), c.raised.name());
	text.replace(QStringLiteral("@text@"), c.text.name());
	text.replace(QStringLiteral("@muted@"), c.muted.name());
	text.replace(QStringLiteral("@accentText@"), c.accentText.name());
	text.replace(QStringLiteral("@accent@"), c.accent.name());
	text.replace(QStringLiteral("@outline@"), c.outline.name());
	text.replace(QStringLiteral("@headerText@"), c.headerText.name());
	text.replace(QStringLiteral("@header@"), c.header.name());

	/* the tick of a checked box: a style sheet can only show an image from a file, so it is drawn once into the cache */
	const QString folder = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/ui");
	const QString tick	 = folder + QStringLiteral("/check_%1.png").arg(c.accentText.name().mid(1));

	if (!QFile::exists(tick) && QDir().mkpath(folder))
		Icon(Glyph::Check, c.accentText, 44).pixmap(44, 44).save(tick, "PNG");
	text.replace(QStringLiteral("@check@"), tick);

	/* the arrow of a combo box: the chevron turned to point down, drawn once into the cache as well */
	const QString arrow = folder + QStringLiteral("/down_%1.png").arg(c.muted.name().mid(1));

	if (!QFile::exists(arrow) && QDir().mkpath(folder))
	{
		const QPixmap chevron = Icon(Glyph::Chevron, c.muted, 44).pixmap(44, 44);

		chevron.transformed(QTransform().rotate(90), Qt::SmoothTransformation).save(arrow, "PNG");
	}
	text.replace(QStringLiteral("@down@"), arrow);
	return (text);
}

void ApplyAppStyle()
{
	static bool styled = false;

	if (!styled)
	{
		styled = true;
		if (QStyle* fusion = QStyleFactory::create(QStringLiteral("Fusion")))
			QApplication::setStyle(fusion);
		DialogFixer::Install();
	}

	const Colors c = Palette();
	QPalette palette;

	palette.setColor(QPalette::Window, c.bg);
	palette.setColor(QPalette::WindowText, c.text);
	palette.setColor(QPalette::Base, c.surface);
	palette.setColor(QPalette::AlternateBase, c.raised);
	palette.setColor(QPalette::Text, c.text);
	palette.setColor(QPalette::Button, c.raised);
	palette.setColor(QPalette::ButtonText, c.text);
	palette.setColor(QPalette::Highlight, c.accent);
	palette.setColor(QPalette::HighlightedText, c.accentText);
	palette.setColor(QPalette::PlaceholderText, c.muted);
	palette.setColor(QPalette::ToolTipBase, c.surface);
	palette.setColor(QPalette::ToolTipText, c.text);
	palette.setColor(QPalette::Disabled, QPalette::Text, c.muted);
	palette.setColor(QPalette::Disabled, QPalette::WindowText, c.muted);
	palette.setColor(QPalette::Disabled, QPalette::ButtonText, c.muted);
	QApplication::setPalette(palette);
}

void Sheet(QWidget* from, const QString& title, const QList<SheetItem>& items)
{
	if (from && from->window())
		new SheetOverlay(from->window(), title, items);
}

void SystemBars()
{
#ifdef Q_OS_ANDROID
	const Colors c	  = Palette();
	const jint color  = static_cast<jint>(c.surface.rgba());
	const bool light  = !ThemeManager::IsDark();

	QNativeInterface::QAndroidApplication::runOnAndroidMainThread(
		[color, light]()
		{
			const QJniObject activity = QNativeInterface::QAndroidApplication::context();
			QJniEnvironment env;

			if (!activity.isValid())
				return;
			const QJniObject window = activity.callObjectMethod("getWindow", "()Landroid/view/Window;");

			if (!window.isValid())
				return;
			window.callMethod<void>("setStatusBarColor", "(I)V", color);
			window.callMethod<void>("setNavigationBarColor", "(I)V", color);

			const QJniObject decor = window.callObjectMethod("getDecorView", "()Landroid/view/View;");

			if (decor.isValid())
			{
				/* View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR (0x2000) and _LIGHT_NAVIGATION_BAR (0x10): dark icons */
				jint flags = decor.callMethod<jint>("getSystemUiVisibility", "()I");

				flags = light ? (flags | 0x2010) : (flags & ~0x2010);
				decor.callMethod<void>("setSystemUiVisibility", "(I)V", flags);
			}
			env.checkAndClearExceptions();
		});
#endif
}

namespace
{
/* The scroll area of VerticalScroll: it sizes its content itself, as wide as the viewport, as tall as needed. */
class FitScrollArea : public QScrollArea
{
  public:
	explicit FitScrollArea(QWidget* parent) : QScrollArea(parent)
	{
		setFrameShape(QFrame::NoFrame);
		setWidgetResizable(false);
		setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		viewport()->installEventFilter(this);
	}

	void Hold(QWidget* content)
	{
		setWidget(content);
		content->installEventFilter(this);
		Fit();
	}

  protected:
	bool eventFilter(QObject* watched, QEvent* event) override
	{
		if (watched == viewport() && event->type() == QEvent::Resize)
			Fit();
		else if (watched == widget() && event->type() == QEvent::LayoutRequest && !m_fitting)
			QTimer::singleShot(0, this, [this]() { Fit(); });
		return (QScrollArea::eventFilter(watched, event));
	}

  private:
	void Fit()
	{
		QWidget* content = widget();

		if (!content || viewport()->width() <= 0)
			return;

		const int width = viewport()->width();
		int need		= content->minimumSizeHint().height();

		if (content->layout() && content->layout()->hasHeightForWidth())
			need = qMax(need, content->layout()->totalHeightForWidth(width));
		m_fitting = true;
		content->resize(width, qMax(viewport()->height(), need + 16));
		if (content->layout())
			content->layout()->activate();
		m_fitting = false;
		/* texts that wrap settle their height one pass after the width is known */
		if (!m_again)
		{
			m_again = true;
			QTimer::singleShot(60, this,
							   [this]()
							   {
								   Fit();
								   m_again = false;
							   });
		}
	}

	bool m_again = false;

	bool m_fitting = false;
};
} // namespace

QScrollArea* VerticalScroll(QWidget* content, QWidget* parent)
{
	FitScrollArea* area = new FitScrollArea(parent);

	/* a little air at the sides, so nothing touches the edge of the screen */
	QWidget* holder	 = new QWidget;
	QVBoxLayout* box = new QVBoxLayout(holder);

	box->setContentsMargins(12, 6, 12, 6);
	box->setSpacing(0);
	box->addWidget(content);
	/* a page that was waiting in a stack was hidden: it is the content of the scroll area now */
	content->setVisible(true);
	area->Hold(holder);
	Touch(area);
	return (area);
}

void Touch(QAbstractScrollArea* area)
{
	if (!area)
		return;
	if (auto* view = qobject_cast<QAbstractItemView*>(area))
	{
		view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
		view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
	}
	/* the finger is the scroll bar */
	area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	TouchScroller::Instance().Mark(area);
}

void Adapt(QWidget* root)
{
	if (!root || root->property("vdAdapted").toBool())
		return;
	root->setProperty("vdAdapted", true);
	for (QFormLayout* form : root->findChildren<QFormLayout*>())
	{
		form->setRowWrapPolicy(QFormLayout::WrapAllRows);
		form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	}
	/* a combo box asks for the width of its longest entry, which is wider than a phone */
	for (QComboBox* combo : root->findChildren<QComboBox*>())
	{
		combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
		combo->setMinimumContentsLength(8);
	}
	for (QLabel* label : root->findChildren<QLabel*>())
		label->setWordWrap(true);
	/* two panes side by side leave each too narrow to read: one above the other */
	for (QSplitter* splitter : root->findChildren<QSplitter*>())
		splitter->setOrientation(Qt::Vertical);
	for (QAbstractScrollArea* area : root->findChildren<QAbstractScrollArea*>())
		Touch(area);
	new Rewrap(root);
}
} // namespace Mobile
