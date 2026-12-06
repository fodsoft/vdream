// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "cheats_view.h"
extern "C"
{
#include "cheats.h"
#include "core.h"
}

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace
{
const int kMaxHits = 1000;
const char* const kTypeNames[CHEAT_TYPE_COUNT] = {"1 byte", "1 byte signed", "2 bytes", "2 bytes signed",
												  "4 bytes", "4 bytes signed", "Float"};

QString Hex(unsigned address)
{
	return (QString("%1").arg(address, 8, 16, QChar('0')).toUpper());
}
} // namespace

CheatsView::CheatsView(QWidget* parent) : QWidget(parent)
{
	QVBoxLayout* layout = new QVBoxLayout(this);

	m_type = new QComboBox(this);
	for (int t = 0; t < CHEAT_TYPE_COUNT; t++)
		m_type->addItem(tr(kTypeNames[t]), t);
	m_compare = new QComboBox(this);
	m_value	  = new QLineEdit(this);
	m_value->setPlaceholderText(tr("value"));
	m_value->setMaximumWidth(120);
	m_value2 = new QLineEdit(this);
	m_value2->setPlaceholderText(tr("and"));
	m_value2->setMaximumWidth(120);
	m_hex = new QCheckBox(tr("Hex"), this);
	m_hex->setToolTip(tr("Type whole numbers in hexadecimal."));
	m_scanButton			 = new QPushButton(tr("First scan"), this);
	QPushButton* newButton = new QPushButton(tr("New scan"), this);

	QHBoxLayout* scanRow = new QHBoxLayout();
	scanRow->addWidget(new QLabel(tr("Type:"), this));
	scanRow->addWidget(m_type);
	scanRow->addWidget(new QLabel(tr("Scan:"), this));
	scanRow->addWidget(m_compare);
	scanRow->addWidget(m_value);
	scanRow->addWidget(m_value2);
	scanRow->addWidget(m_hex);
	scanRow->addWidget(m_scanButton);
	scanRow->addWidget(newButton);
	scanRow->addStretch(1);
	layout->addLayout(scanRow);

	m_status = new QLabel(this);
	m_status->setWordWrap(true);
	layout->addWidget(m_status);

	m_hitsTable = new QTableWidget(0, 3, this);
	m_hitsTable->setHorizontalHeaderLabels({tr("Address"), tr("Value"), tr("Previous")});
	m_hitsTable->horizontalHeader()->setStretchLastSection(true);
	m_hitsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_hitsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_hitsTable->setStyleSheet("font-family: Consolas, monospace;");
	layout->addWidget(m_hitsTable, 3);

	QPushButton* addHits = new QPushButton(tr("Add selected to the table"), this);
	addHits->setToolTip(tr("Double-click an address does the same."));
	QHBoxLayout* hitsRow = new QHBoxLayout();
	hitsRow->addWidget(addHits);
	hitsRow->addStretch(1);
	layout->addLayout(hitsRow);

	m_cheatTable = new QTableWidget(0, 6, this);
	m_cheatTable->setHorizontalHeaderLabels(
		{tr("Hold"), tr("Name"), tr("Address"), tr("Type"), tr("Current"), tr("Value to hold")});
	m_cheatTable->horizontalHeader()->setStretchLastSection(true);
	m_cheatTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_cheatTable->setStyleSheet("font-family: Consolas, monospace;");
	layout->addWidget(m_cheatTable, 2);

	QPushButton* addManual = new QPushButton(tr("Add address..."), this);
	QPushButton* remove	   = new QPushButton(tr("Remove selected"), this);
	QPushButton* save	   = new QPushButton(tr("Save table..."), this);
	QPushButton* load	   = new QPushButton(tr("Load table..."), this);
	QHBoxLayout* tableRow  = new QHBoxLayout();
	tableRow->addWidget(addManual);
	tableRow->addWidget(remove);
	tableRow->addStretch(1);
	tableRow->addWidget(save);
	tableRow->addWidget(load);
	layout->addLayout(tableRow);

	connect(m_scanButton, &QPushButton::clicked, this, &CheatsView::OnScan);
	connect(newButton, &QPushButton::clicked, this, &CheatsView::OnNewScan);
	connect(m_value, &QLineEdit::returnPressed, this, &CheatsView::OnScan);
	connect(m_value2, &QLineEdit::returnPressed, this, &CheatsView::OnScan);
	connect(m_compare, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { OnCompareChanged(); });
	connect(addHits, &QPushButton::clicked, this, &CheatsView::OnAddHits);
	connect(m_hitsTable, &QTableWidget::cellDoubleClicked, this, [this](int, int) { OnAddHits(); });
	connect(addManual, &QPushButton::clicked, this, &CheatsView::OnAddManual);
	connect(remove, &QPushButton::clicked, this, &CheatsView::OnRemove);
	connect(save, &QPushButton::clicked, this, &CheatsView::OnSave);
	connect(load, &QPushButton::clicked, this, &CheatsView::OnLoad);
	connect(m_cheatTable, &QTableWidget::itemChanged, this, &CheatsView::OnTableChanged);

	FillCompare();
	OnCompareChanged();
}

/* The first scan offers what can be asked with nothing to compare against; the later ones add the
 * comparisons with the value at the previous scan. */
void CheatsView::FillCompare()
{
	struct Item
	{
		const char* text;
		int compare;
	};
	static const Item first[] = {{QT_TR_NOOP("Exact value"), CHEAT_EQUAL},		   {QT_TR_NOOP("Not equal to"), CHEAT_NOT_EQUAL},
								 {QT_TR_NOOP("Bigger than"), CHEAT_GREATER},		   {QT_TR_NOOP("Smaller than"), CHEAT_LESS},
								 {QT_TR_NOOP("Between"), CHEAT_BETWEEN},			   {QT_TR_NOOP("Unknown initial value"), CHEAT_UNKNOWN}};
	static const Item next[]  = {{QT_TR_NOOP("Exact value"), CHEAT_EQUAL},		   {QT_TR_NOOP("Not equal to"), CHEAT_NOT_EQUAL},
								 {QT_TR_NOOP("Bigger than"), CHEAT_GREATER},		   {QT_TR_NOOP("Smaller than"), CHEAT_LESS},
								 {QT_TR_NOOP("Between"), CHEAT_BETWEEN},			   {QT_TR_NOOP("Changed"), CHEAT_CHANGED},
								 {QT_TR_NOOP("Unchanged"), CHEAT_UNCHANGED},		   {QT_TR_NOOP("Increased"), CHEAT_INCREASED},
								 {QT_TR_NOOP("Decreased"), CHEAT_DECREASED},		   {QT_TR_NOOP("Increased by"), CHEAT_INCREASED_BY},
								 {QT_TR_NOOP("Decreased by"), CHEAT_DECREASED_BY}};
	const bool scanning = Cheat_Scanning();
	const Item* items	= scanning ? next : first;
	const int count		= scanning ? int(sizeof(next) / sizeof(next[0])) : int(sizeof(first) / sizeof(first[0]));
	const int keep		= m_compare->currentData().toInt();

	m_compare->blockSignals(true);
	m_compare->clear();
	for (int i = 0; i < count; i++)
		m_compare->addItem(tr(items[i].text), items[i].compare);
	/* an "unknown initial value" first scan is what Cheat Engine starts with for a value you cannot see */
	const int at = m_compare->findData(keep);

	m_compare->setCurrentIndex(at >= 0 ? at : 0);
	m_compare->blockSignals(false);
	m_scanButton->setText(scanning ? tr("Next scan") : tr("First scan"));
	m_type->setEnabled(!scanning);
	m_scanning = scanning;
}

void CheatsView::OnCompareChanged()
{
	const int compare = m_compare->currentData().toInt();
	const bool needsValue = compare == CHEAT_EQUAL || compare == CHEAT_NOT_EQUAL || compare == CHEAT_GREATER ||
							compare == CHEAT_LESS || compare == CHEAT_BETWEEN || compare == CHEAT_INCREASED_BY ||
							compare == CHEAT_DECREASED_BY;

	m_value->setVisible(needsValue);
	m_value2->setVisible(compare == CHEAT_BETWEEN);
}

bool CheatsView::ParseValue(const QString& text, int type, double* out) const
{
	QString clean = text.trimmed();
	bool ok		  = false;

	if (type == CHEAT_F32)
		*out = clean.toDouble(&ok);
	else if (m_hex->isChecked())
	{
		if (clean.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
			clean = clean.mid(2);
		*out = double(clean.toLongLong(&ok, 16));
	}
	else
		*out = double(clean.toLongLong(&ok, 10));
	return (ok);
}

QString CheatsView::FormatValue(double value, int type) const
{
	if (type == CHEAT_F32)
		return (QString::number(value, 'g', 9));
	return (m_hex->isChecked() && value >= 0 ? QString::number(static_cast<qulonglong>(value), 16).toUpper()
											  : QString::number(value, 'f', 0));
}

void CheatsView::OnScan()
{
	if (!Cheat_Available())
	{
		QMessageBox::information(this, tr("Cheats"), tr("Start a game first: the search works on its RAM."));
		return;
	}
	const int compare = m_compare->currentData().toInt();
	const int type	  = m_scanning ? int(Cheat_ScanType()) : m_type->currentData().toInt();
	double a = 0, b = 0;

	if (!m_value->isHidden() && !ParseValue(m_value->text(), type, &a))
	{
		QMessageBox::warning(this, tr("Cheats"), tr("That is not a valid value for this type."));
		return;
	}
	if (!m_value2->isHidden() && !ParseValue(m_value2->text(), type, &b))
	{
		QMessageBox::warning(this, tr("Cheats"), tr("That is not a valid value for this type."));
		return;
	}
	uint32_t count = 0;

	if (!Cheat_Scan(static_cast<CheatType>(type), static_cast<CheatCompare>(compare), a, b, &count))
	{
		QMessageBox::warning(this, tr("Cheats"), tr("The scan could not run."));
		return;
	}
	FillCompare();
	OnCompareChanged();
	FillHits();
}

void CheatsView::OnNewScan()
{
	Cheat_ScanReset();
	m_hitsTable->setRowCount(0);
	m_hitAddresses.clear();
	FillCompare();
	OnCompareChanged();
	m_status->setText(tr("Pick a type and a comparison, then press First scan."));
}

void CheatsView::FillHits()
{
	const uint32_t total = Cheat_ScanCount();
	QVector<CheatHit> hits(kMaxHits);
	const uint32_t shown = Cheat_Hits(0, hits.data(), kMaxHits);
	const int type		 = int(Cheat_ScanType());

	m_hitsTable->setRowCount(int(shown));
	m_hitAddresses.clear();
	for (uint32_t i = 0; i < shown; i++)
	{
		m_hitAddresses.append(hits[int(i)].address);
		m_hitsTable->setItem(int(i), 0, new QTableWidgetItem(Hex(hits[int(i)].address)));
		m_hitsTable->setItem(int(i), 1, new QTableWidgetItem(FormatValue(hits[int(i)].value, type)));
		m_hitsTable->setItem(int(i), 2, new QTableWidgetItem(FormatValue(hits[int(i)].previous, type)));
	}
	m_status->setText(total > shown ? tr("%1 addresses found; the first %2 are listed. Change the value in the game and "
										 "scan again to narrow it down.")
											.arg(total)
											.arg(shown)
									: tr("%1 addresses found.").arg(total));
}

void CheatsView::OnAddHits()
{
	const int type = int(Cheat_ScanType());

	for (QTableWidgetItem* item : m_hitsTable->selectedItems())
	{
		if (item->column() != 0 || item->row() >= m_hitAddresses.size())
			continue;
		const unsigned address = m_hitAddresses.at(item->row());
		double now			   = 0;

		Cheat_Read(address, static_cast<CheatType>(type), &now);
		Cheat_Add(address, static_cast<CheatType>(type), now, false, "");
	}
	RebuildTable();
}

void CheatsView::OnAddManual()
{
	bool ok = false;
	const QString text =
		QInputDialog::getText(this, tr("Add address"), tr("Address (hex):"), QLineEdit::Normal, QStringLiteral("0"), &ok);

	if (!ok || text.trimmed().isEmpty())
		return;
	QString clean = text.trimmed();

	if (clean.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
		clean = clean.mid(2);
	const unsigned address = clean.toUInt(&ok, 16);

	if (!ok)
		return;
	const int type = m_type->currentData().toInt();
	double now	   = 0;

	Cheat_Read(address, static_cast<CheatType>(type), &now);
	if (Cheat_Add(address, static_cast<CheatType>(type), now, false, "") < 0)
		QMessageBox::warning(this, tr("Cheats"), tr("The table is full."));
	RebuildTable();
}

void CheatsView::OnRemove()
{
	QVector<int> rows;

	for (QTableWidgetItem* item : m_cheatTable->selectedItems())
		if (item->column() == 0)
			rows.append(item->row());
	std::sort(rows.begin(), rows.end(), [](int a, int b) { return a > b; }); /* from the end, so indices hold */
	for (int row : rows)
		Cheat_Remove(row);
	RebuildTable();
}

void CheatsView::OnSave()
{
	const QString path = QFileDialog::getSaveFileName(this, tr("Save cheat table"), QStringLiteral("cheats.cht"),
													  tr("Cheat tables (*.cht)"));

	if (path.isEmpty())
		return;
	if (!Cheat_SaveTable(path.toUtf8().constData()))
		QMessageBox::warning(this, tr("Cheats"), tr("The file could not be written."));
}

void CheatsView::OnLoad()
{
	const QString path = QFileDialog::getOpenFileName(this, tr("Load cheat table"), QString(), tr("Cheat tables (*.cht)"));

	if (path.isEmpty())
		return;
	const int n = Cheat_LoadTable(path.toUtf8().constData());

	if (n < 0)
		QMessageBox::warning(this, tr("Cheats"), tr("The file could not be read."));
	RebuildTable();
}

void CheatsView::RebuildTable()
{
	m_updating = true;
	m_cheatTable->setRowCount(Cheat_TableCount());
	for (int i = 0; i < Cheat_TableCount(); i++)
	{
		CheatEntry e;
		double now = 0;

		if (!Cheat_Entry(i, &e))
			continue;
		Cheat_Read(e.address, e.type, &now);
		QTableWidgetItem* hold = new QTableWidgetItem();
		hold->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
		hold->setCheckState(e.frozen ? Qt::Checked : Qt::Unchecked);
		QTableWidgetItem* name = new QTableWidgetItem(QString::fromUtf8(e.name));
		QTableWidgetItem* addr = new QTableWidgetItem(Hex(e.address));
		QTableWidgetItem* type = new QTableWidgetItem(tr(kTypeNames[e.type]));
		QTableWidgetItem* cur  = new QTableWidgetItem(FormatValue(now, e.type));
		QTableWidgetItem* val  = new QTableWidgetItem(FormatValue(e.value, e.type));

		for (QTableWidgetItem* readOnly : {addr, type, cur})
			readOnly->setFlags(readOnly->flags() & ~Qt::ItemIsEditable);
		m_cheatTable->setItem(i, 0, hold);
		m_cheatTable->setItem(i, 1, name);
		m_cheatTable->setItem(i, 2, addr);
		m_cheatTable->setItem(i, 3, type);
		m_cheatTable->setItem(i, 4, cur);
		m_cheatTable->setItem(i, 5, val);
	}
	m_updating = false;
}

void CheatsView::OnTableChanged(QTableWidgetItem* item)
{
	if (m_updating || !item)
		return;
	const int row = item->row();
	CheatEntry e;

	if (!Cheat_Entry(row, &e))
		return;
	if (item->column() == 0)
		Cheat_SetFrozen(row, item->checkState() == Qt::Checked);
	else if (item->column() == 1)
		Cheat_SetName(row, item->text().toUtf8().constData());
	else if (item->column() == 5)
	{
		double value = 0;

		if (ParseValue(item->text(), e.type, &value))
			Cheat_SetValue(row, value);
		else
			RebuildTable(); /* put the old value back */
	}
}

void CheatsView::Refresh()
{
	const bool available = Cheat_Available();

	if (Cheat_Scanning() != m_scanning)
	{
		FillCompare();
		OnCompareChanged();
	}
	if (!available)
	{
		m_status->setText(tr("Start a game to search its memory."));
		return;
	}
	if (!m_filled)
	{
		/* the natural size of each console's values: 16 bits on the V.Smile, 32 on the V.Flash */
		m_type->setCurrentIndex(Core_GetConsole() == CONSOLE_VFLASH ? CHEAT_U32 : CHEAT_U16);
		m_filled = true;
		if (!Cheat_Scanning())
			m_status->setText(tr("Pick a type and a comparison, then press First scan."));
	}
	/* live values of what is on screen */
	if (Cheat_Scanning())
	{
		const CheatType type = Cheat_ScanType();

		for (int i = 0; i < m_hitAddresses.size(); i++)
		{
			double now = 0;

			if (Cheat_Read(m_hitAddresses.at(i), type, &now) && m_hitsTable->item(i, 1))
				m_hitsTable->item(i, 1)->setText(FormatValue(now, int(type)));
		}
	}
	if (m_cheatTable->rowCount() != Cheat_TableCount())
		RebuildTable();
	m_updating = true;
	for (int i = 0; i < m_cheatTable->rowCount(); i++)
	{
		CheatEntry e;
		double now = 0;

		if (Cheat_Entry(i, &e) && Cheat_Read(e.address, e.type, &now) && m_cheatTable->item(i, 4))
			m_cheatTable->item(i, 4)->setText(FormatValue(now, e.type));
	}
	m_updating = false;
}
