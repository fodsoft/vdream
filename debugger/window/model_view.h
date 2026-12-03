// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_MODEL_VIEW_H
#define VDREAM_MODEL_VIEW_H

#include <QElapsedTimer>
#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QSet>
#include <QTimer>
#include <QVector>
#include <QVector3D>
#include <QWidget>

/* A software viewer for the triangles the V.Flash graphics engine was given. It draws with a depth
 * buffer and a perspective camera, so a scene is shown the way it is built and not as a pile of triangles
 * sorted by their middle, which is what made models flicker and parts show through each other.
 *
 *   left drag         orbit around the point being looked at
 *   right / middle    pan (also Shift + left drag)
 *   wheel             move closer or away, as far in as the inside of a model
 *   W A S D / arrows  fly forward, left, back, right;  Q / E down, up;  Shift is faster
 *   F, Home, double click   frame the whole model;  R  the starting view
 *
 * It is a preview; the OBJ export is what takes the geometry out. */
class ModelView : public QWidget
{
	Q_OBJECT

  public:
	struct Triangle
	{
		QVector3D p[3];
		QRgb color[3];
		QPointF uv[3];	  /* 0..1 over the texture */
		int texture = -1; /* index into SetTextures, -1 = none */
	};

	explicit ModelView(QWidget* parent = nullptr);

	/* `refit` frames the new geometry; without it the camera stays where the person put it, which is
	 * what a view that refreshes while they look around needs. */
	void SetTriangles(const QVector<Triangle>& triangles, bool refit);
	void SetWireframe(bool on);
	void SetTextures(const QVector<QImage>& textures);
	int TriangleCount() const { return m_triangles.size(); }

  public slots:
	void FitView();
	void ResetView();

  protected:
	void paintEvent(QPaintEvent* event) override;
	void resizeEvent(QResizeEvent* event) override;
	void mousePressEvent(QMouseEvent* event) override;
	void mouseMoveEvent(QMouseEvent* event) override;
	void mouseReleaseEvent(QMouseEvent* event) override;
	void mouseDoubleClickEvent(QMouseEvent* event) override;
	void wheelEvent(QWheelEvent* event) override;
	void keyPressEvent(QKeyEvent* event) override;
	void keyReleaseEvent(QKeyEvent* event) override;
	void focusOutEvent(QFocusEvent* event) override;

  private:
	void Render();
	void Fly();
	QVector3D Forward() const;
	QVector3D Right() const;
	QVector3D Up() const;

	QVector<Triangle> m_triangles;
	QVector<QImage> m_textures;
	QVector3D m_boundsLo, m_boundsHi;
	float m_radius = 1.0f;

	/* the camera orbits `m_target` at `m_distance`, looking along yaw / pitch */
	QVector3D m_target;
	float m_distance = 3.0f;
	float m_yaw = 0.6f, m_pitch = 0.4f;
	bool m_wireframe = false;

	QImage m_frame;
	bool m_dirty = true;
	bool m_interacting = false;
	QPoint m_lastMouse;
	QSet<int> m_keys;
	QTimer m_flyTimer;
	QElapsedTimer m_flyClock;
};

#endif
