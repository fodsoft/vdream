// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "platform/dialogs.h"
#include "disc_fs_dialog.h"
#include <QApplication>
#include <QComboBox>
#include <QImage>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QSoundEffect>
#include <QSpinBox>
#include <QSplitter>
#include <QTemporaryFile>
#include <QUrl>
#include <QDir>
#include "platform/file_picker.h"
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QStyle>
#include <QTreeWidget>
#include <QVBoxLayout>

extern "C"
{
#include "resources.h"
}

namespace
{
enum Roles
{
	PathRole = Qt::UserRole + 1,
	IsDirRole,
	LoadedRole
};

QString HumanSize(quint64 bytes)
{
	if (bytes < 1024)
		return QStringLiteral("%1 B").arg(bytes);
	if (bytes < 1024 * 1024)
		return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
	return QStringLiteral("%1 MB").arg(bytes / 1048576.0, 0, 'f', 2);
}
} // namespace

DiscFsDialog::DiscFsDialog(QWidget* parent, const QString& initialPath) : QDialog(parent)
{
	setWindowTitle(tr("Disc File System"));
	resize(960, 560);

	m_pathEdit = new QLineEdit(this);
	m_pathEdit->setReadOnly(true);
	m_pathEdit->setPlaceholderText(tr("Choose a V.Flash disc image (.cue, .bin, .iso, .chd or an archive with one)"));
	QPushButton* browse = new QPushButton(tr("Open disc..."), this);
	connect(browse, &QPushButton::clicked, this, &DiscFsDialog::Browse);

	m_label = new QLabel(this);

	m_tree = new QTreeWidget(this);
	m_tree->setHeaderLabels({tr("Name"), tr("Size")});
	m_tree->header()->setStretchLastSection(false);
	m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
	connect(m_tree, &QTreeWidget::itemExpanded, this, &DiscFsDialog::Expand);
	connect(m_tree, &QTreeWidget::itemSelectionChanged, this, &DiscFsDialog::UpdateButtons);

	m_extractSelected = new QPushButton(tr("Extract selected..."), this);
	m_extractAll   = new QPushButton(tr("Extract all..."), this);
	m_exportIso    = new QPushButton(tr("Export as .iso..."), this);
	QPushButton* close = new QPushButton(tr("Close"), this);
	connect(m_extractSelected, &QPushButton::clicked, this, &DiscFsDialog::ExtractSelected);
	connect(m_extractAll, &QPushButton::clicked, this, &DiscFsDialog::ExtractAll);
	connect(m_exportIso, &QPushButton::clicked, this, &DiscFsDialog::ExportIso);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);

	m_mode = new QComboBox(this);
	m_mode->addItem(tr("Files as they are"), 0);
	m_mode->addItem(tr("Files as they are + the resources inside them (textures, sounds, video frames)"), 1);
	m_mode->addItem(tr("Converted to modern formats (.ptx > PNG, .snd > WAV, .mjp > AVI), others as they are"), 2);
	m_mode->setCurrentIndex(2);
	m_fps = new QSpinBox(this);
	m_fps->setRange(1, 60);
	m_fps->setValue(15);
	m_fps->setSuffix(tr(" fps"));
	m_fps->setToolTip(
		tr("Frame rate of converted movies; the disc does not say, so adjust it if they play too fast or slow."));

	m_previewImage = new QLabel(this);
	m_previewImage->setAlignment(Qt::AlignCenter);
	m_previewImage->setMinimumSize(240, 180);
	m_previewInfo = new QLabel(this);
	m_previewInfo->setWordWrap(true);
	m_previewText = new QPlainTextEdit(this);
	m_previewText->setReadOnly(true);
	m_previewText->hide();
	m_playButton = new QPushButton(tr("Play sound"), this);
	m_playButton->hide();
	connect(m_playButton, &QPushButton::clicked, this, &DiscFsDialog::PlayPreviewSound);
	connect(m_tree, &QTreeWidget::itemSelectionChanged, this, &DiscFsDialog::ShowPreview);

	QWidget* previewPane	   = new QWidget(this);
	QVBoxLayout* previewLayout = new QVBoxLayout(previewPane);
	previewLayout->addWidget(new QLabel(tr("Preview"), previewPane));
	previewLayout->addWidget(m_previewImage, 1);
	previewLayout->addWidget(m_previewText, 1);
	previewLayout->addWidget(m_playButton);
	previewLayout->addWidget(m_previewInfo);
	QSplitter* splitter = new QSplitter(this);
	splitter->addWidget(m_tree);
	splitter->addWidget(previewPane);
	splitter->setStretchFactor(0, 3);
	splitter->setStretchFactor(1, 2);

	QHBoxLayout* modeRow = new QHBoxLayout();
	modeRow->addWidget(new QLabel(tr("Export:"), this));
	modeRow->addWidget(m_mode, 1);
	modeRow->addWidget(m_fps);

	QHBoxLayout* top = new QHBoxLayout();
	top->addWidget(m_pathEdit, 1);
	top->addWidget(browse);
	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->addLayout(top);
	layout->addWidget(m_label);
	layout->addWidget(splitter, 1);
	layout->addLayout(modeRow);
#ifdef VDREAM_MOBILE_UI
	/* four buttons do not fit in a row on a phone: two by two */
	QGridLayout* bottom = new QGridLayout();
	bottom->addWidget(m_extractSelected, 0, 0);
	bottom->addWidget(m_extractAll, 0, 1);
	bottom->addWidget(m_exportIso, 1, 0);
	bottom->addWidget(close, 1, 1);
	layout->addLayout(bottom);
#else
	QHBoxLayout* bottom = new QHBoxLayout();
	bottom->addWidget(m_extractSelected);
	bottom->addWidget(m_extractAll);
	bottom->addWidget(m_exportIso);
	bottom->addStretch(1);
	bottom->addWidget(close);
	layout->addLayout(bottom);
#endif

	UpdateButtons();
	if (!initialPath.isEmpty())
		OpenDisc(initialPath);
}

DiscFsDialog::~DiscFsDialog()
{
	ClearPreview();
	DiscFs_Close(m_fs);
}

void DiscFsDialog::Browse()
{
	const QString file = FilePicker::File(
		this, tr("Open a V.Flash disc"), QString(),
		tr("Discs (*.cue *.bin *.iso *.img *.chd *.zip *.7z *.rar *.tar *.gz *.xz);;All files (*)"));

	if (!file.isEmpty())
		OpenDisc(file);
}

void DiscFsDialog::OpenDisc(const QString& path)
{
	QApplication::setOverrideCursor(Qt::WaitCursor);
	DiscFs_Close(m_fs);
	m_fs = DiscFs_Open(path.toUtf8().constData());
	m_tree->clear();
	QApplication::restoreOverrideCursor();
	m_pathEdit->setText(path);
	if (!m_fs)
	{
		m_label->setText(tr("This is not a readable V.Flash disc (an ISO 9660 volume)."));
		UpdateButtons();
		return;
	}
	m_label->setText(tr("Volume: %1").arg(QString::fromUtf8(DiscFs_Label(m_fs))));
	FillDirectory(m_tree->invisibleRootItem(), QString());
	UpdateButtons();
}

/* Lists one folder; sub-folders get a placeholder child so they can be expanded, and are read then. */
void DiscFsDialog::FillDirectory(QTreeWidgetItem* parent, const QString& dir)
{
	QVector<CDEntry> entries(4096);
	const int n = DiscFs_List(m_fs, dir.toUtf8().constData(), entries.data(), entries.size());

	for (int i = 0; i < n; i++)
	{
		const CDEntry& e = entries[i];
		const QString name = QString::fromLatin1(e.name);
		auto* item   = new QTreeWidgetItem(parent);

		item->setText(0, name);
		item->setData(0, PathRole, dir.isEmpty() ? name : dir + QLatin1Char('/') + name);
		item->setData(0, IsDirRole, e.is_dir != 0);
		item->setData(0, LoadedRole, false);
		if (e.is_dir)
		{
			item->setIcon(0, style()->standardIcon(QStyle::SP_DirIcon));
			item->addChild(new QTreeWidgetItem()); /* placeholder: makes the arrow appear */
		}
		else
		{
			item->setIcon(0, style()->standardIcon(QStyle::SP_FileIcon));
			item->setText(1, HumanSize(e.size));
			item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
		}
	}
}

void DiscFsDialog::Expand(QTreeWidgetItem* item)
{
	if (!m_fs || !item->data(0, IsDirRole).toBool() || item->data(0, LoadedRole).toBool())
		return;
	qDeleteAll(item->takeChildren());
	FillDirectory(item, item->data(0, PathRole).toString());
	item->setData(0, LoadedRole, true);
}

QString DiscFsDialog::PathOf(const QTreeWidgetItem* item) const
{
	return item->data(0, PathRole).toString();
}

void DiscFsDialog::UpdateButtons()
{
	m_extractSelected->setEnabled(m_fs && !m_tree->selectedItems().isEmpty());
	m_extractAll->setEnabled(m_fs);
	m_exportIso->setEnabled(m_fs);
}

void DiscFsDialog::ClearPreview()
{
	if (m_sound)
		m_sound->stop();
	m_previewImage->clear();
	m_previewImage->show();
	m_previewText->hide();
	m_playButton->hide();
	m_previewInfo->clear();
}

void DiscFsDialog::PlayPreviewSound()
{
	if (m_sound)
	{
		m_sound->stop();
		m_sound->play();
	}
}

/* What the selected file holds, decoded from the disc before anything is written. */
void DiscFsDialog::ShowPreview()
{
	const QList<QTreeWidgetItem*> items = m_tree->selectedItems();

	ClearPreview();
	if (!m_fs || items.size() != 1)
		return;

	const QTreeWidgetItem* item = items.first();
	const QString path			= PathOf(item);

	if (item->data(0, IsDirRole).toBool())
	{
		m_previewInfo->setText(tr("Folder %1").arg(path));
		return;
	}

	uint8_t* data = nullptr;
	size_t size	  = 0;
	ResPreview preview;

	m_previewInfo->setText(item->text(0) + "\n" + item->text(1));
	if (!DiscFs_ReadFile(m_fs, path.toUtf8().constData(), &data, &size, 64u << 20))
	{
		m_previewInfo->setText(m_previewInfo->text() + "\n" + tr("Too large or unreadable to preview."));
		return;
	}
	if (Resources_Preview(item->text(0).toUtf8().constData(), data, size, &preview))
	{
		switch (preview.kind)
		{
			case RES_PREVIEW_IMAGE:
			{
				const QImage image(preview.rgba, int(preview.width), int(preview.height), int(preview.width) * 4,
								   QImage::Format_RGBA8888);

				m_previewImage->setPixmap(QPixmap::fromImage(image).scaled(m_previewImage->size(), Qt::KeepAspectRatio,
																		   Qt::FastTransformation));
				m_previewInfo->setText(m_previewInfo->text() + "\n" +
									   tr("Texture %1 x %2").arg(preview.width).arg(preview.height));
				break;
			}
			case RES_PREVIEW_IMAGE_JPEG:
			case RES_PREVIEW_MOVIE:
			{
				QPixmap pixmap;

				pixmap.loadFromData(preview.jpeg, uint(preview.jpegSize));
				m_previewImage->setPixmap(
					pixmap.scaled(m_previewImage->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
				m_previewInfo->setText(preview.kind == RES_PREVIEW_MOVIE
										   ? m_previewInfo->text() + "\n" +
												 tr("Movie, %1 frames of %2 x %3 (first frame shown)")
													 .arg(preview.frames)
													 .arg(preview.width)
													 .arg(preview.height)
										   : m_previewInfo->text() + "\n" +
												 tr("Picture %1 x %2").arg(preview.width).arg(preview.height));
				break;
			}
			case RES_PREVIEW_SOUND:
			{
				m_soundFile = std::make_unique<QTemporaryFile>(QDir::tempPath() + "/vdream_preview_XXXXXX.wav");
				if (m_soundFile->open())
				{
					m_soundFile->write(reinterpret_cast<const char*>(preview.wav), qint64(preview.wavSize));
					m_soundFile->flush();
					if (!m_sound)
						m_sound = new QSoundEffect(this);
					m_sound->setSource(QUrl::fromLocalFile(m_soundFile->fileName()));
					m_playButton->show();
					m_previewInfo->setText(m_previewInfo->text() + "\n" + tr("Sound"));
				}
				break;
			}
			case RES_PREVIEW_TEXT:
				m_previewImage->hide();
				m_previewText->setPlainText(QString::fromLatin1(preview.text));
				m_previewText->show();
				break;
			default:
				break;
		}
		Resources_PreviewFree(&preview);
	}
	else
		m_previewInfo->setText(m_previewInfo->text() + "\n" + tr("No preview for this kind of file."));
	free(data);
}

namespace
{
struct ProgressState
{
	QProgressDialog* dialog;
};

bool OnProgress(const char* name, int done, int total, void* user)
{
	auto* state = static_cast<ProgressState*>(user);

	state->dialog->setMaximum(total);
	state->dialog->setValue(done);
	state->dialog->setLabelText(QString::fromUtf8(name));
	QApplication::processEvents();
	return !state->dialog->wasCanceled();
}
} // namespace

bool DiscFsDialog::RunExtraction(const QString& sourceDir, const QString& destDir, int* count)
{
	QProgressDialog progress(tr("Extracting..."), tr("Cancel"), 0, 0, this);
	ProgressState state{&progress};

	progress.setWindowModality(Qt::WindowModal);
	progress.setMinimumDuration(0);

	const Dialogs::Presenter presenter(&progress);
	if (m_mode->currentData().toInt() == 2)
		*count = DiscFs_ExtractTreeConverted(m_fs, sourceDir.toUtf8().constData(), destDir.toUtf8().constData(),
											 m_fps->value(), OnProgress, &state);
	else
		*count = DiscFs_ExtractTreeEx(m_fs, sourceDir.toUtf8().constData(), destDir.toUtf8().constData(),
									  m_mode->currentData().toInt() == 1, OnProgress, &state);
	return !progress.wasCanceled();
}

void DiscFsDialog::ExtractAll()
{
	const QString dest = FilePicker::Folder(this, tr("Extract everything to..."));
	int count     = 0;

	if (dest.isEmpty())
		return;
	const bool complete = RunExtraction(QString(), dest, &count);

	Dialogs::Information(this, tr("Disc File System"),
							 complete ? tr("%1 files extracted.").arg(count)
									  : tr("Cancelled after %1 files.").arg(count));
}

void DiscFsDialog::ExtractSelected()
{
	const QList<QTreeWidgetItem*> items = m_tree->selectedItems();
	const QString dest = FilePicker::Folder(this, tr("Extract to..."));
	int total     = 0;

	if (dest.isEmpty())
		return;
	for (QTreeWidgetItem* item : items)
	{
		const QString path = PathOf(item);
		const QString name = item->text(0);

		if (item->data(0, IsDirRole).toBool())
		{
			int count = 0;

			if (!RunExtraction(path, dest + QLatin1Char('/') + name, &count))
				break;
			total += count;
		}
		else if (m_mode->currentData().toInt() == 2 &&
				 DiscFs_ExtractFileConverted(m_fs, path.toUtf8().constData(), dest.toUtf8().constData(), m_fps->value(),
											 nullptr, 0))
			total += 1;
		else if (int inside = 0; DiscFs_ExtractFileResources(m_fs, path.toUtf8().constData(),
															 (dest + QLatin1Char('/') + name).toUtf8().constData(),
															 m_mode->currentData().toInt() == 1 ? &inside : nullptr))
			total += 1 + inside;
		else
			Dialogs::Warning(this, tr("Disc File System"), tr("Could not extract %1.").arg(name));
	}
	Dialogs::Information(this, tr("Disc File System"), tr("%1 files extracted.").arg(total));
}

void DiscFsDialog::ExportIso()
{
	const QString suggested = QFileInfo(m_pathEdit->text()).completeBaseName() + QStringLiteral(".iso");
	const QString file  = FilePicker::Save(this, tr("Export the data track as..."), suggested,
															tr("ISO images (*.iso)"));

	if (file.isEmpty())
		return;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	const bool ok = DiscFs_ExtractIso(m_fs, file.toUtf8().constData());
	QApplication::restoreOverrideCursor();
	if (ok)
		Dialogs::Information(this, tr("Disc File System"), tr("Saved %1").arg(file));
	else
		Dialogs::Warning(this, tr("Disc File System"), tr("The image could not be written."));
}
