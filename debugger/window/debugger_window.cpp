#include "debugger_window.h"
#include "model_view.h"
extern "C"
{
#include "core.h"
#include "debugger.h"
#include "trace.h"
}

#include <QTabWidget>
#include <QToolBar>
#include <QAction>
#include <QTableWidget>
#include <QHeaderView>
#include <QPlainTextEdit>
#include <QListWidget>
#include <QScrollArea>
#include <QLabel>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QSpinBox>
#include <QInputDialog>
#include <QFileDialog>
#include <QImage>
#include <QPainter>
#include <QTimer>
#include <QMessageBox>
#include <QLineEdit>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QDir>
#include <QRegularExpression>
#include <cstring>
#include <QFileInfo>
#include <QTextStream>
#include <QVector>

DebuggerWindow::DebuggerWindow(QWidget* parent) : QMainWindow(parent)
{
	setWindowTitle(tr("V.Dream Debugger"));
	resize(920, 640);

	addToolBar(Qt::TopToolBarArea, (QToolBar*)BuildToolbar());

	QTabWidget* tabs = new QTabWidget(this);
	m_tabs			 = tabs;
	tabs->addTab(BuildDisassemblyTab(), tr("Disassembly"));
	tabs->addTab(BuildRegistersTab(), tr("Registers"));
	tabs->addTab(BuildMemoryTab(), tr("Memory"));
	tabs->addTab(BuildBreakpointsTab(), tr("Breakpoints"));
	tabs->addTab(BuildSpriteViewerTab(), tr("Sprite / Tile Viewer"));
	tabs->addTab(Build3DTab(), tr("3D Models"));
	tabs->addTab(BuildConsoleTab(), tr("Console"));
	setCentralWidget(tabs);

	m_refreshTimer = new QTimer(this);
	connect(m_refreshTimer, &QTimer::timeout, this, &DebuggerWindow::OnRefreshTimer);
	m_refreshTimer->start(200);
}

QWidget* DebuggerWindow::BuildToolbar()
{
	QToolBar* toolbar = new QToolBar(tr("Execution"), this);
	m_runPauseAction  = toolbar->addAction(tr("Pause"), this, &DebuggerWindow::OnRunPauseClicked);
	toolbar->addAction(tr("Step"), this, &DebuggerWindow::OnStepClicked);
	toolbar->addSeparator();
	toolbar->addAction(tr("Refresh Now"), this, [this]() { OnRefreshTimer(); });
	return (toolbar);
}

QWidget* DebuggerWindow::BuildDisassemblyTab()
{
	m_disassemblyView = new QPlainTextEdit();
	m_disassemblyView->setReadOnly(true);
	m_disassemblyView->setStyleSheet("font-family: Consolas, monospace; font-size: 12px;");
	return (m_disassemblyView);
}

QWidget* DebuggerWindow::BuildRegistersTab()
{
	m_registersTable = new QTableWidget(0, 2);
	m_registersTable->setHorizontalHeaderLabels({tr("Register"), tr("Value")});
	m_registersTable->horizontalHeader()->setStretchLastSection(true);
	m_registersTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	connect(m_registersTable, &QTableWidget::cellDoubleClicked, this, &DebuggerWindow::OnRegisterDoubleClicked);
	return (m_registersTable);
}

QWidget* DebuggerWindow::BuildMemoryTab()
{
	QWidget* page		= new QWidget();
	QVBoxLayout* layout = new QVBoxLayout(page);

	QHBoxLayout* addressRow = new QHBoxLayout();
	addressRow->addWidget(new QLabel(tr("Go to address:")));
	m_memoryAddressSpin = new QSpinBox();
	m_memoryAddressSpin->setRange(0, 0x7FFFFFFF);
	m_memoryAddressSpin->setDisplayIntegerBase(16);
	m_memoryAddressSpin->setPrefix("0x");
	addressRow->addWidget(m_memoryAddressSpin);
	QPushButton* jumpButton = new QPushButton(tr("Go"));
	connect(jumpButton, &QPushButton::clicked, this, &DebuggerWindow::OnMemoryAddressJump);
	addressRow->addWidget(jumpButton);
	addressRow->addStretch(1);
	layout->addLayout(addressRow);

	m_memoryTable = new QTableWidget(32, 17); // 16 hex bytes/row + 1 ASCII column
	QStringList headers;
	headers << tr("Address");
	for (int i = 0; i < 16; i++)
	{
		headers << QString("%1").arg(i, 2, 16, QChar('0')).toUpper();
	}
	m_memoryTable->setHorizontalHeaderLabels(headers);
	m_memoryTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_memoryTable->setStyleSheet("font-family: Consolas, monospace;");
	connect(m_memoryTable, &QTableWidget::cellDoubleClicked, this, &DebuggerWindow::OnMemoryCellDoubleClicked);
	layout->addWidget(m_memoryTable, 1);

	return (page);
}

QWidget* DebuggerWindow::BuildBreakpointsTab()
{
	QWidget* page		= new QWidget();
	QVBoxLayout* layout = new QVBoxLayout(page);

	m_breakpointsList = new QListWidget();
	layout->addWidget(m_breakpointsList, 1);

	QHBoxLayout* buttons   = new QHBoxLayout();
	QPushButton* addButton = new QPushButton(tr("Add..."));
	connect(addButton, &QPushButton::clicked, this, &DebuggerWindow::OnAddBreakpoint);
	QPushButton* removeButton = new QPushButton(tr("Remove Selected"));
	connect(removeButton, &QPushButton::clicked, this, &DebuggerWindow::OnRemoveSelectedBreakpoint);
	buttons->addWidget(addButton);
	buttons->addWidget(removeButton);
	buttons->addStretch(1);
	layout->addLayout(buttons);

	return (page);
}

/* V.Smile: the PPU's sprites, tilemaps, palette and raw tiles. V.Flash: any part of memory shown as a
 * picture, to find textures and surfaces. */
QWidget* DebuggerWindow::BuildSpriteViewerTab()
{
	QWidget* page  = new QWidget();
	QVBoxLayout* layout = new QVBoxLayout(page);
	m_viewerPage  = page;

	m_viewCombo = new QComboBox(page);
	m_viewCombo->addItems({tr("Sprites"), tr("Layer 0 tilemap"), tr("Layer 1 tilemap"), tr("Palette"),
						   tr("Raw tiles, layer 0"), tr("Raw tiles, layer 1")});
	m_tilePage = new QSpinBox(page);
	m_tilePage->setRange(0, 15);
	m_tilePage->setPrefix(tr("page "));
	m_tilePage->setToolTip(tr("Raw tiles: which block of 1024 tiles to show"));
	m_smileControls = new QWidget(page);
	{
		QHBoxLayout* l = new QHBoxLayout(m_smileControls);
		l->setContentsMargins(0, 0, 0, 0);
		l->addWidget(new QLabel(tr("View:"), m_smileControls));
		l->addWidget(m_viewCombo);
		l->addWidget(m_tilePage);
	}

	m_memAddress = new QLineEdit(QStringLiteral("10000000"), page);
	m_memAddress->setMaximumWidth(100);
	m_memWidth = new QSpinBox(page);
	m_memWidth->setRange(8, 2048);
	m_memWidth->setValue(320);
	m_memHeight = new QSpinBox(page);
	m_memHeight->setRange(8, 2048);
	m_memHeight->setValue(240);
	m_memFormat = new QComboBox(page);
	m_memFormat->addItems({tr("BGR555 linear"), tr("BGR555, engine tiles (1024 wide)"), tr("8-bit grey"), tr("4-bit grey")});
	m_manualControls = new QWidget(page);
	{
		QHBoxLayout* l = new QHBoxLayout(m_manualControls);
		l->setContentsMargins(0, 0, 0, 0);
		l->addWidget(new QLabel(tr("Address 0x"), m_manualControls));
		l->addWidget(m_memAddress);
		l->addWidget(new QLabel(tr("Size"), m_manualControls));
		l->addWidget(m_memWidth);
		l->addWidget(new QLabel(QStringLiteral("x"), m_manualControls));
		l->addWidget(m_memHeight);
		l->addWidget(m_memFormat);
	}
	/* The first two need nothing typed: they follow what the engine draws. */
	m_flashSource = new QComboBox(page);
	m_flashSource->addItems({tr("Engine surface (automatic)"), tr("Textures used this frame"), tr("Memory address...")});
	m_flashControls = new QWidget(page);
	{
		QHBoxLayout* l = new QHBoxLayout(m_flashControls);
		l->setContentsMargins(0, 0, 0, 0);
		l->addWidget(new QLabel(tr("Show:"), m_flashControls));
		l->addWidget(m_flashSource);
		l->addWidget(m_manualControls);
	}
	m_manualControls->setVisible(false);
	connect(m_flashSource, qOverload<int>(&QComboBox::currentIndexChanged), this,
			[this](int source)
			{
				m_manualControls->setVisible(source == 2);
				RefreshViewer();
			});

	m_viewZoom = new QSpinBox(page);
	m_viewZoom->setRange(1, 8);
	m_viewZoom->setPrefix(tr("zoom x"));
	m_viewAuto = new QCheckBox(tr("Auto refresh"), page);
	m_viewAuto->setChecked(true);
	QPushButton* refreshButton = new QPushButton(tr("Refresh"), page);
	QPushButton* exportButton  = new QPushButton(tr("Export as PNG..."), page);
	connect(refreshButton, &QPushButton::clicked, this, &DebuggerWindow::RefreshViewer);
	connect(exportButton, &QPushButton::clicked, this, &DebuggerWindow::OnExportSprites);
	connect(m_viewZoom, qOverload<int>(&QSpinBox::valueChanged), this, [this]() { ShowViewerImage(); });
	connect(m_viewCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() { RefreshViewer(); });
	connect(m_tilePage, qOverload<int>(&QSpinBox::valueChanged), this, [this]() { RefreshViewer(); });

	QHBoxLayout* toolbar = new QHBoxLayout();
	toolbar->addWidget(m_smileControls);
	toolbar->addWidget(m_flashControls);
	toolbar->addWidget(m_viewZoom);
	toolbar->addWidget(m_viewAuto);
	toolbar->addWidget(refreshButton);
	toolbar->addWidget(exportButton);
	toolbar->addStretch(1);
	layout->addLayout(toolbar);

	m_viewInfo = new QLabel(page);
	m_viewInfo->setWordWrap(true);
	layout->addWidget(m_viewInfo);

	m_spriteScrollArea = new QScrollArea();
	m_spriteViewLabel  = new QLabel(tr("Start a game to see its graphics here."));
	m_spriteViewLabel->setAlignment(Qt::AlignCenter);
	m_spriteScrollArea->setWidget(m_spriteViewLabel);
	m_spriteScrollArea->setWidgetResizable(true);
	layout->addWidget(m_spriteScrollArea, 1);
	return (page);
}

/* The picture is drawn over a checkerboard so transparent pixels read as transparent. */
void DebuggerWindow::ShowViewerImage()
{
	if (m_viewImage.isNull())
		return;
	const int zoom = m_viewZoom->value();
	QImage canvas(m_viewImage.width() * zoom, m_viewImage.height() * zoom, QImage::Format_RGB32);
	QPainter p(&canvas);

	for (int y = 0; y < canvas.height(); y += 8)
		for (int x = 0; x < canvas.width(); x += 8)
			p.fillRect(x, y, 8, 8, ((x / 8 + y / 8) & 1) ? QColor(92, 92, 98) : QColor(62, 62, 68));
	p.drawImage(QRect(QPoint(0, 0), canvas.size()), m_viewImage);
	p.end();
	m_spriteViewLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	m_spriteViewLabel->setPixmap(QPixmap::fromImage(canvas));
	m_spriteViewLabel->resize(canvas.size());
}

void DebuggerWindow::RefreshViewer()
{
	const Console console = Core_GetConsole();
	const bool smile   = console == CONSOLE_VSMILE || console == CONSOLE_VSMILEBABY;

	m_smileControls->setVisible(smile || console == CONSOLE_NONE);
	m_flashControls->setVisible(console == CONSOLE_VFLASH);
	if (!Debugger_IsAttached() || console == CONSOLE_NONE)
	{
		m_viewInfo->setText(tr("Start a game to see its graphics."));
		return;
	}
	QVector<uint32_t> pixels(1024 * 1024);
	uint32_t w = 0, h = 0;

	if (smile)
	{
		char info[256] = "";
		const int view = m_viewCombo->currentIndex();

		m_tilePage->setEnabled(view >= 4);
		if (!Core_DebugRenderView(static_cast<DebugView>(view), static_cast<uint32_t>(m_tilePage->value()) * 1024,
								  pixels.data(), static_cast<uint32_t>(pixels.size()), &w, &h, info, sizeof(info)))
		{
			m_viewInfo->setText(QString::fromUtf8(info));
			return;
		}
		m_viewInfo->setText(QString::fromUtf8(info));
	}
	else if (m_flashSource->currentIndex() == 2)
	{
		bool ok;
		const uint32_t address = m_memAddress->text().toUInt(&ok, 16);

		w = static_cast<uint32_t>(m_memWidth->value());
		h = static_cast<uint32_t>(m_memHeight->value());
		if (!ok || !Core_DebugRenderMemory(address, w, h, m_memFormat->currentIndex(), pixels.data()))
		{
			m_viewInfo->setText(tr("Enter a hexadecimal RAM address (the engine's surfaces start at 0x10000000)."));
			return;
		}
		m_viewInfo->setText(tr("Memory at 0x%1 as %2x%3").arg(address, 0, 16).arg(w).arg(h));
	}
	else
	{
		/* both automatic views come from the geometry capture of the last frame */
		if (!m_capture->isChecked())
			m_capture->setChecked(true);
		const uint32_t draws = Core_Debug3DDrawCount();
		Core3DDraw first;

		if (!draws || !Core_Debug3DDrawInfo(0, &first))
		{
			m_viewInfo->setText(tr("Waiting for the game to draw 3D graphics; nothing to show yet."));
			return;
		}
		if (m_flashSource->currentIndex() == 0)
		{
			/* the engine's surface: 1024 pixels wide in 8x8 tiles, the picture and the textures kept beside it */
			w = 1024;
			h = 512;
			if (!Core_DebugRenderMemory(first.surface, w, h, 1, pixels.data()))
			{
				m_viewInfo->setText(tr("The engine surface could not be read."));
				return;
			}
			m_viewInfo->setText(tr("Engine surface at 0x%1 (1024x512)").arg(first.surface, 0, 16));
		}
		else
		{
			/* a sheet with each different texture of the frame, side by side */
			QVector<QImage> found;
			QVector<uint32_t> tex(256 * 256);

			for (uint32_t i = 0; i < draws; i++)
			{
				uint32_t tw = 0, th = 0;

				if (!Core_Debug3DGetTexture(i, tex.data(), static_cast<uint32_t>(tex.size()), &tw, &th) || !tw || !th)
					continue;
				const QImage image = QImage(reinterpret_cast<const uchar*>(tex.constData()), static_cast<int>(tw),
											static_cast<int>(th), static_cast<int>(tw * 4), QImage::Format_RGBA8888)
										 .copy();
				bool seen = false;

				for (const QImage& other : found)
					seen = seen || other == image;
				if (!seen)
					found.append(image);
			}
			if (found.isEmpty())
			{
				m_viewInfo->setText(tr("This frame used no textures."));
				return;
			}
			const int sheetW = 1024;
			int x = 0, y = 0, rowH = 0;
			QImage sheet(sheetW, 1024, QImage::Format_RGBA8888);

			sheet.fill(Qt::transparent);
			QPainter p(&sheet);
			for (const QImage& image : found)
			{
				if (x + image.width() > sheetW)
				{
					x = 0;
					y += rowH + 4;
					rowH = 0;
				}
				if (y + image.height() > sheet.height())
					break;
				p.drawImage(x, y, image);
				x += image.width() + 4;
				rowH = qMax(rowH, image.height());
			}
			p.end();
			w = static_cast<uint32_t>(sheet.width());
			h = static_cast<uint32_t>(qMin(sheet.height(), y + rowH));
			std::memcpy(pixels.data(), sheet.constBits(), static_cast<size_t>(w) * h * 4);
			m_viewInfo->setText(tr("%1 different textures used in the last frame").arg(found.size()));
		}
	}
	/* The core's pixels are RGBA bytes; copy, because `pixels` does not outlive this call. */
	m_viewImage = QImage(reinterpret_cast<const uchar*>(pixels.constData()), static_cast<int>(w), static_cast<int>(h),
						 static_cast<int>(w * 4), QImage::Format_RGBA8888)
					  .copy();
	ShowViewerImage();
}

/* V.Flash: the geometry the graphics engine drew in the last frame, with OBJ export. */
QWidget* DebuggerWindow::Build3DTab()
{
	QWidget* page  = new QWidget();
	QVBoxLayout* layout = new QVBoxLayout(page);
	m_modelPage   = page;

	m_capture   = new QCheckBox(tr("Capture geometry"), page);
	m_worldSpace = new QCheckBox(tr("World space (as placed in the scene)"), page);
	m_wireframe  = new QCheckBox(tr("Wireframe"), page);
	m_showTextures = new QCheckBox(tr("Show textures"), page);
	m_showTextures->setToolTip(tr("Paints each draw call with the texture the game bound for it."));
	m_capture->setToolTip(tr("Records the triangles of every frame while on. Only V.Flash has a 3D engine."));
	QPushButton* exportOne = new QPushButton(tr("Export selected as OBJ..."), page);
	QPushButton* exportAll = new QPushButton(tr("Export whole scene as OBJ..."), page);

	QHBoxLayout* toolbar = new QHBoxLayout();
	toolbar->addWidget(m_capture);
	toolbar->addWidget(m_worldSpace);
	toolbar->addWidget(m_wireframe);
	toolbar->addWidget(m_showTextures);
	toolbar->addStretch(1);
	toolbar->addWidget(exportOne);
	toolbar->addWidget(exportAll);
	layout->addLayout(toolbar);

	m_drawList = new QListWidget(page);
	m_drawList->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_drawList->setMaximumWidth(300);
	m_modelView = new ModelView(page);
	m_modelInfo = new QLabel(tr("Drag to rotate, wheel to zoom."), page);

	QHBoxLayout* body = new QHBoxLayout();
	body->addWidget(m_drawList);
	body->addWidget(m_modelView, 1);
	layout->addLayout(body, 1);
	layout->addWidget(m_modelInfo);

	connect(m_capture, &QCheckBox::toggled, this,
			[this](bool on)
			{
				Core_Debug3DEnable(on);
				m_shownDraws = 0;
				m_drawList->clear();
				m_modelView->SetTriangles({});
			});
	connect(m_worldSpace, &QCheckBox::toggled, this, [this]() { Refresh3D(); });
	connect(m_wireframe, &QCheckBox::toggled, m_modelView, &ModelView::SetWireframe);
	connect(m_showTextures, &QCheckBox::toggled, this, [this](bool) { Refresh3D(); });
	connect(m_drawList, &QListWidget::itemSelectionChanged, this, [this]() { Refresh3D(); });
	connect(exportOne, &QPushButton::clicked, this, [this]() { OnExportObj(false); });
	connect(exportAll, &QPushButton::clicked, this, [this]() { OnExportObj(true); });
	/* both are what one opens this tab for: on from the start */
	m_showTextures->setChecked(true);
	m_capture->setChecked(true);
	return (page);
}

void DebuggerWindow::Refresh3D()
{
	if (!m_capture->isChecked())
		return;
	const uint32_t count = Core_Debug3DDrawCount();

	if (count != m_shownDraws)
	{
		QSet<int> keep;

		for (QListWidgetItem* it : m_drawList->selectedItems())
			keep.insert(m_drawList->row(it));
		m_drawList->blockSignals(true);
		m_drawList->clear();
		for (uint32_t i = 0; i < count; i++)
		{
			Core3DDraw d;

			if (!Core_Debug3DDrawInfo(i, &d))
				continue;
			m_drawList->addItem(tr("#%1  %2 triangles%3")
									.arg(i)
									.arg(d.triangles)
									.arg(d.texWidth ? tr(", texture %1x%2").arg(d.texWidth).arg(d.texHeight) : QString()));
			if (keep.contains(static_cast<int>(i)))
				m_drawList->item(static_cast<int>(i))->setSelected(true);
		}
		m_drawList->blockSignals(false);
		m_shownDraws = count;
	}
	/* Nothing selected shows the whole scene. */
	QVector<int> chosen;

	for (QListWidgetItem* it : m_drawList->selectedItems())
		chosen.append(m_drawList->row(it));
	if (chosen.isEmpty())
		for (uint32_t i = 0; i < count; i++)
			chosen.append(static_cast<int>(i));

	QVector<ModelView::Triangle> tris;
	QVector<Core3DVertex> buffer(60000);
	QVector<QImage> textures;
	const bool showTextures = m_showTextures && m_showTextures->isChecked();

	for (int index : chosen)
	{
		int textureIndex = -1;

		if (showTextures)
		{
			QVector<uint32_t> pixels(256 * 256);
			uint32_t tw = 0, th = 0;

			if (Core_Debug3DGetTexture(static_cast<uint32_t>(index), pixels.data(), static_cast<uint32_t>(pixels.size()),
									   &tw, &th) &&
				tw && th)
			{
				textures.append(QImage(reinterpret_cast<const uchar*>(pixels.constData()), static_cast<int>(tw),
									   static_cast<int>(th), static_cast<int>(tw * 4), QImage::Format_RGBA8888)
									.convertToFormat(QImage::Format_ARGB32)); /* deep copy, pixels dies here */
				textureIndex = textures.size() - 1;
			}
		}
		const uint32_t n = Core_Debug3DGetVertices(static_cast<uint32_t>(index), m_worldSpace->isChecked(), buffer.data(),
												   static_cast<uint32_t>(buffer.size()));
		Core3DDraw info;
		/* which way the game's y points on screen depends on the sign of its vertical focal length */
		const float up = Core_Debug3DDrawInfo(static_cast<uint32_t>(index), &info) ? -info.ySign : -1.0f;

		for (uint32_t v = 0; v + 2 < n; v += 3)
		{
			ModelView::Triangle t;

			for (int k = 0; k < 3; k++)
			{
				const Core3DVertex& cv = buffer[static_cast<int>(v) + k];

				t.p[k]  = QVector3D(cv.pos[0], up * cv.pos[1], cv.pos[2]);
				t.color[k] = qRgb(cv.rgba & 255, (cv.rgba >> 8) & 255, (cv.rgba >> 16) & 255);
				t.uv[k]	   = QPointF(cv.uv[0], cv.uv[1]);
			}
			t.texture = textureIndex;
			tris.append(t);
		}
	}
	m_modelView->SetTextures(textures);
	m_modelView->SetTriangles(tris);
	m_modelInfo->setText(tr("%1 draw calls, %2 triangles shown. Drag to rotate, wheel to zoom.")
							 .arg(count)
							 .arg(tris.size()));
}

/* Wavefront OBJ: one object per draw call, with texture coordinates, vertex colours (the common "v x y z r g b"
 * extension) and, when the draw had a texture, a .mtl and a PNG next to it. */
void DebuggerWindow::OnExportObj(bool all)
{
	const uint32_t count = Core_Debug3DDrawCount();
	QVector<int> chosen;

	if (!all)
		for (QListWidgetItem* it : m_drawList->selectedItems())
			chosen.append(m_drawList->row(it));
	if (all || chosen.isEmpty())
	{
		chosen.clear();
		for (uint32_t i = 0; i < count; i++)
			chosen.append(static_cast<int>(i));
	}
	if (chosen.isEmpty())
	{
		QMessageBox::information(this, tr("Nothing to Export"),
								 tr("No geometry has been captured. Turn on \"Capture geometry\" while a V.Flash game "
									"is drawing 3D."));
		return;
	}
	/* Everything goes into a new folder of its own: the .obj, the .mtl and the PNG textures. */
	const QString parentDir = QFileDialog::getExistingDirectory(this, tr("Export OBJ: choose where the new folder goes"));

	if (parentDir.isEmpty())
		return;
	bool ok				= false;
	const QString name0 = QInputDialog::getText(this, tr("Export OBJ"), tr("Name of the new folder:"), QLineEdit::Normal,
												QStringLiteral("vflash_model"), &ok);
	QString folderName	= QString(name0).replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_")).trimmed();

	if (!ok || folderName.isEmpty())
		return;
	QString folder = parentDir + QLatin1Char('/') + folderName;

	for (int n = 2; QFileInfo::exists(folder); n++)
		folder = parentDir + QLatin1Char('/') + folderName + QStringLiteral("_%1").arg(n);
	if (!QDir().mkpath(folder))
	{
		QMessageBox::warning(this, tr("Export OBJ"), tr("The folder could not be created."));
		return;
	}
	const QString stem = QFileInfo(folder).fileName();
	const QString path = folder + QLatin1Char('/') + stem + QStringLiteral(".obj");
	const QFileInfo info(path);
	const QString base = folder + QLatin1Char('/') + stem;
	QFile obj(path), mtl(base + QStringLiteral(".mtl"));

	if (!obj.open(QIODevice::WriteOnly | QIODevice::Text) || !mtl.open(QIODevice::WriteOnly | QIODevice::Text))
	{
		QMessageBox::warning(this, tr("Export OBJ"), tr("The files could not be written."));
		return;
	}
	QTextStream o(&obj), m(&mtl);
	QVector<Core3DVertex> buffer(60000);
	uint32_t vertexBase = 0, textures = 0;

	o << "# Exported by V.Dream (V.Flash graphics engine capture)\nmtllib " << info.completeBaseName() << ".mtl\n";
	for (int index : chosen)
	{
		const uint32_t n = Core_Debug3DGetVertices(static_cast<uint32_t>(index), m_worldSpace->isChecked(), buffer.data(),
												   static_cast<uint32_t>(buffer.size()));
		QVector<uint32_t> texture(256 * 256);
		uint32_t tw = 0, th = 0;
		const bool hasTexture = Core_Debug3DGetTexture(static_cast<uint32_t>(index), texture.data(),
													   static_cast<uint32_t>(texture.size()), &tw, &th);

		if (!n)
			continue;
		Core3DDraw info;
		const double up = Core_Debug3DDrawInfo(static_cast<uint32_t>(index), &info) ? -info.ySign : -1.0;

		o << "o draw_" << index << "\n";
		if (hasTexture)
		{
			const QString name = QStringLiteral("tex_%1.png").arg(index, 4, 10, QLatin1Char('0'));

			QImage(reinterpret_cast<const uchar*>(texture.constData()), static_cast<int>(tw), static_cast<int>(th),
				   static_cast<int>(tw * 4), QImage::Format_RGBA8888)
				.save(folder + QLatin1Char('/') + name, "PNG");
			m << "newmtl mat_" << index << "\nKd 1 1 1\nmap_Kd " << name << "\n\n";
			textures++;
		}
		else
			m << "newmtl mat_" << index << "\nKd 0.8 0.8 0.8\n\n";
		for (uint32_t v = 0; v < n; v++)
		{
			const Core3DVertex& cv = buffer[static_cast<int>(v)];

			o << "v " << cv.pos[0] << ' ' << up * cv.pos[1] << ' ' << cv.pos[2] << ' ' << (cv.rgba & 255) / 255.0 << ' '
			  << ((cv.rgba >> 8) & 255) / 255.0 << ' ' << ((cv.rgba >> 16) & 255) / 255.0 << "\n";
		}
		for (uint32_t v = 0; v < n; v++)
			o << "vt " << buffer[static_cast<int>(v)].uv[0] << ' ' << 1.0f - buffer[static_cast<int>(v)].uv[1] << "\n";
		o << "usemtl mat_" << index << "\n";
		for (uint32_t v = 0; v + 2 < n; v += 3)
			o << "f " << vertexBase + v + 1 << '/' << vertexBase + v + 1 << ' ' << vertexBase + v + 2 << '/'
			  << vertexBase + v + 2 << ' ' << vertexBase + v + 3 << '/' << vertexBase + v + 3 << "\n";
		vertexBase += n;
	}
	QMessageBox::information(this, tr("Export OBJ"),
							 tr("Saved %1 objects (%2 vertices, %3 textures) as .obj, .mtl and PNG files in the new folder:\n%4")
								 .arg(chosen.size())
								 .arg(vertexBase)
								 .arg(textures)
								 .arg(folder));
}

namespace
{
void AppendLine(const char* text, void* user)
{
	static_cast<QPlainTextEdit*>(user)->appendPlainText(QString::fromUtf8(text).trimmed());
}

/* Machine diagnostics go to the Console tab while it exists. */
void TraceToConsole(TraceChannel channel, const char* text, void* user)
{
	static_cast<QPlainTextEdit*>(user)->appendPlainText(
		QString("[%1] %2").arg(Trace_ChannelName(channel), QString::fromUtf8(text).trimmed()));
}
} // namespace

QWidget* DebuggerWindow::BuildConsoleTab()
{
	QWidget* page		= new QWidget();
	QVBoxLayout* layout = new QVBoxLayout(page);

	QHBoxLayout* traces = new QHBoxLayout();
	traces->addWidget(new QLabel(tr("Trace:")));
	for (int i = 0; i < TRACE_COUNT; i++)
	{
		QCheckBox* box = new QCheckBox(QString::fromUtf8(Trace_ChannelName((TraceChannel)i)));
		connect(box, &QCheckBox::toggled, this, &DebuggerWindow::OnTraceToggled);
		m_traceBoxes.append(box);
		traces->addWidget(box);
	}
	traces->addStretch(1);
	layout->addLayout(traces);

	m_consoleOutput = new QPlainTextEdit();
	m_consoleOutput->setReadOnly(true);
	m_consoleOutput->setMaximumBlockCount(5000);
	m_consoleOutput->setStyleSheet("font-family: Consolas, monospace; font-size: 12px;");
	m_consoleOutput->appendPlainText(tr("Same commands as the terminal debugger. Type 'help'."));
	layout->addWidget(m_consoleOutput, 1);

	m_consoleInput = new QLineEdit();
	m_consoleInput->setPlaceholderText(tr("command (help)"));
	connect(m_consoleInput, &QLineEdit::returnPressed, this, &DebuggerWindow::OnConsoleCommand);
	layout->addWidget(m_consoleInput);

	Trace_SetSink(TraceToConsole, m_consoleOutput);
	return (page);
}

void DebuggerWindow::OnConsoleCommand()
{
	const QString line = m_consoleInput->text();

	m_consoleInput->clear();
	m_consoleOutput->appendPlainText("> " + line);
	if (!Debugger_IsAttached())
	{
		m_consoleOutput->appendPlainText(tr("No game is running in this window."));
		return;
	}
	Debugger_Execute(line.toUtf8().constData(), AppendLine, m_consoleOutput);
}

void DebuggerWindow::OnTraceToggled()
{
	for (int i = 0; i < m_traceBoxes.size(); i++)
		Trace_SetChannel((TraceChannel)i, m_traceBoxes[i]->isChecked());
}

void DebuggerWindow::OnRefreshTimer()
{
	if (!Debugger_IsAttached())
	{
		return;
	}
	RefreshDisassembly();
	RefreshRegisters();
	RefreshMemory();
	RefreshBreakpoints();
	if (m_tabs->currentWidget() == m_viewerPage && m_viewAuto->isChecked())
		RefreshViewer();
	if (m_tabs->currentWidget() == m_modelPage)
		Refresh3D();

	m_runPauseAction->setText(Debug_IsPaused() ? tr("Run") : tr("Pause"));
}

void DebuggerWindow::RefreshDisassembly()
{
	const uint32_t pc	  = Debug_GetProgramCounter();
	const bool smile	  = Core_GetConsole() != CONSOLE_VFLASH;
	const uint32_t unit = smile ? 1 : (Debug_IsThumbMode() ? 2 : 4);
	char mnemonic[160];

	/* Instructions can be one or two units long, so a start address picked blindly may fall in the
	 * middle of one. Take the earliest start from which decoding lands exactly on the PC. */
	uint32_t start = pc;

	for (uint32_t back = unit * 12; back >= unit && start == pc; back -= unit)
	{
		uint32_t a = pc >= back ? pc - back : 0;

		while (a < pc)
		{
			const int length = Debug_Disassemble(a, mnemonic, sizeof(mnemonic));

			a += length > 0 ? static_cast<uint32_t>(length) : unit;
		}
		if (a == pc)
			start = pc >= back ? pc - back : 0;
		if (back == unit)
			break;
	}

	QString text;
	uint32_t address = start;

	for (int line = 0; line < 28; line++)
	{
		const int length = Debug_Disassemble(address, mnemonic, sizeof(mnemonic));

		text += QStringLiteral("%1%2  %3\n")
					.arg(address == pc ? QStringLiteral(" -> ") : QStringLiteral("    "))
					.arg(address, smile ? 6 : 8, 16, QChar('0'))
					.arg(QString::fromUtf8(mnemonic));
		address += length > 0 ? static_cast<uint32_t>(length) : unit;
	}
	if (text != m_disassemblyView->toPlainText()) /* rewriting identical text only fights the scrollbar */
		m_disassemblyView->setPlainText(text);
}

void DebuggerWindow::RefreshRegisters()
{
	int count = Debug_GetRegisterCount();
	m_registersTable->setRowCount(count);
	for (int i = 0; i < count; i++)
	{
		DebugRegister reg = Debug_GetRegister(i);
		m_registersTable->setItem(i, 0, new QTableWidgetItem(QString::fromUtf8(reg.name)));
		QTableWidgetItem* valueItem = new QTableWidgetItem(QString("0x%1").arg(reg.value, 8, 16, QChar('0')));
		if (reg.isProgramCounter)
			valueItem->setForeground(QColor(255, 210, 120));
		if (reg.isFlags)
			valueItem->setForeground(QColor(150, 220, 255));
		m_registersTable->setItem(i, 1, valueItem);
	}
}

void DebuggerWindow::RefreshMemory()
{
	for (int row = 0; row < m_memoryTable->rowCount(); row++)
	{
		uint32_t rowAddress = m_memoryViewBase + row * 16;
		m_memoryTable->setItem(row, 0, new QTableWidgetItem(QString("%1").arg(rowAddress, 8, 16, QChar('0'))));

		QString ascii;
		for (int col = 0; col < 16; col++)
		{
			uint8_t value = Debug_ReadByte(rowAddress + col);
			m_memoryTable->setItem(row, col + 1,
								   new QTableWidgetItem(QString("%1").arg(value, 2, 16, QChar('0')).toUpper()));
			ascii += (value >= 32 && value < 127) ? QChar(value) : QChar('.');
		}
	}
}

void DebuggerWindow::RefreshBreakpoints()
{
	DebugBreakpoint breakpoints[64];
	int count = Debug_ListBreakpoints(breakpoints, 64);

	if (m_breakpointsList->count() == count)
	{
		return; // avoid rebuilding (and losing selection) every 200ms for no reason
	}
	m_breakpointsList->clear();
	for (int i = 0; i < count; i++)
	{
		m_breakpointsList->addItem(QString("0x%1").arg(breakpoints[i].address, 8, 16, QChar('0')));
	}
}

void DebuggerWindow::OnRunPauseClicked()
{
	if (Debug_IsPaused())
	{
		Debug_Resume();
	}
	else
	{
		Debug_Pause();
	}
}

void DebuggerWindow::OnStepClicked()
{
	Debug_Pause();
	Debug_StepInstruction();
	OnRefreshTimer();
}

void DebuggerWindow::OnAddBreakpoint()
{
	bool ok = false;
	QString text =
		QInputDialog::getText(this, tr("Add Breakpoint"), tr("Address (hex):"), QLineEdit::Normal, "0x", &ok);
	if (!ok || text.isEmpty())
	{
		return;
	}
	bool parsed		 = false;
	uint32_t address = text.toUInt(&parsed, 16);
	if (parsed)
	{
		Debug_SetBreakpoint(address);
	}
}

void DebuggerWindow::OnRemoveSelectedBreakpoint()
{
	QListWidgetItem* item = m_breakpointsList->currentItem();
	if (!item)
	{
		return;
	}
	bool parsed		 = false;
	uint32_t address = item->text().mid(2).toUInt(&parsed, 16);
	if (parsed)
	{
		Debug_ClearBreakpoint(address);
	}
}

void DebuggerWindow::OnMemoryCellDoubleClicked(int row, int column)
{
	if (column == 0)
	{
		return; // address column, not editable
	}
	uint32_t address = m_memoryViewBase + row * 16 + (column - 1);
	uint8_t current	 = Debug_ReadByte(address);

	bool ok		 = false;
	int newValue = QInputDialog::getInt(
		this, tr("Edit Memory"), tr("Value at 0x%1 (0-255):").arg(address, 8, 16, QChar('0')), current, 0, 255, 1, &ok);
	if (ok)
	{
		Debug_WriteByte(address, (uint8_t)newValue);
	}
}

void DebuggerWindow::OnRegisterDoubleClicked(int row, int column)
{
	if (column != 1)
	{
		return;
	}
	DebugRegister reg = Debug_GetRegister(row);
	bool ok			  = false;
	QString text	  = QInputDialog::getText(this, tr("Edit Register"), tr("New value for %1 (hex):").arg(reg.name),
											  QLineEdit::Normal, QString("0x%1").arg(reg.value, 8, 16, QChar('0')), &ok);
	if (!ok)
	{
		return;
	}
	bool parsed	   = false;
	uint32_t value = text.toUInt(&parsed, 16);
	if (parsed)
	{
		Debug_SetRegister(row, value);
	}
}

void DebuggerWindow::OnMemoryAddressJump()
{
	m_memoryViewBase = (uint32_t)m_memoryAddressSpin->value();
	RefreshMemory();
}

void DebuggerWindow::OnExportSprites()
{
	if (m_viewImage.isNull())
	{
		QMessageBox::information(this, tr("Nothing to Export"), tr("Nothing is being shown yet."));
		return;
	}
	const QString path = QFileDialog::getSaveFileName(this, tr("Export picture"), QStringLiteral("graphics.png"),
													  tr("PNG (*.png)"));

	if (path.isEmpty())
		return;
	if (!m_viewImage.save(path, "PNG"))
		QMessageBox::warning(this, tr("Export picture"), tr("The file could not be written."));
}
