// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_LIBRARY_DELEGATE_H
#define VDREAM_LIBRARY_DELEGATE_H

#include <QHash>
#include <QIcon>
#include <QStyledItemDelegate>

/* Paints each game as a blue card: platform icon, name and file size. */
class LibraryDelegate : public QStyledItemDelegate
{
	Q_OBJECT

  public:
	explicit LibraryDelegate(QObject* parent = nullptr);

	void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
	QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

  private:
	QIcon IconFor(int console) const;

	mutable QHash<int, QIcon> m_icons;
};

#endif
