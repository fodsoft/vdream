// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "cover_delegate.h"
#include "library_model.h"
#include <QCoreApplication>
#include <QPainter>
#include <QPainterPath>
#include <QSortFilterProxyModel>

namespace
{
constexpr int kPad  = 8;
constexpr int kTitleLines = 2;
} // namespace

CoverDelegate::CoverDelegate(LibraryModel* model, QSortFilterProxyModel* proxy, QObject* parent)
	: QStyledItemDelegate(parent), m_model(model), m_proxy(proxy)
{
}

void CoverDelegate::SetShape(CoverStore::Shape shape)
{
	m_shape = shape;
}

void CoverDelegate::SetRadius(int radius)
{
	m_radius = qBound(0, radius, 60);
}

void CoverDelegate::SetCell(const QSize& cell)
{
	m_cell = cell;
}

QIcon CoverDelegate::IconFor(int console) const
{
	auto found = m_icons.constFind(console);

	if (found != m_icons.constEnd())
		return (*found);

	const char* file = console == CONSOLE_VFLASH  ? "vflash.png"
					   : console == CONSOLE_VSMILEBABY ? "vsmilebaby.png"
														: "vsmile.png";
	QIcon icon(QCoreApplication::applicationDirPath() + "/assets/img/" + file);

	m_icons.insert(console, icon);
	return (icon);
}

QSize CoverDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const
{
	return (m_cell);
}

void CoverDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
	const bool selected = option.state & QStyle::State_Selected;
	const bool hovered = option.state & QStyle::State_MouseOver;
	const QRect cell = option.rect.adjusted(kPad / 2, kPad / 2, -kPad / 2, -kPad / 2);
	const QFontMetrics metrics(option.font);
	const int titleHeight = metrics.lineSpacing() * kTitleLines + 4;
	const int boxWidth   = cell.width();
	const int boxHeight   = qMax(24, cell.height() - titleHeight - 4);
	const QRect box(cell.left(), cell.top(), boxWidth, boxHeight);

	const GameEntry& game = m_model->EntryAt(m_proxy->mapToSource(index).row());
	const QImage image   = CoverStore::Instance().Cover(game, m_shape);

	painter->save();
	painter->setRenderHint(QPainter::Antialiasing);
	painter->setRenderHint(QPainter::SmoothPixmapTransform);

	QPainterPath path;
	path.addRoundedRect(box, m_radius, m_radius);

	if (!image.isNull())
	{
		/* Fill the box and crop what overflows, so every cover has the same shape. */
		painter->setClipPath(path);
		QSize scaled = image.size().scaled(box.size(), Qt::KeepAspectRatioByExpanding);
		QRect target(QPoint(0, 0), scaled);

		target.moveCenter(box.center());
		painter->drawImage(target, image);
		painter->setClipping(false);
	}
	else
	{
		QLinearGradient gradient(box.topLeft(), box.bottomRight());

		gradient.setColorAt(0, QColor(170, 217, 232));
		gradient.setColorAt(1, QColor(86, 170, 214));
		painter->fillPath(path, gradient);

		const int iconSide = qMin(box.width(), box.height()) / 2;
		const QRect iconRect(box.center().x() - iconSide / 2, box.center().y() - iconSide / 2, iconSide, iconSide);

		IconFor(game.console).paint(painter, iconRect);
	}

	if (selected || hovered)
	{
		painter->setPen(QPen(selected ? QColor(255, 255, 255, 235) : QColor(255, 255, 255, 140), selected ? 3 : 2));
		painter->setBrush(Qt::NoBrush);
		painter->drawPath(path);
	}

	const QRect titleRect(cell.left(), box.bottom() + 4, boxWidth, titleHeight);
	const QString title = metrics.elidedText(game.title, Qt::ElideRight, titleRect.width() * kTitleLines - 8);

	painter->setPen(option.palette.color(QPalette::Text));
	painter->setFont(option.font);
	painter->drawText(titleRect, Qt::AlignTop | Qt::AlignHCenter | Qt::TextWordWrap, title);
	painter->restore();
}
