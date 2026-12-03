// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_COVER_DELEGATE_H
#define VDREAM_COVER_DELEGATE_H

#include "cover_store.h"
#include <QHash>
#include <QIcon>
#include <QStyledItemDelegate>

class LibraryModel;
class QSortFilterProxyModel;

/* One game as a box: the cover (cropped to the box, rounded) with the title
 * under it. Games without a cover get a card with the console's icon. */
class CoverDelegate : public QStyledItemDelegate
{
	Q_OBJECT

  public:
	CoverDelegate(LibraryModel* model, QSortFilterProxyModel* proxy, QObject* parent = nullptr);

	void SetShape(CoverStore::Shape shape);
	void SetRadius(int radius);
	void SetCell(const QSize& cell);

	CoverStore::Shape Shape() const { return m_shape; }

	void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
	QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

  private:
	QIcon IconFor(int console) const;

	LibraryModel* m_model;
	QSortFilterProxyModel* m_proxy;
	CoverStore::Shape m_shape = CoverStore::Vertical;
	int m_radius      = 12;
	QSize m_cell      = QSize(160, 260);
	mutable QHash<int, QIcon> m_icons;
};

#endif
