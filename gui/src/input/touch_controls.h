// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_TOUCH_CONTROLS_H
#define VDREAM_TOUCH_CONTROLS_H

#include <QColor>
#include <QHash>
#include <QPixmap>
#include <QPointF>
#include <QVector>
#include <QWidget>

extern "C"
{
#include "core.h"
}

class QFrame;
class QLabel;
class QPushButton;
class QSlider;

/*
 * On-screen controls for touch devices, one layout per console. Every control
 * can be moved, resized and made more or less transparent (Edit mode), and the
 * result is kept per console in vdream.ini. The art is placeholder for now:
 * assets/mobile/touch/<name>.png next to the program overrides the built-in images.
 *
 * It follows the same rule as the other input paths: it only produces the
 * console button mask; the core does not know where it came from.
 */
class TouchControls : public QWidget
{
	Q_OBJECT

  public:
	explicit TouchControls(QWidget* parent = nullptr);

	/* Auto = shown on touch screens only; Always / Never are set in Settings > Touch. */
	static bool ShouldBeShown();

	void SetConsole(Console console);

	uint32_t ButtonMask() const
	{
		return (m_mask);
	}

	/* With the free camera on, a finger that is not on a button moves the camera (one finger) or zooms it (two). */
	void SetFreeCam(bool on);

	void SetEditMode(bool edit);
	bool EditMode() const
	{
		return (m_edit);
	}

  signals:
	void MenuRequested();
	void EditFinished();
	void CameraDrag(const QPointF& delta); /* pixels */
	void CameraZoom(qreal delta);		   /* pixels the two fingers moved apart (negative: together) */

  protected:
	void paintEvent(QPaintEvent* event) override;
	void resizeEvent(QResizeEvent* event) override;
	bool event(QEvent* event) override;
	void mousePressEvent(QMouseEvent* event) override;
	void mouseMoveEvent(QMouseEvent* event) override;
	void mouseReleaseEvent(QMouseEvent* event) override;

  private:
	enum class Kind
	{
		Button,
		DPad,
		Menu
	};

	struct Control
	{
		QString id, label, image, icon, shape; /* shape: how it is drawn (gem, star, heart, ball, ...) */
		QColor color;
		Kind kind = Kind::Button;
		int bit	  = -1; /* INPUT_* bit; -1 for the d-pad and the menu button */
		bool pill = false;
		QPointF pos, defaultPos; /* centre, as a fraction of the widget */
		qreal size	= 0.14;		 /* diameter, as a fraction of the shorter side */
		qreal scale = 1.0, defaultScale = 1.0;
		qreal opacity = 1.0, defaultOpacity = 1.0;
	};

	QVector<Control> DefaultLayout(Console console) const;
	void LoadLayout();
	void SaveLayout() const;
	QString Key(const Control& control, const char* field) const;
	QRectF RectOf(const Control& control) const;
	QPixmap Icon(const QString& name) const;
	void DrawFallbackIcon(QPainter& painter, const QRectF& body, const QString& name, qreal fraction) const;
	void DrawIcon(QPainter& painter, const QRectF& body, const QString& name, qreal fraction) const;
	qreal Reference() const;
	QPointF CentreOf(const Control& control) const;
	QPointF PosOf(const Control& control, const QPointF& centre) const;
	QPixmap Art(const QString& name) const;
	void BuildEditPanel();
	void SelectControl(int index);
	void SyncPanel();
	int ControlAt(const QPointF& point) const;
	void UpdateMask();
	void PointerDown(int id, const QPointF& point);
	void PointerMove(int id, const QPointF& point);
	void PointerUp(int id);
	void ResetAll();

	/* Painting; art files next to the program win over these. */
	void PaintControl(QPainter& painter, const Control& control, const QRectF& rect, bool pressed) const;
	void PaintStick(QPainter& painter, const QRectF& rect) const;
	void PaintDPad(QPainter& painter, const QRectF& rect) const;

	Console m_console = CONSOLE_NONE;
	bool m_joystick	  = true;			/* direction control: joystick (default) or D-pad */
	int m_stickId	  = -2;				/* finger that holds the joystick */
	QPointF m_stickOffset;				/* knob position, -1..1 in both axes */
	QVector<Control> m_controls;
	bool m_freeCam = false;
	QHash<int, QPointF> m_camPoints; /* fingers that move the camera */
	QHash<int, QPointF> m_points; /* active fingers; the mouse is id -1 */
	QVector<bool> m_menuHeld;
	uint32_t m_mask		  = 0;
	qreal m_globalOpacity = 0.7;
	mutable QHash<QString, QPixmap> m_art;
	mutable QHash<QString, QPixmap> m_icons;

	bool m_edit	   = false;
	int m_selected = -1;
	int m_dragId   = -2; /* pointer that is dragging the selected control */
	QPointF m_dragOffset;
	QFrame* m_panel		  = nullptr;
	QLabel* m_panelTitle  = nullptr;
	QSlider *m_sizeSlider = nullptr, *m_opacitySlider = nullptr, *m_globalSlider = nullptr;
	QPushButton* m_styleButton = nullptr;
};

#endif
