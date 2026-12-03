// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_DEBUGGER_WINDOW_H
#define VDREAM_DEBUGGER_WINDOW_H

#include <QImage>
#include <QMainWindow>
#include <QVector>

#include "model_view.h"

extern "C"
{
#include "core.h"
}

class QTableWidget;
class QPlainTextEdit;
class QLabel;
class QTimer;
class QSpinBox;
class QListWidget;
class QScrollArea;
class QLineEdit;
class QCheckBox;
class QComboBox;
class QTabWidget;
class CheatsView;

/*
 * The Qt face of the debugger module (debugger/). It talks only to
 * debugger.h, so it never needs to know whether it is attached to the unSP
 * or the ARM9 back end; the Console tab runs the very same commands as the
 * terminal debugger (`vdcore -debug`).
 *
 * Tabs: Disassembly (live, follows PC), Registers (double-click to
 * edit), Memory (hex + ASCII, double-click a byte to edit it live),
 * Breakpoints (add/remove/list, run-to-breakpoint), and a Sprite/Tile
 * viewer with a PNG export button. A Run/Pause/Step toolbar up top
 * drives execution regardless of which tab is focused.
 */
class DebuggerWindow : public QMainWindow
{
	Q_OBJECT

  public:
	explicit DebuggerWindow(QWidget* parent = nullptr);

  private slots:
	void OnRefreshTimer();
	void OnRunPauseClicked();
	void OnStepClicked();
	void OnAddBreakpoint();
	void OnRemoveSelectedBreakpoint();
	void OnMemoryCellDoubleClicked(int row, int column);
	void OnRegisterDoubleClicked(int row, int column);
	void OnExportSprites();
	void OnExportObj(bool all);
	void RefreshViewer();
	void Refresh3D();
	void OnMemoryAddressJump();
	void OnConsoleCommand();
	void OnTraceToggled();

  private:
	QWidget* BuildToolbar();
	QWidget* BuildDisassemblyTab();
	QWidget* BuildRegistersTab();
	QWidget* BuildMemoryTab();
	QWidget* BuildBreakpointsTab();
	QWidget* BuildSpriteViewerTab();
	QWidget* Build3DTab();
	void ShowViewerImage();
	QWidget* BuildConsoleTab();
	void TakeSnapshot();
	void FillDrawList();
	void ShowSelection(bool refit);

	void RefreshDisassembly();
	void RefreshRegisters();
	void RefreshMemory();
	void RefreshBreakpoints();

	QTimer* m_refreshTimer;

	QAction* m_runPauseAction		  = nullptr;
	QPlainTextEdit* m_disassemblyView = nullptr;
	QTableWidget* m_registersTable	  = nullptr;
	QTableWidget* m_memoryTable		  = nullptr;
	QSpinBox* m_memoryAddressSpin	  = nullptr;
	QListWidget* m_breakpointsList	  = nullptr;
	QScrollArea* m_spriteScrollArea	  = nullptr;
	QLabel* m_spriteViewLabel		  = nullptr;
	QTabWidget* m_tabs				  = nullptr;
	QWidget* m_viewerPage			  = nullptr;
	QWidget* m_modelPage			  = nullptr;
	QComboBox* m_viewCombo			  = nullptr;
	QSpinBox* m_tilePage			  = nullptr;
	QSpinBox* m_viewZoom			  = nullptr;
	QCheckBox* m_viewAuto			  = nullptr;
	QLabel* m_viewInfo				  = nullptr;
	QWidget* m_smileControls		  = nullptr;
	QWidget* m_flashControls		  = nullptr;
	QWidget* m_manualControls		  = nullptr;
	QComboBox* m_flashSource		  = nullptr;
	QLineEdit* m_memAddress			  = nullptr;
	QSpinBox *m_memWidth			  = nullptr, *m_memHeight = nullptr;
	QComboBox* m_memFormat			  = nullptr;
	QImage m_viewImage;

	/* One draw call of the frozen frame; the list and the viewer both work from these. */
	struct Draw3D
	{
		int index = 0, triangles = 0, texWidth = 0, texHeight = 0, texId = -1;
		float radius = 0;
		QVector<ModelView::Triangle> local, world;
	};
	QVector<Draw3D> m_snapshot;
	QVector<QImage> m_snapshotTextures;
	QVector<int> m_listDraws;
	QCheckBox* m_live				  = nullptr;
	QComboBox* m_sizeFilter			  = nullptr;
	bool m_fillingList				  = false;
	CheatsView* m_cheats			  = nullptr;

	QCheckBox* m_capture			  = nullptr;
	QCheckBox *m_worldSpace			  = nullptr, *m_wireframe = nullptr, *m_showTextures = nullptr;
	QListWidget* m_drawList			  = nullptr;
	ModelView* m_modelView			  = nullptr;
	QLabel* m_modelInfo				  = nullptr;
	uint32_t m_shownDraws			  = 0;
	QPlainTextEdit* m_consoleOutput	  = nullptr;
	QLineEdit* m_consoleInput		  = nullptr;
	QVector<QCheckBox*> m_traceBoxes;

	uint32_t m_memoryViewBase = 0;
};

#endif // VDREAM_DEBUGGER_WINDOW_H
