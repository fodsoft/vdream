// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_STORAGE_BROWSER_H
#define VDREAM_STORAGE_BROWSER_H

#include <QDialog>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QToolButton;
class QWidget;

/* The folder and file chooser of the phone version. Android's own chooser hands back content:// addresses,
 * which the core cannot open and the library cannot list, so this one walks real paths: the internal
 * storage, an SD card, a USB drive. It needs "All files access", and says so (with the button that asks for
 * it) when it is missing. */
class StorageBrowser : public QDialog
{
	Q_OBJECT

  public:
	enum class Mode
	{
		Folder,
		File
	};

	/* `patterns` are the file names shown in File mode ("*.bin"); empty shows everything. */
	StorageBrowser(Mode mode, const QString& title, const QString& start, const QStringList& patterns,
				   QWidget* parent = nullptr);

	QString Result() const
	{
		return (m_result);
	}

  private slots:
	void OnBack();
	void OnVolumeChanged(int index);
	void OnItemClicked(QListWidgetItem* item);
	void OnChoose();
	void RefreshAccess();

  private:
	void Go(const QString& path);
	void Fill();
	bool AtRoot() const;

	Mode m_mode;
	QStringList m_patterns;
	QString m_dir;
	QString m_result;

	QToolButton* m_back	  = nullptr;
	QLabel* m_path		  = nullptr;
	QComboBox* m_volume	  = nullptr;
	QWidget* m_access	  = nullptr;
	QListWidget* m_list	  = nullptr;
	QCheckBox* m_all	  = nullptr;
	QPushButton* m_choose = nullptr;
};

#endif
