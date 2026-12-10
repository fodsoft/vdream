// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "platform/dialogs.h"
#include "game_settings_dialog.h"
#include "core_settings.h"
#include "game_settings.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

GameSettingsDialog::GameSettingsDialog(const QString& romPath, Console console, QWidget* parent)
	: QDialog(parent), m_romPath(romPath), m_console(console), m_flash(console == CONSOLE_VFLASH)
{
	setWindowTitle(tr("Game Properties - %1").arg(QFileInfo(romPath).completeBaseName()));
	resize(560, 520);
	m_saved = GameSettings::Load(romPath);

	QTabWidget* tabs = new QTabWidget(this);
	tabs->addTab(BuildInfoTab(), tr("Summary"));
	tabs->addTab(BuildGraphicsTab(), tr("Graphics"));
	tabs->addTab(BuildAudioTab(), tr("Audio"));
	tabs->addTab(BuildEmulationTab(), tr("Emulation"));

	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	QPushButton* reset		  = buttons->addButton(tr("Use Global Settings"), QDialogButtonBox::ResetRole);
	connect(buttons, &QDialogButtonBox::accepted, this, &GameSettingsDialog::OnAccept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(reset, &QPushButton::clicked, this, &GameSettingsDialog::OnResetAll);

	QLabel* note = new QLabel(tr("Tick an option to give this game its own value. Options left unticked follow "
								 "Settings, including when you change them later."),
							  this);
	note->setWordWrap(true);

	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->addWidget(tabs, 1);
	layout->addWidget(note);
	layout->addWidget(buttons);
}

QString GameSettingsDialog::SectionOf(const char* base) const
{
	return (QString::fromLatin1(base) + (m_flash ? QStringLiteral(".VFlash") : QStringLiteral(".VSmile")));
}

QString GameSettingsDialog::GlobalValue(const QString& section, const QString& key, const QString& fallback) const
{
	return (CoreSettings::GetString(section, key, fallback));
}

QString GameSettingsDialog::OverrideOr(const QString& section, const QString& key, const QString& fallback) const
{
	const auto it = m_saved.constFind(section + "/" + key);

	return (it != m_saved.constEnd() ? *it : GlobalValue(section, key, fallback));
}

QCheckBox* GameSettingsDialog::AddUse(QFormLayout* form, const QString& label, QWidget* editor,
									  const QString& section, const QString& key, Kind kind)
{
	QCheckBox* use = new QCheckBox(this);

	use->setChecked(m_saved.contains(section + "/" + key));
	editor->setEnabled(use->isChecked());
	connect(use, &QCheckBox::toggled, editor, &QWidget::setEnabled);

	QWidget* row	 = new QWidget(this);
	QHBoxLayout* box = new QHBoxLayout(row);

	box->setContentsMargins(0, 0, 0, 0);
	box->addWidget(use);
	box->addWidget(editor, 1);
	form->addRow(label, row);
	m_options.push_back({section, key, kind, use, editor});
	return (use);
}

QComboBox* GameSettingsDialog::AddCombo(QFormLayout* form, const char* base, const QString& key,
										const QString& label, const QVector<QPair<QString, QString>>& items,
										const QString& def)
{
	const QString section = SectionOf(base);
	QComboBox* combo	  = new QComboBox(this);

	for (const auto& item : items)
		combo->addItem(item.first, item.second);
	const int at = combo->findData(OverrideOr(section, key, def));

	combo->setCurrentIndex(at < 0 ? 0 : at);
	AddUse(form, label, combo, section, key, KindCombo);
	return (combo);
}

QSpinBox* GameSettingsDialog::AddSpin(QFormLayout* form, const char* base, const QString& key,
									  const QString& label, int min, int max, int def, const QString& suffix,
									  const QString& special)
{
	const QString section = SectionOf(base);
	QSpinBox* spin		  = new QSpinBox(this);

	spin->setRange(min, max);
	spin->setSuffix(suffix);
	if (!special.isEmpty())
		spin->setSpecialValueText(special);
	spin->setValue(qBound(min, OverrideOr(section, key, QString::number(def)).toInt(), max));
	AddUse(form, label, spin, section, key, KindSpin);
	return (spin);
}

QCheckBox* GameSettingsDialog::AddCheck(QFormLayout* form, const char* base, const QString& key,
										const QString& label, bool def)
{
	const QString section = SectionOf(base);
	QCheckBox* check	  = new QCheckBox(tr("Enabled"), this);

	check->setChecked(OverrideOr(section, key, def ? "true" : "false") == "true");
	AddUse(form, label, check, section, key, KindCheck);
	return (check);
}

QSlider* GameSettingsDialog::AddSlider(QFormLayout* form, const char* base, const QString& key,
									   const QString& label, int def)
{
	const QString section = SectionOf(base);
	QSlider* slider		  = new QSlider(Qt::Horizontal, this);

	slider->setRange(0, 100);
	slider->setValue(qBound(0, OverrideOr(section, key, QString::number(def)).toInt(), 100));
	AddUse(form, label, slider, section, key, KindSlider);
	return (slider);
}

QString GameSettingsDialog::ValueOf(const Option& option) const
{
	switch (option.kind)
	{
	case KindCombo:
		return (static_cast<QComboBox*>(option.editor)->currentData().toString());
	case KindSpin:
		return (QString::number(static_cast<QSpinBox*>(option.editor)->value()));
	case KindCheck:
		return (static_cast<QCheckBox*>(option.editor)->isChecked() ? "true" : "false");
	case KindSlider:
		return (QString::number(static_cast<QSlider*>(option.editor)->value()));
	}
	return (QString());
}

QWidget* GameSettingsDialog::BuildInfoTab()
{
	QWidget* page	  = new QWidget(this);
	QFormLayout* form = new QFormLayout(page);
	QLabel* path	  = new QLabel(m_romPath, page);
	const QDateTime last = GameStats::LastPlayed(m_romPath);

	path->setWordWrap(true);
	path->setTextInteractionFlags(Qt::TextSelectableByMouse);
	form->addRow(tr("Title:"), new QLabel(QFileInfo(m_romPath).completeBaseName(), page));
	form->addRow(tr("Console:"), new QLabel(QString::fromUtf8(Console_Name(m_console)), page));
	form->addRow(tr("File:"), path);
	form->addRow(tr("Time played:"), new QLabel(GameStats::FormatDuration(GameStats::PlayedSeconds(m_romPath)), page));
	form->addRow(tr("Last played:"),
				 new QLabel(last.isValid() ? QLocale().toString(last, QLocale::ShortFormat) : tr("Never"), page));
	return (page);
}

QWidget* GameSettingsDialog::BuildGraphicsTab()
{
	QWidget* page	  = new QWidget(this);
	QFormLayout* form = new QFormLayout(page);

	if (m_flash)
	{
		struct Entry
		{
			Rasterizer id;
			QString label;
		};
		const Entry entries[] = {{RASTERIZER_SOFTWARE, tr("Software (CPU, native x1 only)")},
								 {RASTERIZER_OPENGL, tr("OpenGL (GPU)")},
								 {RASTERIZER_OPENGLES, tr("OpenGL ES (GPU)")},
								 {RASTERIZER_VULKAN, tr("Vulkan (GPU)")},
								 {RASTERIZER_D3D11, tr("Direct3D 11 (GPU)")},
								 {RASTERIZER_D3D12, tr("Direct3D 12 (GPU)")},
								 {RASTERIZER_NULL, tr("Null (no video output)")}};
		QVector<QPair<QString, QString>> renderers;

		for (const Entry& e : entries)
		{
			/* A renderer this machine cannot run is left out, unless the game already asks for it. */
			if (Core_IsRasterizerAvailable(e.id) || OverrideOr(SectionOf("Graphics"), "Renderer", "software") ==
														QString::fromUtf8(Rasterizer_Name(e.id)))
				renderers.push_back({e.label, QString::fromUtf8(Rasterizer_Name(e.id))});
		}
		AddCombo(form, "Graphics", "Renderer", tr("Renderer:"), renderers, "software");

		QVector<QPair<QString, QString>> scales;

		for (int i = 1; i <= SCALE_MAX_VFLASH; i++)
			scales.push_back({i <= 1 ? tr("Native x1") : QString("x%1").arg(i), QString::number(i)});
		AddCombo(form, "Graphics", "Resolution", tr("Resolution:"), scales, "1");
		AddCombo(form, "Graphics", "TextureFilter", tr("Texture filtering:"),
				 {{tr("Bilinear"), "bilinear"},
				  {tr("Nearest (original look)"), "nearest"},
				  {tr("Bilinear + smoothed sprites"), "smooth"}},
				 "bilinear");
		AddCheck(form, "Graphics", "StretchVideo", tr("Stretch full-motion video:"), false);
	}
	AddCombo(form, "Graphics", "Filter", tr("Screen filter:"),
			 {{"nearest", "nearest"},
			  {"linear", "linear"},
			  {"fxaa", "fxaa"},
			  {"xbrz2", "xbrz2"},
			  {"xbrz3", "xbrz3"},
			  {"xbrz4", "xbrz4"}},
			 "linear");
	AddCombo(form, "Graphics", "Aspect", tr("Aspect ratio:"), {{"4:3", "4:3"}, {"frame", "frame"}, {"stretch", "stretch"}},
			 "4:3");
	AddCheck(form, "Graphics", "IntegerScale", tr("Integer scaling:"), false);
	AddCheck(form, "Graphics", "VSync", tr("VSync:"), false);
	return (page);
}

QWidget* GameSettingsDialog::BuildAudioTab()
{
	QWidget* page	  = new QWidget(this);
	QFormLayout* form = new QFormLayout(page);

	AddSlider(form, "Audio", "Volume", tr("Volume:"), 100);
	AddCheck(form, "Audio", "Muted", tr("Muted:"), false);
	if (m_flash)
		AddCombo(form, "Audio", "Interpolation", tr("Interpolation:"),
				 {{tr("Nearest (sharp, aliased)"), "nearest"}, {tr("Linear"), "linear"}, {tr("Cubic (smoothest)"), "cubic"}},
				 "cubic");
	AddCombo(form, "Audio", "Smoothing", tr("Smoothing:"),
			 {{tr("Off"), "off"}, {tr("Soft"), "soft"}, {tr("Medium"), "medium"}, {tr("Strong"), "strong"}}, "off");
	return (page);
}

QWidget* GameSettingsDialog::BuildEmulationTab()
{
	QWidget* page	  = new QWidget(this);
	QFormLayout* form = new QFormLayout(page);

	AddCombo(form, "Emulation", "CpuMode", tr("CPU:"),
			 {{m_flash ? tr("Recompiler (JIT / fast path)") : tr("Recompiler (JIT)"), "jit"},
			  {tr("Interpreter (exact, slower)"), "interpreter"}},
			 "jit");
	if (m_flash)
	{
		AddCombo(form, "Emulation", "DspMode", tr("DSP:"),
				 {{tr("Recompiler (JIT)"), "jit"}, {tr("Interpreter (exact, slower)"), "interpreter"}}, "jit");
		AddSpin(form, "Emulation", "DiscSpeed", tr("Disc speed:"), 1, 16, 4, "x");
		AddCheck(form, "Emulation", "PreloadDisc", tr("Load the disc into memory:"), false);
		AddCheck(form, "Emulation", "SkipIntro", tr("Skip the boot intro:"), false);
	}
	AddSpin(form, "Emulation", "Threads", tr("Threads:"), 0, 64, 0, QString(), tr("All processor threads"));
	AddSpin(form, "Emulation", "Speed", tr("Emulation speed:"), 10, 800, 100, "%");
	AddSpin(form, "Emulation", "FrameSkip", tr("Frame skip:"), 0, 9, 0);
	AddCheck(form, "Emulation", "PauseOnFocusLoss", tr("Pause when the window loses focus:"), false);
	return (page);
}

void GameSettingsDialog::OnResetAll()
{
	for (const Option& option : m_options)
		option.use->setChecked(false);
}

void GameSettingsDialog::OnAccept()
{
	QMap<QString, QString> values;

	for (const Option& option : m_options)
	{
		if (option.use->isChecked())
			values.insert(option.section + "/" + option.key, ValueOf(option));
	}
	if (!GameSettings::Save(m_romPath, values))
	{
		Dialogs::Warning(this, tr("Game Properties"), tr("The game's settings could not be saved."));
		return;
	}
	emit Saved();
	accept();
}
