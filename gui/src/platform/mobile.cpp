// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "mobile.h"
#include "theme/theme_manager.h"
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QFormLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QScroller>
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
}

Colors Palette()
{
	Colors c;

	if (ThemeManager::IsDark())
	{
		c.bg		  = QColor("#101418");
		c.surface	  = QColor("#1B2128");
		c.raised	  = QColor("#27303A");
		c.text		  = QColor("#ECEFF3");
		c.muted		  = QColor("#9AA4B0");
		c.accent	  = QColor("#4DA3FF");
		c.accentText  = QColor("#06121F");
		c.outline	  = QColor("#323C47");
	}
	else
	{
		c.bg		  = QColor("#F3F5F8");
		c.surface	  = QColor("#FFFFFF");
		c.raised	  = QColor("#E8ECF1");
		c.text		  = QColor("#14181D");
		c.muted		  = QColor("#5C6773");
		c.accent	  = QColor("#0066D6");
		c.accentText  = QColor("#FFFFFF");
		c.outline	  = QColor("#D3D9E1");
	}
	return (c);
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

void Touch(QAbstractScrollArea* area)
{
	if (!area)
		return;
	if (auto* view = qobject_cast<QAbstractItemView*>(area))
	{
		view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
		view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
	}
	QScroller::grabGesture(area->viewport(), QScroller::LeftMouseButtonGesture);
}

void Adapt(QWidget* root)
{
	if (!root)
		return;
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
	for (QAbstractScrollArea* area : root->findChildren<QAbstractScrollArea*>())
		Touch(area);
}
} // namespace Mobile
