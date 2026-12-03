// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_CONTROLLER_VIEW_H
#define VDREAM_CONTROLLER_VIEW_H

#include <QColor>
#include <QPixmap>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

extern "C"
{
#include "core.h"
}

class ControllerView : public QWidget
{
	Q_OBJECT

  public:
	enum Device
	{
		KeyboardMouse = 0,
		Gamepad
	};

	struct Binding
	{
		QString name;
		/* what the button is called on screen, where it differs from the stored name */
		QString label;
		QString key[2];

		QString Shown() const
		{
			return (label.isEmpty() ? name : label);
		}
		QString pad[2];
		QString mouse;
	};

	explicit ControllerView(QWidget* parent = nullptr);

	void SetConsole(Console console, const QVector<Binding>& bindings);
	const QVector<Binding>& Bindings() const
	{
		return m_bindings;
	}
	void SetBinding(int index, const Binding& binding);
	void SetDevice(Device device);
	Device CurrentDevice() const
	{
		return m_device;
	}

	static QString PadLabel(const QString& name);
	static QString ImagePath(Console console);

	QSize sizeHint() const override;
	QSize minimumSizeHint() const override;

  signals:
	void BindingActivated(int index);

  protected:
	void paintEvent(QPaintEvent* event) override;
	void mouseMoveEvent(QMouseEvent* event) override;
	void mousePressEvent(QMouseEvent* event) override;
	void keyPressEvent(QKeyEvent* event) override;
	void resizeEvent(QResizeEvent* event) override;
	void leaveEvent(QEvent* event) override;
	void focusOutEvent(QFocusEvent* event) override;
	void changeEvent(QEvent* event) override;
	bool focusNextPrevChild(bool next) override;

  private:
	struct Slot
	{
		int binding = -1;
		int group	= 0;
		QString text;
		QRectF rect;
		QPointF target; /* where the arrow ends, 0..1 across the picture; (-1, -1) when it has no such button */
	};

	void BuildSlots();
	void Arrange();
	void StopCapture();
	QString TextFor(const Binding& binding) const;
	QString ToolTipFor(const Binding& binding) const;
	int SlotAt(const QPointF& pos) const;
	QPointF TargetOnScreen(const Slot& slot) const;
	QPointF ArrowStart(const Slot& slot) const;
	void DrawArrow(class QPainter& painter, const Slot& slot, bool hot, bool capturing) const;
	void DrawSlot(class QPainter& painter, const Slot& slot, bool hot, bool capturing) const;
	QColor ColorOf(const QString& name) const;

	Console m_console = CONSOLE_VSMILE;
	QVector<Binding> m_bindings;
	QVector<Slot> m_slots;
	QPixmap m_image;
	QRectF m_imageRect;
	Device m_device = KeyboardMouse;
	int m_hover		= -1;
	int m_capture	= -1;
};

#endif
