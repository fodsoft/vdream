// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "platform/dialogs.h"
#include "library_view.h"
#include "app_paths.h"
#include "cover_delegate.h"
#include "cover_store.h"
#include "library_delegate.h"
#include "library_model.h"
#include "settings/settings_manager.h"
#include "platform/android_storage.h"
#include "platform/file_picker.h"
#include "platform/mobile.h"
#include "tools/game_shortcut.h"
#include <QAction>
#include <QEvent>
#include <QButtonGroup>
#include <QCheckBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QCoreApplication>
#include <QLabel>
#include <QPixmap>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSlider>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QToolButton>
#include <QMouseEvent>
#include <QTimer>
#include <QUrl>
#include <functional>
#include <QVBoxLayout>

LibraryView::LibraryView(Console console, QWidget* parent) : QWidget(parent), m_console(console)
{
	m_sourceModel = new LibraryModel(console, this);

	m_proxyModel = new QSortFilterProxyModel(this);
	m_proxyModel->setSourceModel(m_sourceModel);
	m_proxyModel->setFilterCaseSensitivity(Qt::CaseInsensitive);
	m_proxyModel->setFilterRole(Qt::DisplayRole);

	m_searchBox = new QLineEdit(this);
	m_searchBox->setPlaceholderText(tr("Search games..."));
	m_searchBox->setClearButtonEnabled(true);
	connect(m_searchBox, &QLineEdit::textChanged, this, &LibraryView::OnSearchTextChanged);

	/* List / Covers */
	m_listButton = new QToolButton(this);
	m_coversButton = new QToolButton(this);
	m_listButton->setText(tr("List"));
	m_coversButton->setText(tr("Covers"));
	for (QToolButton* b : {m_listButton, m_coversButton})
	{
		b->setCursor(Qt::PointingHandCursor);
		b->setCheckable(true);
		b->setAutoRaise(false);
	}
	auto* modeGroup = new QButtonGroup(this);
	modeGroup->setExclusive(true);
	modeGroup->addButton(m_listButton);
	modeGroup->addButton(m_coversButton);

	/* Vertical / Square, only meaningful for covers */
	m_shapeButton = new QToolButton(this);
	m_shapeButton->setCheckable(true);
	m_shapeButton->setCursor(Qt::PointingHandCursor);
	m_shapeButton->setToolTip(tr("Switch between vertical and square covers"));

	m_sizeSlider = new QSlider(Qt::Horizontal, this);
	m_sizeSlider->setRange(80, 400);
	m_sizeSlider->setFixedWidth(110);
	m_sizeSlider->setToolTip(tr("Cover size. The covers also stretch to fill the window."));
	m_radiusSlider = new QSlider(Qt::Horizontal, this);
	m_radiusSlider->setRange(0, 60);
	m_radiusSlider->setFixedWidth(80);
	m_radiusSlider->setToolTip(tr("Corner radius"));

	m_coverControls = new QWidget(this);
	auto* coverLayout = new QHBoxLayout(m_coverControls);
	coverLayout->setContentsMargins(0, 0, 0, 0);
	coverLayout->setSpacing(6);
	coverLayout->addWidget(m_shapeButton);
	coverLayout->addWidget(new QLabel(tr("Size"), m_coverControls));
	coverLayout->addWidget(m_sizeSlider);
	coverLayout->addWidget(new QLabel(tr("Corners"), m_coverControls));
	coverLayout->addWidget(m_radiusSlider);

	m_recursiveBox = new QCheckBox(tr("Subfolders"), this);
	m_recursiveBox->setToolTip(tr("Also look for games inside the subfolders of the ROM folder"));
	m_recursiveBox->setChecked(SettingsManager::Instance().RecursiveScan());
	connect(m_recursiveBox, &QCheckBox::toggled, this, &LibraryView::RecursiveToggled);

	m_scanLabel = new QLabel(this);
	m_scanLabel->setObjectName("ScanStatus");
	m_scanLabel->hide();

	QPushButton* rescanButton = new QPushButton(tr("Refresh"), this);
	rescanButton->setToolTip(tr("Rescan the ROM folder"));
	connect(rescanButton, &QPushButton::clicked, this, &LibraryView::RescanLibrary);

	QHBoxLayout* toolbar = new QHBoxLayout();
	toolbar->addWidget(m_searchBox, 1);
	toolbar->addWidget(m_listButton);
	toolbar->addWidget(m_coversButton);
	toolbar->addWidget(m_coverControls);
	toolbar->addWidget(m_recursiveBox);
	toolbar->addWidget(m_scanLabel);
	toolbar->addWidget(rescanButton);

#ifdef VDREAM_MOBILE_UI
	/* the phone keeps the search box: the view, the rescan and the folders are in the app bar's menus */
	for (QWidget* w : {static_cast<QWidget*>(m_listButton), static_cast<QWidget*>(m_coversButton),
					   static_cast<QWidget*>(m_coverControls), static_cast<QWidget*>(m_recursiveBox),
					   static_cast<QWidget*>(rescanButton)})
		w->hide();
#endif

	m_listView = new QListView(this);
	m_listView->setObjectName("GameList");
	m_listView->setModel(m_proxyModel);
	m_listDelegate = new LibraryDelegate(m_listView);
	m_coverDelegate = new CoverDelegate(m_sourceModel, m_proxyModel, m_listView);
	m_listView->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_listView->setSelectionMode(QAbstractItemView::SingleSelection);
	m_listView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
	m_listView->setMouseTracking(true);
	m_listView->setFrameShape(QFrame::NoFrame);
	m_listView->setContextMenuPolicy(Qt::CustomContextMenu);
	m_listView->setResizeMode(QListView::Adjust);
	/* The grid is sized from the viewport, which is only final after the layout ran. */
	m_listView->viewport()->installEventFilter(this);
#ifdef VDREAM_MOBILE_UI
	/* a tap plays the game, a long press opens its menu */
	Mobile::Touch(m_listView);
	m_pressTimer = new QTimer(this);
	m_pressTimer->setSingleShot(true);
	m_pressTimer->setInterval(550);
	connect(m_pressTimer, &QTimer::timeout, this,
			[this]()
			{
				if (!m_listView->indexAt(m_pressPos).isValid())
					return;
				m_longPressed = true;
				OnContextMenu(m_pressPos);
			});
	connect(m_listView, &QListView::clicked, this,
			[this](const QModelIndex& index)
			{
				if (m_longPressed)
				{
					m_longPressed = false;
					return;
				}
				OnItemActivated(index);
				m_listView->clearSelection();
			});
#else
	connect(m_listView, &QListView::activated, this, &LibraryView::OnItemActivated);
	connect(m_listView, &QListView::doubleClicked, this, &LibraryView::OnItemActivated);
#endif
	connect(m_listView, &QWidget::customContextMenuRequested, this, &LibraryView::OnContextMenu);

	/* A cover that finished loading repaints the grid; a broken one does not ask again. */
	connect(&CoverStore::Instance(), &CoverStore::CoversChanged, m_listView->viewport(),
			qOverload<>(&QWidget::update));

	m_pages = new QStackedWidget(this);
	m_pages->addWidget(m_listView);
	BuildEmptyPage();

	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->setContentsMargins(12, 10, 12, 10);
	layout->addLayout(toolbar);
	layout->addWidget(m_pages, 1);

	connect(m_listButton, &QToolButton::clicked, this,
			[this]()
			{
				SettingsManager::Instance().SetLibraryViewMode("list");
				emit LookChanged();
			});
	connect(m_coversButton, &QToolButton::clicked, this,
			[this]()
			{
				SettingsManager::Instance().SetLibraryViewMode("covers");
				emit LookChanged();
			});
	connect(m_shapeButton, &QToolButton::clicked, this,
			[this]()
			{
				SettingsManager::Instance().SetCoverShape(m_shapeButton->isChecked() ? "square" : "vertical");
				emit LookChanged();
			});
	connect(m_sizeSlider, &QSlider::valueChanged, this,
			[this](int v)
			{
				SettingsManager::Instance().SetCoverSize(v);
				emit LookChanged();
			});
	connect(m_radiusSlider, &QSlider::valueChanged, this,
			[this](int v)
			{
				SettingsManager::Instance().SetCoverRadius(v);
				emit LookChanged();
			});

	connect(m_sourceModel, &LibraryModel::ScanStateChanged, this, &LibraryView::OnScanStateChanged);
	connect(m_proxyModel, &QAbstractItemModel::modelReset, this, &LibraryView::UpdateEmptyState);
	connect(m_proxyModel, &QAbstractItemModel::rowsInserted, this, &LibraryView::UpdateEmptyState);
	connect(m_proxyModel, &QAbstractItemModel::rowsRemoved, this, &LibraryView::UpdateEmptyState);
	connect(m_proxyModel, &QAbstractItemModel::layoutChanged, this, &LibraryView::UpdateEmptyState);

	ApplyLookFromSettings();
	UpdateEmptyState();
}

/* The centre of the tab when there is nothing to list: a short sentence and the
 * button(s) that put games there. */
void LibraryView::BuildEmptyPage()
{
	QWidget* page = new QWidget(m_pages);
	auto* outer   = new QVBoxLayout(page);

	m_emptyIcon = new QLabel(page);
	m_emptyIcon->setFixedSize(56, 56);
	m_emptyIcon->setScaledContents(true);
	m_emptyText = new QLabel(page);
	m_emptyText->setObjectName("EmptyLibraryHint");
	m_emptyText->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
	m_emptyText->setWordWrap(true);

	QWidget* hint	 = new QWidget(page);
	auto* hintLayout = new QHBoxLayout(hint);
	hintLayout->setContentsMargins(0, 0, 0, 0);
	hintLayout->setSpacing(14);
	hintLayout->addWidget(m_emptyIcon);
	hintLayout->addWidget(m_emptyText);

	m_emptyButtons  = new QWidget(page);
	m_emptyButtonLayout = new QVBoxLayout(m_emptyButtons);
	m_emptyButtonLayout->setContentsMargins(0, 8, 0, 0);
	m_emptyButtonLayout->setSpacing(8);

	outer->addStretch(1);
	outer->addWidget(hint, 0, Qt::AlignHCenter);
	outer->addWidget(m_emptyButtons, 0, Qt::AlignHCenter);
	outer->addStretch(1);
	m_pages->addWidget(page);
}

void LibraryView::AddFolderFor(Console console)
{
	const QString start = SettingsManager::Instance().RomFolder(console);
	const QString dir = FilePicker::Folder(
		this, tr("Choose the %1 ROMs folder").arg(QString::fromUtf8(Console_Name(console))), start);

	if (dir.isEmpty())
		return;
	QStringList folders = SettingsManager::Instance().RomFolders(console);

	if (!folders.contains(dir))
		folders << dir;
	SettingsManager::Instance().SetRomFolders(console, folders);
	SettingsManager::Instance().Sync();
	emit RomFolderChanged();
}

void LibraryView::OnScanStateChanged()
{
	const bool scanning = m_sourceModel->Scanning();

	m_scanLabel->setVisible(scanning);
	if (scanning)
		m_scanLabel->setText(m_sourceModel->ScanDone() > 0
								 ? tr("Checking games... %1").arg(m_sourceModel->ScanDone())
								 : tr("Looking for games..."));
	UpdateEmptyState();
}

void LibraryView::UpdateEmptyState()
{
	const bool empty = m_proxyModel->rowCount() == 0;

	m_pages->setCurrentIndex(empty ? 1 : 0);
	if (!empty)
		return;

	while (QLayoutItem* item = m_emptyButtonLayout->takeAt(0))
	{
		delete item->widget();
		delete item;
	}

	if (m_sourceModel->rowCount() > 0) /* games exist, the search hides them all */
	{
		m_emptyText->setText(tr("Nothing matches \"%1\".").arg(m_searchBox->text()));
		m_emptyButtons->hide();
		return;
	}

	const char* iconName = "vdcore";

	if (m_console == CONSOLE_VSMILE)
		iconName = "vsmile";
	else if (m_console == CONSOLE_VSMILEBABY)
		iconName = "vsmilebaby";
	else if (m_console == CONSOLE_VFLASH)
		iconName = "vflash";
	m_emptyIcon->setPixmap(QPixmap(AppPaths::AssetDir() + "/img/" + iconName + ".png"));
	if (m_sourceModel->Scanning()) /* the answer is not in yet: no "add a folder" prompt */
	{
		m_emptyText->setText(tr("Looking for games..."));
		m_emptyButtons->hide();
		return;
	}
	m_emptyButtons->show();
	m_emptyText->setText(m_console == CONSOLE_NONE
							 ? tr("No games yet")
							 : tr("No games yet for %1").arg(QString::fromUtf8(Console_Name(m_console))));

	/* Android shows nothing outside the app's own folder until the user allows access to the files */
	if (!AndroidStorage::HasAllFilesAccess())
	{
		QPushButton* allow = new QPushButton(tr("Allow access to files"), m_emptyButtons);

		allow->setObjectName("Primary");
		allow->setMinimumWidth(240);
		connect(allow, &QPushButton::clicked, this, []() { AndroidStorage::RequestAllFilesAccess(); });
		m_emptyButtonLayout->addWidget(allow);
		m_emptyText->setText(tr("V.Dream needs access to your files to find the games on your storage, SD card or USB "
								"drive."));
	}

	auto addButton = [this](const QString& text, Console console)
	{
		QPushButton* b = new QPushButton(text, m_emptyButtons);

		b->setMinimumWidth(240);
		connect(b, &QPushButton::clicked, this, [this, console]() { AddFolderFor(console); });
		m_emptyButtonLayout->addWidget(b);
	};

	if (m_console == CONSOLE_NONE)
	{
		addButton(tr("Add V.Smile ROMs folder"), CONSOLE_VSMILE);
		addButton(tr("Add V.Smile Baby ROMs folder"), CONSOLE_VSMILEBABY);
		addButton(tr("Add V.Flash ROMs folder"), CONSOLE_VFLASH);
	}
	else
		addButton(tr("Add ROM folder for %1").arg(QString::fromUtf8(Console_Name(m_console))), m_console);
}

void LibraryView::OnSearchTextChanged(const QString& text)
{
	/* Plain "contains", so titles like "Scooby-Doo!" search as typed. */
	m_proxyModel->setFilterRegularExpression(QRegularExpression::escape(text));
}

void LibraryView::OnItemActivated(const QModelIndex& index)
{
	if (!index.isValid())
		return;

	const GameEntry& entry = m_sourceModel->EntryAt(m_proxyModel->mapToSource(index).row());

	emit GameLaunchRequested(entry.filePath, entry.console);
}

void LibraryView::OnContextMenu(const QPoint& pos)
{
	const QModelIndex index = m_listView->indexAt(pos);

	if (!index.isValid())
		return;

	const GameEntry entry = m_sourceModel->EntryAt(m_proxyModel->mapToSource(index).row());
	const CoverStore::Shape shape = SettingsManager::Instance().CoverShape() == "square" ? CoverStore::Square : CoverStore::Vertical;

	/* the same rows in a menu on the desktop and in a sheet from the bottom on the phone */
	struct Row
	{
		QString text;
		std::function<void()> run;
		bool enabled   = true;
		bool separator = false;
	};
	QList<Row> rows;

	rows.append({tr("Play"), [this, entry]() { emit GameLaunchRequested(entry.filePath, entry.console); }});
	rows.append({tr("Game Properties..."), [this, entry]() { emit GamePropertiesRequested(entry.filePath, entry.console); }});
	rows.append({tr("Rename..."),
				 [this, entry]()
				 {
					 bool ok			= false;
					 const QString name = Dialogs::GetText(
						 this, tr("Rename"),
						 tr("Name shown in the library (the file keeps its name).\nLeave it empty to use the file name:"),
						 QLineEdit::Normal, entry.title, &ok);

					 if (!ok)
						 return;
					 SettingsManager::Instance().SetGameTitle(entry.filePath, name);
					 SettingsManager::Instance().Sync();
					 emit TitlesChanged();
				 }});
#ifndef VDREAM_MOBILE_UI
	rows.append({tr("Show in folder"),
				 [entry]() { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(entry.filePath).absolutePath())); }});
#endif
	rows.append({tr("Create shortcut..."), [this, entry]() { GameShortcut::Run(this, entry.title, entry.filePath, entry.console); }});
	rows.append({tr("Set %1 cover...").arg(CoverStore::ShapeName(shape)),
				 [this, entry, shape]()
				 {
					 const QString file = FilePicker::File(this, tr("Choose a cover for %1").arg(entry.title), QString(),
														   tr("Pictures (*.png *.jpg *.jpeg *.webp *.bmp)"));
					 QString error;

					 if (file.isEmpty())
						 return;
					 if (!CoverStore::Instance().SetCover(entry, shape, file, &error))
						 Dialogs::Warning(this, tr("Cover not set"), error);
				 },
				 true, true});
	rows.append({tr("Remove cover"), [entry, shape]() { CoverStore::Instance().RemoveCover(entry, shape); },
				 !CoverStore::Instance().FindFile(entry, shape).isEmpty()});

#ifdef VDREAM_MOBILE_UI
	QList<Mobile::SheetItem> items;

	for (const Row& row : rows)
		items.append({QIcon(), row.text, row.run, row.enabled, row.separator});
	Mobile::Sheet(this, entry.title, items);
#else
	QMenu menu(this);

	for (const Row& row : rows)
	{
		if (row.separator)
			menu.addSeparator();
		QAction* action = menu.addAction(row.text, this, row.run);

		action->setEnabled(row.enabled);
	}
	menu.exec(m_listView->viewport()->mapToGlobal(pos));
#endif
}

void LibraryView::SetRecursiveChecked(bool recursive)
{
	QSignalBlocker block(m_recursiveBox);

	m_recursiveBox->setChecked(recursive);
}

void LibraryView::RescanLibrary()
{
	m_sourceModel->Rescan();
}

void LibraryView::ReloadTitles()
{
	m_sourceModel->ReloadTitles();
}

/* Reads the look from vdream.ini; called after any tab changed it, so all four follow. */
void LibraryView::ApplyLookFromSettings()
{
	const SettingsManager& s = SettingsManager::Instance();
	const bool covers   = s.LibraryViewMode() == "covers";
	const bool square   = s.CoverShape() == "square";

	m_coversMode = covers;
	for (QWidget* w : {static_cast<QWidget*>(m_listButton), static_cast<QWidget*>(m_coversButton),
					   static_cast<QWidget*>(m_shapeButton), static_cast<QWidget*>(m_sizeSlider),
					   static_cast<QWidget*>(m_radiusSlider)})
		w->blockSignals(true);
	m_listButton->setChecked(!covers);
	m_coversButton->setChecked(covers);
	m_shapeButton->setChecked(square);
	m_shapeButton->setText(square ? tr("Square") : tr("Vertical"));
	m_sizeSlider->setValue(s.CoverSize());
	m_radiusSlider->setValue(s.CoverRadius());
	for (QWidget* w : {static_cast<QWidget*>(m_listButton), static_cast<QWidget*>(m_coversButton),
					   static_cast<QWidget*>(m_shapeButton), static_cast<QWidget*>(m_sizeSlider),
					   static_cast<QWidget*>(m_radiusSlider)})
		w->blockSignals(false);

	m_coverDelegate->SetShape(square ? CoverStore::Square : CoverStore::Vertical);
	m_coverDelegate->SetRadius(s.CoverRadius());
	m_coverControls->setVisible(covers && !Mobile::Enabled());

	if (covers)
	{
		m_listView->setViewMode(QListView::IconMode);
		m_listView->setMovement(QListView::Static);
		m_listView->setWrapping(true);
		m_listView->setUniformItemSizes(true);
		m_listView->setSpacing(0);
		m_listView->setItemDelegate(m_coverDelegate);
	}
	else
	{
		m_listView->setViewMode(QListView::ListMode);
		m_listView->setGridSize(QSize());
		m_listView->setWrapping(false);
		m_listView->setUniformItemSizes(false);
		m_listView->setItemDelegate(m_listDelegate);
	}
	UpdateLayoutForSize();
}

/* Covers are laid out as many per row as fit at the chosen size, then widened
 * to use the whole row, so they follow the window as it is resized. */
void LibraryView::UpdateLayoutForSize()
{
	/* Always leave room for the scrollbar: when it appears the viewport shrinks, and a
	 * grid sized to the wider viewport would drop a column and leave a gap. */
	const int viewport = m_listView->viewport()->width() -
						 (m_listView->verticalScrollBar()->isVisible() ? 0 : m_listView->verticalScrollBar()->sizeHint().width()) - 24;

	if (m_coversMode && viewport > 0)
	{
		const SettingsManager& s = SettingsManager::Instance();
		const bool square   = s.CoverShape() == "square";
		const int pad    = 8;
		const int columns   = qMax(1, viewport / (s.CoverSize() + pad));
		const int cellW    = viewport / columns;
		const int boxW    = cellW - pad;
		const int boxH    = square ? boxW : static_cast<int>(boxW * 1.4);
		const int titleH   = QFontMetrics(font()).lineSpacing() * 2 + 8;
		const QSize cell(cellW, boxH + titleH + pad);

		m_coverDelegate->SetCell(cell);
		m_listView->setGridSize(cell);
	}
	m_listView->doItemsLayout();
	m_listView->viewport()->update();
}

void LibraryView::resizeEvent(QResizeEvent* event)
{
	QWidget::resizeEvent(event);
	/* Below this width the cover sliders would crowd the search box. */
	m_coverControls->setVisible(m_coversMode && width() > 760 && !Mobile::Enabled());
	m_recursiveBox->setVisible(width() > 520 && !Mobile::Enabled());
	UpdateLayoutForSize();
}

bool LibraryView::eventFilter(QObject* watched, QEvent* event)
{
	if (watched == m_listView->viewport() && event->type() == QEvent::Resize && m_coversMode)
		QMetaObject::invokeMethod(this, &LibraryView::UpdateLayoutForSize, Qt::QueuedConnection);
#ifdef VDREAM_MOBILE_UI
	else if (watched == m_listView->viewport() && event->type() == QEvent::MouseButtonPress)
	{
		m_longPressed = false;
		m_pressPos	  = static_cast<QMouseEvent*>(event)->position().toPoint();
		m_pressTimer->start();
	}
	else if (watched == m_listView->viewport() && event->type() == QEvent::MouseButtonRelease)
		m_pressTimer->stop();
#endif
	else if (watched == m_listView->viewport() && event->type() == QEvent::MouseMove)
	{
#ifdef VDREAM_MOBILE_UI
		/* a finger that moved is scrolling, not pressing */
		if ((static_cast<QMouseEvent*>(event)->position().toPoint() - m_pressPos).manhattanLength() > 16)
			m_pressTimer->stop();
#endif
		const QPoint pos = static_cast<QMouseEvent*>(event)->position().toPoint();

		m_listView->viewport()->setCursor(m_listView->indexAt(pos).isValid() ? Qt::PointingHandCursor : Qt::ArrowCursor);
	}
	return QWidget::eventFilter(watched, event);
}
