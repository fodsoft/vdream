// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "dialogs.h"
#include "mobile.h"
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QKeyEvent>
#include <QLabel>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace Dialogs
{
namespace
{
/* ------------------------------------------------------------- the layers */

struct LayerEntry
{
	QPointer<QWidget> widget;
	std::function<void()> back;
};

QList<LayerEntry>& Stack()
{
	static QList<LayerEntry> stack;

	return (stack);
}

/* The Back button and Esc belong to whatever is on top of the window. */
class BackFilter : public QObject
{
  public:
	static void Install()
	{
		static BackFilter* filter = new BackFilter(qApp);

		Q_UNUSED(filter);
	}

	bool eventFilter(QObject*, QEvent* event) override
	{
		if (event->type() != QEvent::KeyPress)
			return (false);

		const int key = static_cast<QKeyEvent*>(event)->key();

		if (key != Qt::Key_Back && key != Qt::Key_Escape)
			return (false);

		QList<LayerEntry>& stack = Stack();

		stack.removeIf([](const LayerEntry& entry) { return (entry.widget.isNull()); });
		for (int i = stack.size() - 1; i >= 0; i--)
		{
			if (!stack[i].widget->isVisible())
				continue;

			const std::function<void()> back = stack[i].back;

			if (back)
				back();
			return (true);
		}
		return (false);
	}

  private:
	explicit BackFilter(QObject* parent) : QObject(parent) { qApp->installEventFilter(this); }
};

/* The window the layers are drawn in: the one of the widget that asked, else the one in front. */
QWidget* HostFor(QWidget* from)
{
	QWidget* host = from ? from->window() : nullptr;

	if (!host || !host->isVisible())
		host = QApplication::activeWindow();
	if (!host)
		for (QWidget* top : QApplication::topLevelWidgets())
			if (qobject_cast<QMainWindow*>(top) && top->isVisible())
				return (top);
	return (host);
}

/* Covers the usable part of the window (what is left of it inside the dead zone) and takes every touch, so
 * nothing below it can be reached. */
class Layer : public QWidget
{
  public:
	Layer(QWidget* host, const char* name) : QWidget(host), m_host(host)
	{
		setObjectName(name);
		setAttribute(Qt::WA_StyledBackground, true);
		setFocusPolicy(Qt::StrongFocus);
		host->installEventFilter(this);
		hide();
	}

	bool eventFilter(QObject* watched, QEvent* event) override
	{
		if (watched == m_host &&
			(event->type() == QEvent::Resize || event->type() == QEvent::ContentsRectChange))
			Relayout();
		return (false);
	}

	void Open()
	{
		Relayout();
		show();
		raise();
		setFocus();
	}

	virtual void Relayout() = 0;

  protected:
	void mousePressEvent(QMouseEvent* event) override { event->accept(); }
	void mouseMoveEvent(QMouseEvent* event) override { event->accept(); }
	void mouseReleaseEvent(QMouseEvent* event) override { event->accept(); }

	QWidget* m_host;
};

/* A whole screen with a top bar and a back arrow: a dialog with room to breathe. */
class PageLayer : public Layer
{
  public:
	PageLayer(QWidget* host, const QString& title, bool ownBar, const std::function<void()>& back) : Layer(host, "DialogPage")
	{
		m_body = new QWidget(this);
		m_body->setObjectName("DialogPageBody");
		if (!ownBar)
		{
			/* a form drawn for a desktop can ask for more height than a phone has: it scrolls instead of being squeezed */
			m_scroll = new QScrollArea(m_body);
			m_scroll->setFrameShape(QFrame::NoFrame);
			m_scroll->setWidgetResizable(false);
			m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
			m_scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; }"));
			m_scroll->viewport()->setAutoFillBackground(false);
			Mobile::Touch(m_scroll);
		}
		if (ownBar)
			return;

		m_bar = new QWidget(this);
		m_bar->setObjectName("MobileTopBar");
		m_bar->setAttribute(Qt::WA_StyledBackground, true);

		QToolButton* button = new QToolButton(m_bar);

		button->setIcon(Mobile::HeaderIcon(Mobile::Glyph::Back, 26));
		button->setIconSize(QSize(26, 26));
		button->setMinimumSize(48, 48);
		button->setAccessibleName(QObject::tr("Back"));
		connect(button, &QToolButton::clicked, this, [back]() { back(); });

		QLabel* label = new QLabel(title, m_bar);

		label->setObjectName("MobileTitle");

		QHBoxLayout* row = new QHBoxLayout(m_bar);

		row->setContentsMargins(6, 4, 16, 4);
		row->addWidget(button);
		row->addWidget(label, 1);
	}

	QWidget* Body() const { return (m_body); }

	void SetContent(QWidget* content)
	{
		m_content = content;
		if (m_scroll)
		{
			m_scroll->setWidget(content);
			content->installEventFilter(this);
		}
	}

	bool eventFilter(QObject* watched, QEvent* event) override
	{
		/* the content asks for another height when its texts are wrapped or changed */
		if (watched == m_content && event->type() == QEvent::LayoutRequest && !m_fitting)
			QTimer::singleShot(0, this, [this]() { Relayout(); });
		return (Layer::eventFilter(watched, event));
	}

	void Relayout() override
	{
		setGeometry(m_host->contentsRect());

		const int bar = m_bar ? m_bar->sizeHint().height() : 0;

		if (m_bar)
			m_bar->setGeometry(0, 0, width(), bar);
		m_body->setGeometry(0, bar, width(), height() - bar);
		if (m_scroll)
		{
			m_scroll->setGeometry(m_body->rect());
			if (m_content)
			{
				/* always as wide as the screen, as tall as the content needs when that is more than the screen */
				const int width	 = m_scroll->viewport()->width();
				int need		 = m_content->minimumSizeHint().height();

				if (m_content->layout() && m_content->layout()->hasHeightForWidth())
					need = qMax(need, m_content->layout()->totalHeightForWidth(width));
				m_fitting = true;
				m_content->resize(width, qMax(m_scroll->viewport()->height(), need));
				m_fitting = false;
			}
		}
		else if (m_content)
			m_content->setGeometry(m_body->rect());
	}

  private:
	QScrollArea* m_scroll = nullptr;
	bool m_fitting		  = false;
	QWidget* m_body = nullptr;
	QWidget* m_bar	= nullptr;
	QPointer<QWidget> m_content;
};

/* A short message or form in the middle of a dimmed window. */
class CardLayer : public Layer
{
  public:
	explicit CardLayer(QWidget* host) : Layer(host, "DialogCardLayer")
	{
		setAttribute(Qt::WA_StyledBackground, false);
		m_card = new QWidget(this);
		m_card->setObjectName("PromptCard");
		m_card->setAttribute(Qt::WA_StyledBackground, true);
		m_card->installEventFilter(this);

		m_layout = new QVBoxLayout(m_card);
		m_layout->setContentsMargins(20, 20, 20, 16);
		m_layout->setSpacing(12);
	}

	QVBoxLayout* Contents() const { return (m_layout); }
	QWidget* Card() const { return (m_card); }

	bool eventFilter(QObject* watched, QEvent* event) override
	{
		if (watched == m_card && event->type() == QEvent::LayoutRequest && isVisible())
			Relayout();
		return (Layer::eventFilter(watched, event));
	}

	void Relayout() override
	{
		setGeometry(m_host->contentsRect());

		const int width = qMax(160, qMin(this->width() - 32, 520));
		int height		= m_layout->hasHeightForWidth() ? m_layout->totalHeightForWidth(width) : m_layout->sizeHint().height();

		height = qMax(height, m_layout->minimumSize().height());
		height = qMin(height, qMax(120, int(this->height() * 0.92)));
		m_card->setGeometry((this->width() - width) / 2, (this->height() - height) / 2, width, height);
	}

  protected:
	void paintEvent(QPaintEvent*) override
	{
		QPainter painter(this);

		painter.fillRect(rect(), QColor(0, 0, 0, 150));
	}

  private:
	QWidget* m_card;
	QVBoxLayout* m_layout;
};

/* ------------------------------------------------------------ the session */

enum class Kind
{
	Page,
	Card
};

/*
 * A widget that lives inside a layer for a while: it is taken out of its own window, put in the layer, and given
 * back (with the size limits and window flags it had) when the session ends.
 */
class Session : public QObject
{
  public:
	Session(QWidget* host, QWidget* content, Kind kind, const QString& title, bool follow, const std::function<void()>& closed)
		: QObject(host), m_content(content), m_follow(follow), m_closed(closed)
	{
		BackFilter::Install();

		m_parent  = content->parentWidget();
		m_flags	  = content->windowFlags();
		m_min	  = content->minimumSize();
		m_max	  = content->maximumSize();
		const bool ownBar = content->property("vdOwnBar").toBool();
		const auto back	  = [this]() { Back(); };

		content->hide();
		content->setWindowState(Qt::WindowNoState);
		content->setMinimumSize(0, 0);
		content->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);

		if (kind == Kind::Page)
		{
			PageLayer* page = new PageLayer(host, title, ownBar, back);

			m_layer = page;
			content->setParent(page->Body(), Qt::Widget);
			page->SetContent(content);
			Mobile::Adapt(content);
		}
		else
		{
			CardLayer* card = new CardLayer(host);

			m_layer = card;
			content->setParent(card->Card(), Qt::Widget);
			card->Contents()->addWidget(content);
		}
		RegisterLayer(m_layer, back);
		content->installEventFilter(this);
	}

	~Session() override { Finish(); }

	/* Brings the content to the screen (a session that follows its content opens when the content shows). */
	void Open()
	{
		if (!m_layer)
			return;
		m_content->show();
		static_cast<Layer*>(m_layer.data())->Open();
		if (QWidget* focus = m_content->focusWidget())
			focus->setFocus();
		else
			m_content->setFocus();
	}

	/* Hands the content back and removes the layer. */
	void Finish()
	{
		if (m_done)
			return;
		m_done = true;
		if (m_content)
		{
			m_content->removeEventFilter(this);
			m_content->hide();
			m_content->setParent(m_parent, m_flags);
			m_content->setMinimumSize(m_min);
			m_content->setMaximumSize(m_max);
		}
		if (m_layer)
		{
			m_layer->hide();
			m_layer->deleteLater();
		}
		if (m_closed)
			m_closed();
	}

	void Release()
	{
		Finish();
		deleteLater();
	}

	bool eventFilter(QObject* watched, QEvent* event) override
	{
		if (watched != m_content || m_done)
			return (false);

		if (m_follow)
		{
			if (event->type() == QEvent::Show && m_layer)
				static_cast<Layer*>(m_layer.data())->Open();
			else if (event->type() == QEvent::Hide && m_layer)
				m_layer->hide();
		}
		else if (event->type() == QEvent::Hide)
			/* the content went away on its own: not in the middle of its own hide */
			QTimer::singleShot(0, this, [this]() { Release(); });
		return (false);
	}

  private:
	/* The back arrow: the dialog may have levels of its own to climb out of first. */
	void Back()
	{
		bool handled = false;

		if (m_content && m_content->metaObject()->indexOfMethod("GoBack()") >= 0 &&
			QMetaObject::invokeMethod(m_content, "GoBack", Qt::DirectConnection, Q_RETURN_ARG(bool, handled)) && handled)
			return;
		if (auto* dialog = qobject_cast<QDialog*>(m_content.data()))
			dialog->reject();
		else if (m_content)
			m_content->hide();
	}

	QPointer<QWidget> m_content;
	QPointer<QWidget> m_layer;
	QPointer<QWidget> m_parent;
	Qt::WindowFlags m_flags;
	QSize m_min, m_max;
	bool m_follow = false;
	bool m_done	  = false;
	std::function<void()> m_closed;
};

/* A message box shown as a card with the same buttons: tapping one presses the original, so the box answers exactly
 * as it would have on a desktop (clickedButton(), the result code). */
int ExecMessage(QMessageBox* box, QWidget* host)
{
	if (box->buttons().isEmpty())
		box->addButton(QMessageBox::Ok);

	CardLayer* card = new CardLayer(host);
	QEventLoop loop;

	if (!box->windowTitle().isEmpty())
	{
		QLabel* title = new QLabel(box->windowTitle(), card);

		title->setObjectName("PromptTitle");
		title->setWordWrap(true);
		card->Contents()->addWidget(title);
	}
	for (const QString& text : {box->text(), box->informativeText()})
	{
		if (text.isEmpty())
			continue;

		QLabel* label = new QLabel(text, card);

		label->setObjectName("PromptText");
		label->setWordWrap(true);
		label->setTextFormat(box->textFormat());
		label->setOpenExternalLinks(true);
		card->Contents()->addWidget(label);
	}

	/* the answer the user is most likely to want on top, the way out at the bottom */
	auto rank = [box](QAbstractButton* button)
	{
		switch (box->buttonRole(button))
		{
			case QMessageBox::AcceptRole:
			case QMessageBox::YesRole:
				return (0);
			case QMessageBox::ActionRole:
			case QMessageBox::ApplyRole:
				return (1);
			case QMessageBox::DestructiveRole:
				return (2);
			case QMessageBox::HelpRole:
			case QMessageBox::ResetRole:
				return (3);
			default:
				return (4);
		}
	};
	QList<QAbstractButton*> buttons = box->buttons();

	std::stable_sort(buttons.begin(), buttons.end(), [&rank](QAbstractButton* a, QAbstractButton* b) { return (rank(a) < rank(b)); });

	QAbstractButton* primary = box->defaultButton() ? static_cast<QAbstractButton*>(box->defaultButton()) : buttons.first();
	QAbstractButton* escape	 = box->escapeButton();

	if (!escape)
	{
		if (buttons.size() == 1)
			escape = buttons.first();
		else
			for (QAbstractButton* button : buttons)
				if (box->buttonRole(button) == QMessageBox::RejectRole || box->buttonRole(button) == QMessageBox::NoRole)
					escape = button;
	}

	QPointer<QMessageBox> guard(box);

	for (QAbstractButton* original : buttons)
	{
		QPushButton* copy = new QPushButton(original->text(), card);

		copy->setObjectName(original == primary ? "Primary" : "PromptButton");
		copy->setMinimumHeight(48);
		copy->setEnabled(original->isEnabled());
		QObject::connect(copy, &QPushButton::clicked, copy,
						 [original]()
						 {
							 if (original)
								 original->click();
						 });
		card->Contents()->addWidget(copy);
	}

	QObject::connect(box, &QDialog::finished, &loop, &QEventLoop::quit);
	QObject::connect(host, &QObject::destroyed, &loop, &QEventLoop::quit);
	BackFilter::Install();
	RegisterLayer(card,
				  [escape]()
				  {
					  if (escape)
						  escape->click();
				  });
	card->Open();
	loop.exec();
	card->hide();
	card->deleteLater();
	return (guard ? box->result() : 0);
}

bool UsePhoneLayout()
{
	return (Mobile::Enabled());
}
} // namespace

/* ------------------------------------------------------------- the public */

void RegisterLayer(QWidget* layer, const std::function<void()>& back)
{
	BackFilter::Install();
	Stack().append({layer, back});
}

int Exec(QDialog* dialog)
{
	if (!UsePhoneLayout())
		return (dialog->exec());

	QWidget* host = HostFor(dialog->parentWidget());

	if (!host)
		return (dialog->exec());
	if (auto* box = qobject_cast<QMessageBox*>(dialog))
		return (ExecMessage(box, host));

	const bool card = qobject_cast<QProgressDialog*>(dialog) || dialog->property("vdCard").toBool();
	QEventLoop loop;
	QPointer<QDialog> guard(dialog);
	Session* session = new Session(host, dialog, card ? Kind::Card : Kind::Page, dialog->windowTitle(), false, nullptr);
	QPointer<Session> keep(session);

	QObject::connect(dialog, &QDialog::finished, &loop, &QEventLoop::quit);
	QObject::connect(host, &QObject::destroyed, &loop, &QEventLoop::quit);
	dialog->setResult(QDialog::Rejected);
	session->Open();
	loop.exec();
	if (keep)
		keep->Release();
	return (guard ? guard->result() : int(QDialog::Rejected));
}

QMessageBox::StandardButton Information(QWidget* parent, const QString& title, const QString& text)
{
	QMessageBox box(QMessageBox::Information, title, text, QMessageBox::Ok, parent);

	Exec(&box);
	return (QMessageBox::Ok);
}

QMessageBox::StandardButton Warning(QWidget* parent, const QString& title, const QString& text)
{
	QMessageBox box(QMessageBox::Warning, title, text, QMessageBox::Ok, parent);

	Exec(&box);
	return (QMessageBox::Ok);
}

QMessageBox::StandardButton Critical(QWidget* parent, const QString& title, const QString& text)
{
	QMessageBox box(QMessageBox::Critical, title, text, QMessageBox::Ok, parent);

	Exec(&box);
	return (QMessageBox::Ok);
}

QString GetText(QWidget* parent, const QString& title, const QString& label, QLineEdit::EchoMode mode, const QString& text, bool* ok)
{
	QDialog dialog(parent);
	QVBoxLayout* layout = new QVBoxLayout(&dialog);
	QLabel* heading		= new QLabel(title, &dialog);
	QLabel* hint		= new QLabel(label, &dialog);
	QLineEdit* edit		= new QLineEdit(text, &dialog);
	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);

	dialog.setWindowTitle(title);
	dialog.setProperty("vdCard", true);
	heading->setObjectName("PromptTitle");
	heading->setWordWrap(true);
	hint->setObjectName("PromptText");
	hint->setWordWrap(true);
	edit->setEchoMode(mode);
	edit->setMinimumHeight(44);
	edit->selectAll();
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(12);
	layout->addWidget(heading);
	layout->addWidget(hint);
	layout->addWidget(edit);
	layout->addWidget(buttons);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	if (!Mobile::Enabled())
		heading->hide();
	edit->setFocus();

	const bool accepted = Exec(&dialog) == QDialog::Accepted;

	if (ok)
		*ok = accepted;
	return (accepted ? edit->text() : QString());
}

Presenter::Presenter(QDialog* dialog)
{
	QWidget* host = UsePhoneLayout() ? HostFor(dialog->parentWidget()) : nullptr;

	if (host)
		m_session = new Session(host, dialog, Kind::Card, dialog->windowTitle(), true, nullptr);
}

Presenter::~Presenter()
{
	if (m_session)
		static_cast<Session*>(m_session)->Release();
}

void ShowPage(QWidget* from, QWidget* page, const QString& title)
{
	QWidget* host = UsePhoneLayout() ? HostFor(from) : nullptr;

	if (!host)
	{
		page->show();
		page->raise();
		page->activateWindow();
		return;
	}
	(new Session(host, page, Kind::Page, title, false, nullptr))->Open();
}
} // namespace Dialogs
