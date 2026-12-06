// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "model_view.h"
#include <QFocusEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
const float kFov = 0.9f; /* vertical field of view, radians */

/* A vertex in view space (x right, y up, z away) with what is interpolated across a face. */
struct ViewVertex
{
	float x, y, z;
	float r, g, b;
	float u, v;
};

ViewVertex Lerp(const ViewVertex& a, const ViewVertex& b, float t)
{
	ViewVertex o;

	o.x = a.x + (b.x - a.x) * t;
	o.y = a.y + (b.y - a.y) * t;
	o.z = a.z + (b.z - a.z) * t;
	o.r = a.r + (b.r - a.r) * t;
	o.g = a.g + (b.g - a.g) * t;
	o.b = a.b + (b.b - a.b) * t;
	o.u = a.u + (b.u - a.u) * t;
	o.v = a.v + (b.v - a.v) * t;
	return (o);
}

/* A texture read straight from its pixels. */
struct TexView
{
	const uchar* bits = nullptr;
	int width = 0, height = 0;
	qsizetype stride = 0;
};
} // namespace

ModelView::ModelView(QWidget* parent) : QWidget(parent)
{
	setMinimumSize(240, 200);
	setCursor(Qt::OpenHandCursor);
	setFocusPolicy(Qt::StrongFocus);
	setMouseTracking(false);
	m_flyTimer.setInterval(16);
	connect(&m_flyTimer, &QTimer::timeout, this, &ModelView::Fly);
}

void ModelView::SetWireframe(bool on)
{
	m_wireframe = on;
	m_dirty		= true;
	update();
}

void ModelView::SetTextures(const QVector<QImage>& textures)
{
	m_textures.clear();
	for (const QImage& image : textures)
		m_textures.append(image.convertToFormat(QImage::Format_ARGB32));
	m_dirty = true;
	update();
}

void ModelView::SetTriangles(const QVector<Triangle>& triangles, bool refit)
{
	m_triangles = triangles;
	if (m_triangles.isEmpty())
	{
		m_dirty = true;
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
	m_boundsLo = lo;
	m_boundsHi = hi;
	m_radius   = qMax(0.0001f, (hi - lo).length() * 0.5f);
	if (refit)
		FitView();
	m_dirty = true;
	update();
}

void ModelView::FitView()
{
	if (m_triangles.isEmpty())
		return;
	m_target   = (m_boundsLo + m_boundsHi) * 0.5f;
	m_distance = m_radius / qSin(kFov * 0.5f) * 1.1f;
	m_dirty	   = true;
	update();
}

void ModelView::ResetView()
{
	m_yaw	= 0.6f;
	m_pitch = 0.4f;
	FitView();
}

/* The camera looks from `m_target` backwards along its own direction by `m_distance`. */
QVector3D ModelView::Forward() const
{
	const float cp = qCos(m_pitch);

	return (QVector3D(-qSin(m_yaw) * cp, -qSin(m_pitch), -qCos(m_yaw) * cp).normalized());
}

QVector3D ModelView::Right() const
{
	return (QVector3D::crossProduct(Forward(), QVector3D(0, 1, 0)).normalized());
}

QVector3D ModelView::Up() const
{
	return (QVector3D::crossProduct(Right(), Forward()).normalized());
}

void ModelView::mousePressEvent(QMouseEvent* event)
{
	setFocus();
	m_lastMouse	   = event->pos();
	m_interacting  = true;
	setCursor(event->button() == Qt::LeftButton && !(event->modifiers() & Qt::ShiftModifier) ? Qt::ClosedHandCursor
																							 : Qt::SizeAllCursor);
}

void ModelView::mouseReleaseEvent(QMouseEvent*)
{
	m_interacting = false;
	setCursor(Qt::OpenHandCursor);
	m_dirty = true; /* back to full quality */
	update();
}

void ModelView::mouseMoveEvent(QMouseEvent* event)
{
	const QPoint d = event->pos() - m_lastMouse;

	m_lastMouse = event->pos();
	const bool pan = (event->buttons() & (Qt::RightButton | Qt::MiddleButton)) ||
					 ((event->buttons() & Qt::LeftButton) && (event->modifiers() & Qt::ShiftModifier));

	if (pan)
	{
		/* one pixel moves the scene by what one pixel covers at the distance of the target */
		const float perPixel = 2.0f * m_distance * qTan(kFov * 0.5f) / qMax(1, height());

		m_target += (-Right() * float(d.x()) + Up() * float(d.y())) * perPixel;
	}
	else if (event->buttons() & Qt::LeftButton)
	{
		m_yaw -= d.x() * 0.01f;
		m_pitch = qBound(-1.55f, m_pitch + d.y() * 0.01f, 1.55f);
	}
	else
		return;
	m_dirty = true;
	update();
}

void ModelView::mouseDoubleClickEvent(QMouseEvent*)
{
	FitView();
}

void ModelView::wheelEvent(QWheelEvent* event)
{
	const float steps = event->angleDelta().y() / 120.0f;

	/* in proportion to the distance, so it feels the same close up and far away */
	m_distance = qBound(m_radius * 0.0005f, m_distance * std::pow(0.85f, steps), m_radius * 400.0f);
	m_dirty	   = true;
	update();
	event->accept();
}

void ModelView::keyPressEvent(QKeyEvent* event)
{
	switch (event->key())
	{
		case Qt::Key_F:
		case Qt::Key_Home:
			FitView();
			return;
		case Qt::Key_R:
			ResetView();
			return;
		case Qt::Key_W:
		case Qt::Key_S:
		case Qt::Key_A:
		case Qt::Key_D:
		case Qt::Key_Q:
		case Qt::Key_E:
		case Qt::Key_Up:
		case Qt::Key_Down:
		case Qt::Key_Left:
		case Qt::Key_Right:
			if (!event->isAutoRepeat())
				m_keys.insert(event->key());
			if (!m_flyTimer.isActive())
			{
				m_flyClock.start();
				m_flyTimer.start();
			}
			event->accept();
			return;
		default:
			QWidget::keyPressEvent(event);
	}
}

void ModelView::keyReleaseEvent(QKeyEvent* event)
{
	if (!event->isAutoRepeat())
		m_keys.remove(event->key());
	if (m_keys.isEmpty())
	{
		m_flyTimer.stop();
		m_interacting = false;
		m_dirty		  = true;
		update();
	}
	QWidget::keyReleaseEvent(event);
}

void ModelView::focusOutEvent(QFocusEvent* event)
{
	m_keys.clear();
	m_flyTimer.stop();
	QWidget::focusOutEvent(event);
}

/* Moves the camera while a movement key is down, at a speed that follows how big the model is. */
void ModelView::Fly()
{
	const float seconds = qMin(0.1f, m_flyClock.restart() / 1000.0f);
	const bool fast		= QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier);
	const float speed	= m_radius * (fast ? 3.0f : 0.8f) * seconds;
	QVector3D move;

	if (m_keys.contains(Qt::Key_W) || m_keys.contains(Qt::Key_Up))
		move += Forward();
	if (m_keys.contains(Qt::Key_S) || m_keys.contains(Qt::Key_Down))
		move -= Forward();
	if (m_keys.contains(Qt::Key_D) || m_keys.contains(Qt::Key_Right))
		move += Right();
	if (m_keys.contains(Qt::Key_A) || m_keys.contains(Qt::Key_Left))
		move -= Right();
	if (m_keys.contains(Qt::Key_E))
		move += QVector3D(0, 1, 0);
	if (m_keys.contains(Qt::Key_Q))
		move -= QVector3D(0, 1, 0);
	if (move.isNull())
		return;
	m_target += move.normalized() * speed;
	m_interacting = true;
	m_dirty		  = true;
	update();
}

void ModelView::resizeEvent(QResizeEvent* event)
{
	m_dirty = true;
	QWidget::resizeEvent(event);
}

/* Draws every triangle into m_frame with a depth buffer. The picture is made again only when something
 * changed (a new scene, the camera, the size), not on every repaint. */
void ModelView::Render()
{
	const qreal ratio = devicePixelRatioF();
	/* while the person is dragging a big model the picture is made at half size, to keep up */
	const qreal quality = (m_interacting && m_triangles.size() > 30000) ? 0.5 : 1.0;
	const int w			= qMax(1, int(width() * ratio * quality));
	const int h			= qMax(1, int(height() * ratio * quality));

	m_frame = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
	m_frame.fill(QColor(28, 30, 36));
	if (m_triangles.isEmpty())
		return;
	QVector<float> depth(w * h, std::numeric_limits<float>::infinity());
	QVector<TexView> textures;

	for (const QImage& image : m_textures)
	{
		TexView t;

		t.bits	 = image.constBits();
		t.width	 = image.width();
		t.height = image.height();
		t.stride = image.bytesPerLine();
		textures.append(t);
	}
	const QVector3D forward = Forward(), right = Right(), up = Up();
	const QVector3D eye		= m_target - forward * m_distance;
	const float nearPlane	= qMax(m_radius * 0.0002f, m_distance * 0.002f);
	const float focal		= (h * 0.5f) / qTan(kFov * 0.5f);
	const float cx = w * 0.5f, cy = h * 0.5f;
	QPainter lines;

	if (m_wireframe)
	{
		lines.begin(&m_frame);
		lines.setPen(QPen(QColor(235, 235, 245, 200), 1));
	}
	for (const Triangle& tri : m_triangles)
	{
		ViewVertex in[3];

		for (int i = 0; i < 3; i++)
		{
			const QVector3D d = tri.p[i] - eye;

			in[i].x = QVector3D::dotProduct(d, right);
			in[i].y = QVector3D::dotProduct(d, up);
			in[i].z = QVector3D::dotProduct(d, forward);
			in[i].r = qRed(tri.color[i]);
			in[i].g = qGreen(tri.color[i]);
			in[i].b = qBlue(tri.color[i]);
			in[i].u = float(tri.uv[i].x());
			in[i].v = float(tri.uv[i].y());
		}
		/* clip against the near plane: a triangle may become a quad */
		ViewVertex poly[4];
		int count = 0;

		for (int i = 0; i < 3; i++)
		{
			const ViewVertex& a = in[i];
			const ViewVertex& b = in[(i + 1) % 3];
			const bool aIn = a.z >= nearPlane, bIn = b.z >= nearPlane;

			if (aIn)
				poly[count++] = a;
			if (aIn != bIn)
				poly[count++] = Lerp(a, b, (nearPlane - a.z) / (b.z - a.z));
		}
		if (count < 3)
			continue;
		/* a flat light from the viewer, the same on both faces */
		const QVector3D n = QVector3D::crossProduct(QVector3D(in[1].x - in[0].x, in[1].y - in[0].y, in[1].z - in[0].z),
													QVector3D(in[2].x - in[0].x, in[2].y - in[0].y, in[2].z - in[0].z));
		float light		  = 0.4f;

		if (n.length() > 1e-12f)
			light += 0.6f * qAbs(n.normalized().z());
		const TexView* tex = (tri.texture >= 0 && tri.texture < textures.size() && textures[tri.texture].bits)
								 ? &textures[tri.texture]
								 : nullptr;
		float sx[4], sy[4], iz[4];

		for (int i = 0; i < count; i++)
		{
			sx[i] = cx + poly[i].x / poly[i].z * focal;
			sy[i] = cy - poly[i].y / poly[i].z * focal;
			iz[i] = 1.0f / poly[i].z;
		}
		if (m_wireframe)
		{
			for (int i = 0; i < count; i++)
			{
				const int j = (i + 1) % count;

				lines.drawLine(QPointF(sx[i], sy[i]), QPointF(sx[j], sy[j]));
			}
			continue;
		}
		/* the polygon as a fan of triangles */
		for (int k = 1; k + 1 < count; k++)
		{
			const int ia = 0, ib = k, ic = k + 1;
			const float x0 = sx[ia], y0 = sy[ia], x1 = sx[ib], y1 = sy[ib], x2 = sx[ic], y2 = sy[ic];
			const float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);

			if (std::fabs(area) < 1e-6f)
				continue;
			const int minX = qMax(0, int(std::floor(qMin(x0, qMin(x1, x2))))),
					  maxX = qMin(w - 1, int(std::ceil(qMax(x0, qMax(x1, x2))))),
					  minY = qMax(0, int(std::floor(qMin(y0, qMin(y1, y2))))),
					  maxY = qMin(h - 1, int(std::ceil(qMax(y0, qMax(y1, y2)))));
			/* attributes divided by depth, so they interpolate correctly under perspective */
			const float z0 = iz[ia], z1 = iz[ib], z2 = iz[ic];
			const ViewVertex &p0 = poly[ia], &p1 = poly[ib], &p2 = poly[ic];

			for (int y = minY; y <= maxY; y++)
			{
				QRgb* row = reinterpret_cast<QRgb*>(m_frame.scanLine(y));

				for (int x = minX; x <= maxX; x++)
				{
					const float px = x + 0.5f, py = y + 0.5f;
					const float w1 = ((px - x0) * (y2 - y0) - (x2 - x0) * (py - y0)) / area;
					const float w2 = ((x1 - x0) * (py - y0) - (px - x0) * (y1 - y0)) / area;
					const float w0 = 1.0f - w1 - w2;

					if (w0 < -0.0005f || w1 < -0.0005f || w2 < -0.0005f)
						continue;
					const float invZ = w0 * z0 + w1 * z1 + w2 * z2;
					const float zNow = 1.0f / invZ;
					float& stored	 = depth[y * w + x];

					if (zNow >= stored)
						continue;
					int red, green, blue;

					if (tex)
					{
						const float u = (w0 * p0.u * z0 + w1 * p1.u * z1 + w2 * p2.u * z2) / invZ;
						const float v = (w0 * p0.v * z0 + w1 * p1.v * z1 + w2 * p2.v * z2) / invZ;
						const int tx  = qBound(0, int(u * tex->width), tex->width - 1);
						const int ty  = qBound(0, int(v * tex->height), tex->height - 1);
						const QRgb t  = reinterpret_cast<const QRgb*>(tex->bits + ty * tex->stride)[tx];

						if (qAlpha(t) == 0)
							continue; /* a transparent texel does not hide what is behind */
						const float lit = 0.75f + 0.25f * light;

						red	  = int(qRed(t) * lit);
						green = int(qGreen(t) * lit);
						blue  = int(qBlue(t) * lit);
					}
					else
					{
						red	  = int((w0 * p0.r * z0 + w1 * p1.r * z1 + w2 * p2.r * z2) / invZ * light);
						green = int((w0 * p0.g * z0 + w1 * p1.g * z1 + w2 * p2.g * z2) / invZ * light);
						blue  = int((w0 * p0.b * z0 + w1 * p1.b * z1 + w2 * p2.b * z2) / invZ * light);
					}
					stored = zNow;
					row[x] = qRgb(qBound(0, red, 255), qBound(0, green, 255), qBound(0, blue, 255));
				}
			}
		}
	}
	if (m_wireframe)
		lines.end();
}

void ModelView::paintEvent(QPaintEvent*)
{
	QPainter painter(this);

	if (m_triangles.isEmpty())
	{
		painter.fillRect(rect(), QColor(28, 30, 36));
		painter.setPen(QColor(150, 150, 160));
		painter.drawText(rect(), Qt::AlignCenter, tr("Nothing captured yet.\nTurn on capture and let a 3D scene run."));
		return;
	}
	if (m_dirty || m_frame.isNull())
	{
		Render();
		m_dirty = false;
	}
	painter.drawImage(rect(), m_frame);
	painter.setPen(QColor(150, 150, 160));
	painter.drawText(8, height() - 8,
					 tr("Drag: orbit   Right drag: pan   Wheel: zoom   WASD: fly   F: frame all"));
}
