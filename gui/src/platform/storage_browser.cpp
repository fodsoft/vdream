// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "storage_browser.h"
#include "android_storage.h"
#include "mobile.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

StorageBrowser::StorageBrowser(Mode mode, const QString& title, const QString& start, const QStringList& patterns,
							   QWidget* parent)
	: QDialog(parent), m_mode(mode), m_patterns(patterns)
{
	setWindowTitle(title);
	resize(520, 680);

	m_back = new QToolButton(this);
	m_back->setIcon(Mobile::Icon(Mobile::Glyph::Back));
	m_back->setIconSize(QSize(26, 26));
	connect(m_back, &QToolButton::clicked, this, &StorageBrowser::OnBack);

	QLabel* heading = new QLabel(title, this);
	heading->setObjectName("MobileTitle");
	heading->setWordWrap(true);

	QHBoxLayout* top = new QHBoxLayout();
	top->addWidget(m_back);
	top->addWidget(heading, 1);

	/* Without the permission Android hides everything outside the app's own folder. */
	m_access = new QWidget(this);
	m_access->setObjectName("AccessBanner");
	m_access->setAttribute(Qt::WA_StyledBackground, true);
	QLabel* accessText = new QLabel(tr("V.Dream needs access to all your files to read games and BIOS from your "
									   "storage, SD card or USB drive."),
									m_access);
	accessText->setWordWrap(true);
	QPushButton* allow = new QPushButton(tr("Allow access"), m_access);
	allow->setObjectName("Primary");
	connect(allow, &QPushButton::clicked, this, []() { AndroidStorage::RequestAllFilesAccess(); });
	QVBoxLayout* accessLayout = new QVBoxLayout(m_access);
	accessLayout->addWidget(accessText);
	accessLayout->addWidget(allow);

	m_volume = new QComboBox(this);
	for (const AndroidStorage::Volume& volume : AndroidStorage::Volumes())
		m_volume->addItem(volume.label, volume.path);
	connect(m_volume, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &StorageBrowser::OnVolumeChanged);

	m_path = new QLabel(this);
	m_path->setObjectName("MobilePath");
	m_path->setWordWrap(true);

	m_list = new QListWidget(this);
	m_list->setIconSize(QSize(28, 28));
	m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
	Mobile::Touch(m_list);
	connect(m_list, &QListWidget::itemClicked, this, &StorageBrowser::OnItemClicked);

	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->addLayout(top);
	layout->addWidget(m_access);
	layout->addWidget(m_volume);
	layout->addWidget(m_path);
	layout->addWidget(m_list, 1);

	if (m_mode == Mode::File && !m_patterns.isEmpty())
	{
		m_all = new QCheckBox(tr("Show all files"), this);
		connect(m_all, &QCheckBox::toggled, this, [this]() { Fill(); });
		layout->addWidget(m_all);
	}

	QPushButton* cancel = new QPushButton(tr("Cancel"), this);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	QHBoxLayout* buttons = new QHBoxLayout();
	buttons->addWidget(cancel, 1);
	if (m_mode == Mode::Folder)
	{
		m_choose = new QPushButton(tr("Use this folder"), this);
		m_choose->setObjectName("Primary");
		connect(m_choose, &QPushButton::clicked, this, &StorageBrowser::OnChoose);
		buttons->addWidget(m_choose, 2);
	}
	layout->addLayout(buttons);

	connect(qApp, &QGuiApplication::applicationStateChanged, this,
			[this](Qt::ApplicationState state)
			{
				if (state == Qt::ApplicationActive)
					RefreshAccess();
			});

	/* where it opens: the folder asked for if it exists, else the start of the first storage */
	QString begin = start;

	if (QFileInfo(begin).isFile())
		begin = QFileInfo(begin).absolutePath();
	if (begin.isEmpty() || !QDir(begin).exists())
		begin = m_volume->count() ? m_volume->itemData(0).toString() : QDir::homePath();
	for (int i = 0; i < m_volume->count(); i++)
	{
		const QString root = m_volume->itemData(i).toString();

		if (begin == root || begin.startsWith(root + QLatin1Char('/')))
		{
			QSignalBlocker block(m_volume);

			m_volume->setCurrentIndex(i);
			break;
		}
	}
	RefreshAccess();
	Go(begin);
	if (Mobile::Enabled())
		setWindowState(Qt::WindowMaximized);
}

bool StorageBrowser::AtRoot() const
{
	for (int i = 0; i < m_volume->count(); i++)
		if (QDir::cleanPath(m_dir) == QDir::cleanPath(m_volume->itemData(i).toString()))
			return (true);
	return (false);
}

void StorageBrowser::Go(const QString& path)
{
	m_dir = QDir::cleanPath(path);
	m_path->setText(m_dir);
	Fill();
}

void StorageBrowser::Fill()
{
	m_list->clear();

	const QDir dir(m_dir);

	if (!dir.isReadable())
	{
		QListWidgetItem* item = new QListWidgetItem(tr("This folder cannot be read."), m_list);

		item->setFlags(Qt::NoItemFlags);
		return;
	}

	const bool files = m_mode == Mode::File;
	const bool all	 = !m_all || m_all->isChecked();
	const QFileInfoList entries =
		dir.entryInfoList(files ? QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot : QDir::Dirs | QDir::NoDotAndDotDot,
						  QDir::DirsFirst | QDir::IgnoreCase | QDir::Name);

	for (const QFileInfo& entry : entries)
	{
		if (!entry.isDir() && !all && !QDir::match(m_patterns, entry.fileName()))
			continue;

		QListWidgetItem* item = new QListWidgetItem(
			Mobile::Icon(entry.isDir() ? Mobile::Glyph::Folder : Mobile::Glyph::File, 28), entry.fileName(), m_list);

		item->setData(Qt::UserRole, entry.absoluteFilePath());
		item->setData(Qt::UserRole + 1, entry.isDir());
		item->setSizeHint(QSize(0, 56));
	}
	if (m_list->count() == 0)
	{
		QListWidgetItem* item = new QListWidgetItem(files ? tr("Nothing to show here.") : tr("No folders here."), m_list);

		item->setFlags(Qt::NoItemFlags);
	}
	m_list->scrollToTop();
}

void StorageBrowser::OnBack()
{
	if (AtRoot())
	{
		reject();
		return;
	}
	Go(QFileInfo(m_dir).absolutePath());
}

void StorageBrowser::OnVolumeChanged(int index)
{
	if (index >= 0)
		Go(m_volume->itemData(index).toString());
}

void StorageBrowser::OnItemClicked(QListWidgetItem* item)
{
	const QString path = item->data(Qt::UserRole).toString();

	if (path.isEmpty())
		return;
	if (item->data(Qt::UserRole + 1).toBool())
	{
		Go(path);
		return;
	}
	m_result = path;
	accept();
}

void StorageBrowser::OnChoose()
{
	m_result = m_dir;
	accept();
}

/* Back from the system screen where the permission is given: the banner goes and the folder is listed again. */
void StorageBrowser::RefreshAccess()
{
	const bool allowed = AndroidStorage::HasAllFilesAccess();

	m_access->setVisible(!allowed);
	if (!m_dir.isEmpty())
		Fill();
}
