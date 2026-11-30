#ifndef VDREAM_MODEL_VIEW_H
#define VDREAM_MODEL_VIEW_H

#include <QImage>
#include <QPointF>
#include <QVector>
#include <QVector3D>
#include <QWidget>

/* A small software viewer for the triangles the V.Flash graphics engine was
 * given: drag to turn the model, wheel to zoom, flat-shaded in the vertex
 * colours, optionally with the wireframe. It is only a preview; OBJ export is
 * what takes the geometry out. */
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

	void SetTriangles(const QVector<Triangle>& triangles);
	void SetWireframe(bool on);
	/* Textures the triangles refer to; drawn when a triangle has one. */
	void SetTextures(const QVector<QImage>& textures);
	int TriangleCount() const { return m_triangles.size(); }

  protected:
	void paintEvent(QPaintEvent* event) override;
	void mousePressEvent(QMouseEvent* event) override;
	void mouseMoveEvent(QMouseEvent* event) override;
	void wheelEvent(QWheelEvent* event) override;

  private:
	QVector<Triangle> m_triangles;
	QVector3D m_center;
	float m_radius = 1.0f;
	float m_yaw = 0.6f, m_pitch = -0.4f, m_zoom = 1.0f;
	bool m_wireframe = false;
	QVector<QImage> m_textures;
	QPoint m_lastMouse;
};

#endif
