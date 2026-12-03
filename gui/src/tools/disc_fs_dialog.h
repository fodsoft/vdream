// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_DISC_FS_DIALOG_H
#define VDREAM_DISC_FS_DIALOG_H

#include <QDialog>
#include <memory>

extern "C"
{
#include "discfs.h"
}

class QLabel;
class QComboBox;
class QSoundEffect;
class QSpinBox;
class QPlainTextEdit;
class QTemporaryFile;
class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

/* Tools > Disc File System: the files of a V.Flash disc, listed like Dolphin's
 * "File System" view, with a preview of the selected file (textures, sounds,
 * movies, text) and extraction of one file, a folder, everything, or the disc
 * as a plain .iso: as they are, with their resources taken apart, or converted
 * to formats modern devices open. Opens .cue / .bin / .iso / .chd, or an archive with one. */
class DiscFsDialog : public QDialog
{
	Q_OBJECT

  public:
	explicit DiscFsDialog(QWidget* parent = nullptr, const QString& initialPath = QString());
	~DiscFsDialog() override;

  private slots:
	void Browse();
	void OpenDisc(const QString& path);
	void Expand(QTreeWidgetItem* item);
	void ExtractSelected();
	void ExtractAll();
	void ExportIso();
	void UpdateButtons();
	void ShowPreview();
	void PlayPreviewSound();

  private:
	void FillDirectory(QTreeWidgetItem* parent, const QString& dir);
	QString PathOf(const QTreeWidgetItem* item) const;
	void ClearPreview();
	bool RunExtraction(const QString& sourceDir, const QString& destDir, int* count);

	DiscFs* m_fs = nullptr;
	QLineEdit* m_pathEdit;
	QLabel* m_label;
	QTreeWidget* m_tree;
	QPushButton* m_extractSelected;
	QPushButton* m_extractAll;
	QPushButton* m_exportIso;
	QComboBox* m_mode;
	QSpinBox* m_fps;
	QLabel* m_previewImage;
	QLabel* m_previewInfo;
	QPlainTextEdit* m_previewText;
	QPushButton* m_playButton;
	QSoundEffect* m_sound = nullptr;
	std::unique_ptr<QTemporaryFile> m_soundFile;
};

#endif
