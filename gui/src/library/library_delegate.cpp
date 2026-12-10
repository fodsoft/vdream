// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "library_delegate.h"
#include "app_paths.h"
#include "library_model.h"
#include "theme/blue_style.h"
#include "theme/theme_manager.h"
#include "platform/mobile.h"
#include <QCoreApplication>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QAbstractItemView>

namespace
{
#ifdef VDREAM_MOBILE_UI
constexpr int kCardHeight = 80;
#else
constexpr int kCardHeight = 68;
#endif
constexpr int kIconSize	  = 44;

} // namespace

LibraryDelegate::LibraryDelegate(QObject* parent) : QStyledItemDelegate(parent)
{
}

QIcon LibraryDelegate::IconFor(int console) const
{
	auto found = m_icons.constFind(console);

	if (found != m_icons.constEnd())
		return (*found);

	const char* file = console == CONSOLE_VFLASH		? "vflash.png"
					   : console == CONSOLE_VSMILEBABY ? "vsmilebaby.png"
														: "vsmile.png";
	QIcon icon(AppPaths::AssetDir() + "/img/" + file);

	m_icons.insert(console, icon);
	return (icon);
}

QSize LibraryDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const
{
	/* Follow the viewport, not a width remembered from an earlier, larger window:
	 * a stale width pushed the size column out of sight when the window shrank. */
	int width = option.rect.width();

	if (const auto* view = qobject_cast<const QAbstractItemView*>(option.widget))
		width = view->viewport()->width();
	return (QSize(width, kCardHeight));
}

void LibraryDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
	const bool selected = option.state & QStyle::State_Selected;
	const bool hovered	= option.state & QStyle::State_MouseOver;

#ifdef VDREAM_MOBILE_UI
	/* a flat card in the colours of the theme; a finger on it (the selection) shades it */
	const Mobile::Colors colors = Mobile::Palette();
	const QRect flat			= option.rect.adjusted(12, 5, -12, -5);
	const int icon				= 48;
	const QRect picture(flat.left() + 14, flat.top() + (flat.height() - icon) / 2, icon, icon);
	const QRect words(picture.right() + 16, flat.top(), flat.right() - picture.right() - 30, flat.height());
	QFont title = option.font;
	QFont small = option.font;

	title.setBold(true);
	if (option.font.pixelSize() > 0)
	{
		title.setPixelSize(option.font.pixelSize() + 1);
		small.setPixelSize(option.font.pixelSize() - 2);
	}
	else
	{
		title.setPointSizeF(option.font.pointSizeF() + 1);
		small.setPointSizeF(option.font.pointSizeF() - 1.5);
	}

	painter->save();
	painter->setRenderHint(QPainter::Antialiasing);
	painter->setRenderHint(QPainter::SmoothPixmapTransform);
	painter->setPen(Qt::NoPen);
	painter->setBrush(selected ? colors.raised : colors.surface);
	painter->drawRoundedRect(flat, 14, 14);
	IconFor(index.data(LibraryModel::ConsoleRole).toInt()).paint(painter, picture);

	const int half = words.height() / 2;

	painter->setFont(title);
	painter->setPen(colors.text);
	painter->drawText(QRect(words.left(), words.top(), words.width(), half + 4), Qt::AlignBottom | Qt::AlignLeft,
					  QFontMetrics(title).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight,
													 words.width()));
	painter->setFont(small);
	painter->setPen(colors.muted);
	painter->drawText(QRect(words.left(), words.top() + half + 6, words.width(), half - 6), Qt::AlignTop | Qt::AlignLeft,
					  QLocale().formattedDataSize(index.data(LibraryModel::SizeRole).toLongLong(), 1,
												  QLocale::DataSizeTraditionalFormat));
	painter->restore();
	(void)hovered;
	return;
#endif
	/* the glow needs a few pixels around the button */
	const QRect card = option.rect.adjusted(7, 6, -7, -6);

	painter->save();
	painter->setRenderHint(QPainter::Antialiasing);
	painter->setRenderHint(QPainter::SmoothPixmapTransform);
	BlueStyle::PaintButton(painter, card,
						   selected ? BlueStyle::State::Selected
									: (hovered ? BlueStyle::State::Hover : BlueStyle::State::Normal));

	const QRect iconRect(card.left() + 10, card.top() + (card.height() - kIconSize) / 2, kIconSize, kIconSize);

	IconFor(index.data(LibraryModel::ConsoleRole).toInt()).paint(painter, iconRect);

	const QString size = QLocale().formattedDataSize(index.data(LibraryModel::SizeRole).toLongLong(), 1,
													 QLocale::DataSizeTraditionalFormat);
	QFont nameFont	   = option.font;
	nameFont.setBold(true);
	/* The theme sets sizes in pixels, where pointSizeF() reports -1. */
	if (option.font.pixelSize() > 0)
		nameFont.setPixelSize(option.font.pixelSize() + 4);
	else
		nameFont.setPointSizeF(option.font.pointSizeF() + 2);

	QFontMetrics sizeMetrics(option.font);
	/* The size is dropped only when it would squeeze the name below a readable width. */
	const bool showSize = card.width() > 300;
	const int sizeWidth = showSize ? sizeMetrics.horizontalAdvance(size) : -22;
	const QRect nameRect(iconRect.right() + 14, card.top(), card.right() - iconRect.right() - sizeWidth - 40,
						 card.height());
	const QString name =
		QFontMetrics(nameFont).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, nameRect.width());

	painter->setFont(nameFont);
	painter->setPen(QColor(0, 0, 0, 50)); /* the site's soft text shadow */
	painter->drawText(nameRect.translated(0, 1), Qt::AlignVCenter | Qt::AlignLeft, name);
	painter->setPen(BlueStyle::ButtonText());
	painter->drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft, name);

	if (showSize)
	{
		painter->setFont(option.font);
		painter->setPen(BlueStyle::ButtonMuted());
		painter->drawText(QRect(card.right() - sizeWidth - 18, card.top(), sizeWidth + 8, card.height()),
						  Qt::AlignVCenter | Qt::AlignRight, size);
	}
	painter->restore();
}
