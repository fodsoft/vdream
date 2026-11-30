#include "model_view.h"
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>

ModelView::ModelView(QWidget* parent) : QWidget(parent)
{
	setMinimumSize(240, 200);
	setCursor(Qt::OpenHandCursor);
}

void ModelView::SetWireframe(bool on)
{
	m_wireframe = on;
	update();
}

void ModelView::SetTextures(const QVector<QImage>& textures)
{
	m_textures = textures;
	update();
}

void ModelView::SetTriangles(const QVector<Triangle>& triangles)
{
	m_triangles = triangles;
	if (m_triangles.isEmpty())
	{
		update();
		return;
	}
	QVector3D lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);

	for (const Triangle& t : m_triangles)
		for (const QVector3D& p : t.p)
		{
			lo = QVector3D(qMin(lo.x(), p.x()), qMin(lo.y(), p.y()), qMin(lo.z(), p.z()));
			hi = QVector3D(qMax(hi.x(), p.x()), qMax(hi.y(), p.y()), qMax(hi.z(), p.z()));
		}
	m_center = (lo + hi) * 0.5f;
	m_radius = qMax(0.0001f, (hi - lo).length() * 0.5f);
	update();
}

void ModelView::mousePressEvent(QMouseEvent* event)
{
	m_lastMouse = event->pos();
	setCursor(Qt::ClosedHandCursor);
}

void ModelView::mouseMoveEvent(QMouseEvent* event)
{
	const QPoint d = event->pos() - m_lastMouse;

	m_lastMouse = event->pos();
	if (event->buttons() & Qt::LeftButton)
	{
		m_yaw += d.x() * 0.01f;
		m_pitch = qBound(-1.5f, m_pitch + d.y() * 0.01f, 1.5f);
		update();
	}
}

void ModelView::wheelEvent(QWheelEvent* event)
{
	m_zoom = qBound(0.1f, m_zoom * (event->angleDelta().y() > 0 ? 1.15f : 1.0f / 1.15f), 30.0f);
	update();
}

void ModelView::paintEvent(QPaintEvent*)
{
	QPainter painter(this);

	painter.fillRect(rect(), QColor(28, 30, 36));
	painter.setRenderHint(QPainter::Antialiasing);
	setCursor(Qt::OpenHandCursor);
	if (m_triangles.isEmpty())
	{
		painter.setPen(QColor(150, 150, 160));
		painter.drawText(rect(), Qt::AlignCenter, tr("Nothing captured yet.\nTurn on capture and let a 3D scene run."));
		return;
	}

	const float cy = qCos(m_yaw), sy = qSin(m_yaw), cp = qCos(m_pitch), sp = qSin(m_pitch);
	const float scale = qMin(width(), height()) * 0.45f * m_zoom / m_radius;
	struct Projected
	{
		QPointF a[3];
		float depth;
		QColor color;
		const Triangle* tri;
	};
	QVector<Projected> drawn;

	drawn.reserve(m_triangles.size());
	for (const Triangle& t : m_triangles)
	{
		Projected pr;
		QVector3D r[3];

		pr.tri = &t;

		for (int i = 0; i < 3; i++)
		{
			const QVector3D v = t.p[i] - m_center;
			const float x1 = v.x() * cy + v.z() * sy, z1 = -v.x() * sy + v.z() * cy;
			const float y2 = v.y() * cp - z1 * sp, z2 = v.y() * sp + z1 * cp;

			r[i]	= QVector3D(x1, y2, z2);
			pr.a[i] = QPointF(width() / 2.0 + x1 * scale, height() / 2.0 - y2 * scale);
		}
		pr.depth = (r[0].z() + r[1].z() + r[2].z()) / 3.0f;
		/* Flat shading from the face normal against a light over the viewer's shoulder. */
		QVector3D n = QVector3D::crossProduct(r[1] - r[0], r[2] - r[0]);
		float light = 0.35f;

		if (n.length() > 1e-9f)
			light += 0.65f * qAbs(QVector3D::dotProduct(n.normalized(), QVector3D(0.3f, 0.5f, 0.8f).normalized()));
		int red = 0, green = 0, blue = 0;

		for (int i = 0; i < 3; i++)
		{
			red += qRed(t.color[i]);
			green += qGreen(t.color[i]);
			blue += qBlue(t.color[i]);
		}
		pr.color = QColor(qMin(255, int(red / 3 * light)), qMin(255, int(green / 3 * light)),
						  qMin(255, int(blue / 3 * light)));
		drawn.append(pr);
	}
	std::sort(drawn.begin(), drawn.end(), [](const Projected& a, const Projected& b) { return a.depth < b.depth; });
	/* Textured triangles are filled pixel by pixel into a picture (the view is orthographic, so
	 * the texture coordinates interpolate linearly), in the same far-to-near order. */
	QImage layer;

	if (!m_textures.isEmpty())
	{
		layer = QImage(size(), QImage::Format_ARGB32_Premultiplied);
		layer.fill(Qt::transparent);
	}
	for (const Projected& p : drawn)
	{
		if (!layer.isNull() && p.tri->texture >= 0 && p.tri->texture < m_textures.size())
		{
			const QImage& tex = m_textures.at(p.tri->texture);
			const double x0 = p.a[0].x(), y0 = p.a[0].y(), x1 = p.a[1].x(), y1 = p.a[1].y(), x2 = p.a[2].x(),
						 y2	 = p.a[2].y();
			const double area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);

			if (qAbs(area) > 1e-6 && !tex.isNull())
			{
				const int minX = qMax(0, int(qFloor(qMin(x0, qMin(x1, x2))))),
						  maxX = qMin(layer.width() - 1, int(qCeil(qMax(x0, qMax(x1, x2))))),
						  minY = qMax(0, int(qFloor(qMin(y0, qMin(y1, y2))))),
						  maxY = qMin(layer.height() - 1, int(qCeil(qMax(y0, qMax(y1, y2)))));
				const QPointF* uv = p.tri->uv;
				const float shade = 1.0f;

				for (int y = minY; y <= maxY; y++)
				{
					QRgb* row = reinterpret_cast<QRgb*>(layer.scanLine(y));

					for (int x = minX; x <= maxX; x++)
					{
						const double px = x + 0.5, py = y + 0.5;
						const double w1 = ((px - x0) * (y2 - y0) - (x2 - x0) * (py - y0)) / area;
						const double w2 = ((x1 - x0) * (py - y0) - (px - x0) * (y1 - y0)) / area;
						const double w0 = 1.0 - w1 - w2;

						if (w0 < -0.001 || w1 < -0.001 || w2 < -0.001)
							continue;
						const double u = uv[0].x() * w0 + uv[1].x() * w1 + uv[2].x() * w2;
						const double v = uv[0].y() * w0 + uv[1].y() * w1 + uv[2].y() * w2;
						const int tx = qBound(0, int(u * tex.width()), tex.width() - 1);
						const int ty = qBound(0, int(v * tex.height()), tex.height() - 1);
						const QRgb t = tex.pixel(tx, ty);

						if (qAlpha(t) == 0)
							continue; /* transparent texel */
						row[x] = qPremultiply(qRgba(int(qRed(t) * shade), int(qGreen(t) * shade), int(qBlue(t) * shade), 255));
					}
				}
			}
			continue;
		}
		if (!layer.isNull())
		{
			/* flush what was filled so far so flat triangles stack in order */
			painter.drawImage(0, 0, layer);
			layer.fill(Qt::transparent);
		}
		const QPointF poly[3] = {p.a[0], p.a[1], p.a[2]};

		painter.setPen(m_wireframe ? QPen(QColor(235, 235, 245, 200), 1) : Qt::NoPen);
		painter.setBrush(m_wireframe ? Qt::NoBrush : QBrush(p.color));
		painter.drawPolygon(poly, 3);
	}
	if (!layer.isNull())
		painter.drawImage(0, 0, layer);
	if (m_wireframe && !m_textures.isEmpty())
	{
		painter.setBrush(Qt::NoBrush);
		painter.setPen(QPen(QColor(235, 235, 245, 120), 1));
		for (const Projected& p : drawn)
			if (p.tri->texture >= 0)
			{
				const QPointF poly[3] = {p.a[0], p.a[1], p.a[2]};

				painter.drawPolygon(poly, 3);
			}
	}
}
