// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "platform/dialogs.h"
#include "settings_dialog.h"
#include "platform/device_orientation.h"
#include "platform/android_storage.h"
#include "platform/file_picker.h"
#include "platform/mobile.h"
#include "controller_view.h"
#include "core_settings.h"
#include "input/key_names.h"
#include "settings_manager.h"
#include "theme/theme_manager.h"
#include "tools/ra_panel.h"

extern "C"
{
#include "bindings.h"
}

#include <QCheckBox>
#include <QCoreApplication>
#include <QFrame>
#include <QIcon>
#include <QListWidget>
#include <QScrollArea>
#include <QDir>
#include <QInputDialog>
#include <QStackedWidget>
#include <QToolButton>
#include <QStyle>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QAudioDevice>
#include <QMediaDevices>
#include <QPushButton>
#include <QSlider>
#include <QStandardItemModel>
#include <QSpinBox>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

namespace
{
/* A folder of the ROM lists: shown by a readable name, remembered by what the system or the user gave. A folder
 * that is already in the list is not added twice. */
void AddFolderItem(QListWidget* list, const QString& location)
{
	for (int i = 0; i < list->count(); i++)
		if (list->item(i)->data(Qt::UserRole).toString() == location)
			return;

	QListWidgetItem* item = new QListWidgetItem(AndroidStorage::DisplayName(location), list);

	item->setData(Qt::UserRole, location);
	item->setToolTip(location);
}

const Console kConsoles[] = {CONSOLE_VSMILE, CONSOLE_VSMILEBABY, CONSOLE_VFLASH};

/* Controls table columns. */
enum Column
{
	ColButton = 0,
	ColKey1,
	ColKey2,
	ColPad1,
	ColPad2,
	ColMouse,
	ColCount
};

const QStringList kPadNames = {
	"",			 "a",		   "b",	   "x",		 "y",	   "back",	 "start", "guide", "leftshoulder", "rightshoulder",
	"leftstick", "rightstick", "dpup", "dpdown", "dpleft", "dpright"};
const QStringList kMouseNames = {"", "Left", "Middle", "Right", "X1", "X2"};

QString Key(const QString& section, const QString& key)
{
	return (section + "/" + key);
}

QString ConsoleKeyOf(Console console)
{
	return (QString::fromUtf8(Console_Key(console)));
}

/* Backends the platform's SDL build can actually offer. */
QStringList BackendsForPlatform()
{
#if defined(Q_OS_WIN)
	return {"opengl", "vulkan", "direct3d11", "direct3d12", "software", "null"};
#elif defined(Q_OS_MACOS)
	return {"metal", "opengl", "software", "null"};
#elif defined(Q_OS_ANDROID)
	return {"opengles", "vulkan", "software", "null"};
#else
	return {"opengl", "opengles", "vulkan", "software", "null"};
#endif
}

/* What the combo shows for a backend name of vdcore.ini. */
QString BackendLabel(const QString& name)
{
	if (name == "opengl")
		return (QObject::tr("OpenGL"));
	if (name == "opengles")
		return (QObject::tr("OpenGL ES"));
	if (name == "vulkan")
		return (QObject::tr("Vulkan"));
	if (name == "direct3d11")
		return (QObject::tr("Direct3D 11"));
	if (name == "direct3d12")
		return (QObject::tr("Direct3D 12"));
	if (name == "metal")
		return (QObject::tr("Metal"));
	if (name == "software")
		return (QObject::tr("Software"));
	if (name == "null")
		return (QObject::tr("Null (no video output)"));
	return (name);
}

/* Captures one key press; an empty result means "clear". */
class KeyCaptureDialog : public QDialog
{
  public:
	explicit KeyCaptureDialog(const QString& what, QWidget* parent) : QDialog(parent)
	{
		setWindowTitle(tr("Assign key"));
		m_label = new QLabel(tr("Press the key for <b>%1</b>").arg(what), this);
		m_label->setAlignment(Qt::AlignCenter);
		QPushButton* clear	= new QPushButton(tr("Clear"), this);
		QPushButton* cancel = new QPushButton(tr("Cancel"), this);
		connect(clear, &QPushButton::clicked, this,
				[this]()
				{
					m_name.clear();
					accept();
				});
		connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
		QHBoxLayout* buttons = new QHBoxLayout();
		buttons->addWidget(clear);
		buttons->addWidget(cancel);
		QVBoxLayout* layout = new QVBoxLayout(this);
		layout->addWidget(m_label);
		layout->addLayout(buttons);
		setMinimumWidth(300);
		clear->setFocusPolicy(Qt::NoFocus);
		cancel->setFocusPolicy(Qt::NoFocus);
	}

	QString Name() const
	{
		return (m_name);
	}

  protected:
	void keyPressEvent(QKeyEvent* event) override
	{
		const QString name = KeyNames::FromEvent(event);

		if (name.isEmpty())
		{
			m_label->setText(tr("That key cannot be bound here. Press another one."));
			return;
		}
		m_name = name;
		accept();
	}

  private:
	QLabel* m_label = nullptr;
	QString m_name;
};
/* A combo of gamepad buttons, with the readable name shown and the SDL name kept as data. */
void FillPadCombo(QComboBox* combo, const QString& current)
{
	for (const QString& name : kPadNames)
		combo->addItem(name.isEmpty() ? QObject::tr("(none)") : ControllerView::PadLabel(name), name);
	const QString wanted = current.trimmed().toLower();
	int at				 = combo->findData(wanted);

	if (at < 0 && !wanted.isEmpty())
	{
		combo->addItem(wanted, wanted); /* typed by hand in the file */
		at = combo->count() - 1;
	}
	combo->setCurrentIndex(at < 0 ? 0 : at);
}

/* One or two gamepad buttons (a combination is two held together). */
class PadComboDialog : public QDialog
{
  public:
	static QString Pretty(const QString& text)
	{
		QStringList parts;

		for (const QString& p : text.split('+', Qt::SkipEmptyParts))
			parts << ControllerView::PadLabel(p);
		return (parts.join(" + "));
	}

	PadComboDialog(const QString& what, const QString& current, QWidget* parent) : QDialog(parent)
	{
		const QStringList have = current.toLower().split('+', Qt::SkipEmptyParts);
		QVBoxLayout* layout	   = new QVBoxLayout(this);
		QFormLayout* form	   = new QFormLayout();

		setWindowTitle(tr("Gamepad button"));
		layout->addWidget(new QLabel(tr("Gamepad button for <b>%1</b>").arg(what.toHtmlEscaped()), this));
		for (int i = 0; i < 2; i++)
		{
			m_combo[i] = new QComboBox(this);
			FillPadCombo(m_combo[i], have.value(i));
			form->addRow(i == 0 ? tr("Button:") : tr("Plus (optional):"), m_combo[i]);
		}
		layout->addLayout(form);
		QDialogButtonBox* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);

		connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
		connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
		layout->addWidget(box);
		setMinimumWidth(340);
	}

	QString Result() const
	{
		QStringList parts;

		for (QComboBox* c : m_combo)
			if (!c->currentData().toString().isEmpty())
				parts << c->currentData().toString();
		return (parts.join("+"));
	}

  private:
	QComboBox* m_combo[2] = {};
};

/* Everything one button of the controller can be assigned to, for the device being edited. */
class BindingEditDialog : public QDialog
{
  public:
	BindingEditDialog(const ControllerView::Binding& binding, ControllerView::Device device, QWidget* parent)
		: QDialog(parent), m_b(binding)
	{
		QVBoxLayout* layout = new QVBoxLayout(this);
		QFormLayout* form	= new QFormLayout();

		setWindowTitle(tr("Assign %1").arg(binding.Shown()));
		layout->addWidget(new QLabel(tr("Button <b>%1</b>").arg(binding.Shown().toHtmlEscaped()), this));
		if (device == ControllerView::KeyboardMouse)
		{
			for (int i = 0; i < 2; i++)
			{
				m_keyButton[i]		 = new QPushButton(this);
				QPushButton* clear	 = new QPushButton(tr("Clear"), this);
				QHBoxLayout* row	 = new QHBoxLayout();

				connect(m_keyButton[i], &QPushButton::clicked, this,
						[this, i]()
						{
							KeyCaptureDialog capture(m_b.Shown(), this);

							if (Dialogs::Exec(&capture) == QDialog::Accepted)
							{
								m_b.key[i] = capture.Name();
								Refresh();
							}
						});
				connect(clear, &QPushButton::clicked, this,
						[this, i]()
						{
							m_b.key[i].clear();
							Refresh();
						});
				row->addWidget(m_keyButton[i], 1);
				row->addWidget(clear);
				form->addRow(i == 0 ? tr("Key:") : tr("Alternative key:"), row);
			}
			m_mouse = new QComboBox(this);
			for (const QString& name : kMouseNames)
				m_mouse->addItem(name.isEmpty() ? tr("(none)") : name, name);
			const int at = m_mouse->findData(m_b.mouse);

			m_mouse->setCurrentIndex(at < 0 ? 0 : at);
			connect(m_mouse, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
					[this](int) { m_b.mouse = m_mouse->currentData().toString(); });
			form->addRow(tr("Mouse button:"), m_mouse);
		}
		else
		{
			for (int i = 0; i < 2; i++)
			{
				QComboBox* combo = new QComboBox(this);

				FillPadCombo(combo, m_b.pad[i]);
				connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
						[this, i, combo](int) { m_b.pad[i] = combo->currentData().toString(); });
				form->addRow(i == 0 ? tr("Button:") : tr("Alternative button:"), combo);
			}
		}
		layout->addLayout(form);
		QDialogButtonBox* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);

		connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
		connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
		layout->addWidget(box);
		setMinimumWidth(380);
		Refresh();
	}

	ControllerView::Binding Result() const
	{
		return (m_b);
	}

  private:
	void Refresh()
	{
		for (int i = 0; i < 2; i++)
			if (m_keyButton[i])
				m_keyButton[i]->setText(m_b.key[i].isEmpty() ? tr("Click to set a key") : m_b.key[i]);
	}

	ControllerView::Binding m_b;
	QPushButton* m_keyButton[2] = {};
	QComboBox* m_mouse			= nullptr;
};
} // namespace

SettingsDialog::SettingsDialog(QWidget* parent) : QDialog(parent)
{
	setWindowTitle(tr("Settings"));
	resize(760, 600);

	m_tabs = new QTabWidget(this);
	m_tabs->addTab(BuildGeneralTab(), tr("General"));
	m_tabs->addTab(BuildGraphicsTab(), tr("Graphics"));
	m_tabs->addTab(BuildAudioTab(), tr("Audio"));
	m_tabs->addTab(BuildEmulationTab(), tr("Emulation"));
	m_tabs->addTab(BuildControlsTab(), tr("Controls"));
	m_tabs->addTab(BuildHotkeysTab(), tr("Hotkeys"));
	m_tabs->addTab(BuildTouchTab(), tr("Touch"));
	m_achievementsTab = m_tabs->addTab(BuildAchievementsTab(), tr("Achievements"));

	QDialogButtonBox* buttons =
		new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Apply | QDialogButtonBox::Cancel, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::OnAccept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, &SettingsDialog::OnApply);

	QVBoxLayout* layout = new QVBoxLayout(this);
#ifdef VDREAM_MOBILE_UI
	BuildMobileLayout(layout, buttons);
#else
	QLabel* note = new QLabel(
		tr("Core options are stored in <b>vdcore.ini</b>, the rest in <b>vdream.ini</b>, both next to the program."),
		this);
	note->setWordWrap(true);
	layout->addWidget(m_tabs, 1);
	layout->addWidget(note);
	layout->addWidget(buttons);
#endif
}

#ifdef VDREAM_MOBILE_UI
/* A phone has no room for eight tabs: a list of sections, and a page with a back arrow for the one picked. */
void SettingsDialog::BuildMobileLayout(QVBoxLayout* layout, QDialogButtonBox* buttons)
{
	/* Controls and Hotkeys are for keyboards and mice (assign a key by pressing it); the phone's own buttons
	 * are in Touch */
	const int shown[] = {0, 1, 2, 3, 6, 7};

	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	/* OK and Cancel are all a page needs; Apply is for a window that stays open beside the program */
	QPushButton* apply = buttons->button(QDialogButtonBox::Apply);

	buttons->removeButton(apply);
	delete apply;
	buttons->setContentsMargins(12, 8, 12, 12);
	buttons->setCenterButtons(false);
	for (QAbstractButton* button : buttons->buttons())
	{
		/* the desktop style's little pictures on the buttons are noise on a phone */
		button->setIcon(QIcon());
		button->setMinimumHeight(48);
		button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	}

	/* every page scrolls on its own */
	for (int i = 0; i < m_tabs->count(); i++)
	{
		QWidget* page		= m_tabs->widget(i);
		const QString name	= m_tabs->tabText(i);
		m_tabs->removeTab(i);

		QScrollArea* scroll = Mobile::VerticalScroll(page);

		m_tabs->insertTab(i, scroll, name);
	}
	m_tabs->findChild<QTabBar*>(QString(), Qt::FindDirectChildrenOnly)->hide();
	m_tabs->setDocumentMode(true);
	Mobile::Adapt(this);

	QWidget* top = new QWidget(this);
	top->setObjectName("MobileTopBar");
	top->setAttribute(Qt::WA_StyledBackground, true);
	QToolButton* back = new QToolButton(top);
	back->setIcon(Mobile::HeaderIcon(Mobile::Glyph::Back, 26));
	back->setIconSize(QSize(26, 26));
	back->setMinimumSize(48, 48);
	back->setAccessibleName(tr("Back"));
	QLabel* title = new QLabel(tr("Settings"), top);
	title->setObjectName("MobileTitle");
	QHBoxLayout* row = new QHBoxLayout(top);
	row->setContentsMargins(6, 4, 16, 4);
	row->addWidget(back);
	row->addWidget(title, 1);

	QListWidget* sections = new QListWidget(this);
	sections->setObjectName("MobileSections");
	sections->setIconSize(QSize(22, 22));
	for (int i : shown)
	{
		QListWidgetItem* item = new QListWidgetItem(Mobile::Icon(Mobile::Glyph::Chevron, 22), m_tabs->tabText(i), sections);

		item->setData(Qt::UserRole, i);
		item->setSizeHint(QSize(0, 60));
	}
	Mobile::Touch(sections);

	QStackedWidget* stack = new QStackedWidget(this);
	stack->addWidget(sections);
	stack->addWidget(m_tabs);

	layout->addWidget(top);
	layout->addWidget(stack, 1);
	layout->addWidget(buttons);

	auto openSection = [this, stack, title](int index)
	{
		m_tabs->setCurrentIndex(index);
		title->setText(m_tabs->tabText(index));
		stack->setCurrentIndex(1);
	};
	connect(sections, &QListWidget::itemClicked, this,
			[openSection](QListWidgetItem* item) { openSection(item->data(Qt::UserRole).toInt()); });
	connect(back, &QToolButton::clicked, this,
			[this, stack, title]()
			{
				if (stack->currentIndex() == 0)
				{
					reject();
					return;
				}
				stack->setCurrentIndex(0);
				title->setText(tr("Settings"));
			});
	/* the achievements button of the main window lands straight on its page */
	m_openSection = openSection;
	m_goBack	  = [stack, title, this]()
	{
		if (stack->currentIndex() == 0)
			return (false);
		stack->setCurrentIndex(0);
		title->setText(tr("Settings"));
		return (true);
	};
	/* the page the dialog is shown in has no bar of its own: this dialog brings one */
	setProperty("vdOwnBar", true);
	setWindowState(Qt::WindowMaximized);
}
#endif

void SettingsDialog::ShowAchievementsTab()
{
#ifdef VDREAM_MOBILE_UI
	m_openSection(m_achievementsTab);
#else
	m_tabs->setCurrentIndex(m_achievementsTab);
#endif
}

QString SettingsDialog::Value(const QString& section, const QString& key, const QString& fallback) const
{
	const auto it = m_pending.constFind(Key(section, key));

	return (it != m_pending.constEnd() ? *it : CoreSettings::GetString(section, key, fallback));
}

void SettingsDialog::Put(const QString& section, const QString& key, const QString& value)
{
	m_pending.insert(Key(section, key), value);
}

/* ---------------------------------------------------------------- General */

QWidget* SettingsDialog::BuildGeneralTab()
{
	SettingsManager& settings = SettingsManager::Instance();
	QWidget* page			  = new QWidget();
	QVBoxLayout* layout		  = new QVBoxLayout(page);

	m_launchMode = new QComboBox(page);
	m_launchMode->addItem(tr("Inside this window (embedded core)"), (int)LaunchMode::EmbeddedInMainWindow);
	m_launchMode->addItem(tr("Separate window (vdcore process)"), (int)LaunchMode::ExternalProcess);
	m_launchMode->setCurrentIndex(settings.CoreLaunchMode() == LaunchMode::ExternalProcess ? 1 : 0);
	m_launchMode->setToolTip(
		tr("The separate window supports every graphics option, the filters and the terminal debugger."));

	QFormLayout* launchForm = new QFormLayout();
#ifdef VDREAM_MOBILE_UI
	/* games always run inside the app's own window on the phone */
	m_launchMode->hide();
#else
	launchForm->addRow(tr("Run games:"), m_launchMode);
#endif
#ifdef VDREAM_HAVE_UPDATER
	m_checkUpdates = new QCheckBox(tr("Check for updates when V.Dream starts"), page);
	m_checkUpdates->setChecked(settings.CheckUpdatesOnStartup());
	launchForm->addRow(QString(), m_checkUpdates);
#endif
	m_theme = new QComboBox(page);
	m_theme->addItem(tr("Automatic (system)"), "system");
	m_theme->addItem(tr("Light"), "light");
	m_theme->addItem(tr("Dark"), "dark");
	m_theme->setCurrentIndex(qMax(0, m_theme->findData(settings.ThemeMode())));
	launchForm->addRow(tr("Theme:"), m_theme);

	m_language = new QComboBox(page);
	m_language->addItem(tr("Automatic (system language)"), "auto");
	m_language->addItem("English", "en");
	m_language->addItem(QString::fromUtf8("Español (España)"), "es_ES");
	m_language->addItem(QString::fromUtf8("Français (France)"), "fr_FR");
	m_language->setCurrentIndex(qMax(0, m_language->findData(settings.Language())));
#ifdef VDREAM_MOBILE_UI
	m_language->setToolTip(tr("Restart V.Dream to apply the language."));
#else
	m_language->setToolTip(tr("V.Dream restarts by itself to apply the language."));
#endif
	launchForm->addRow(tr("Language:"), m_language);
#ifdef VDREAM_MOBILE_UI
	m_orientation = new QComboBox(page);
	m_orientation->addItem(tr("Automatic (follow the device)"), "auto");
	m_orientation->addItem(tr("Portrait"), "portrait");
	m_orientation->addItem(tr("Landscape"), "landscape");
	m_orientation->setCurrentIndex(qMax(0, m_orientation->findData(settings.DeviceOrientation())));
	launchForm->addRow(tr("Device orientation:"), m_orientation);

	auto flipCombo = [page](const QString& current, const QString& normal, const QString& reverse)
	{
		QComboBox* combo = new QComboBox(page);

		combo->addItem(QObject::tr("Follow the sensor"), "sensor");
		combo->addItem(normal, "normal");
		combo->addItem(reverse, "reverse");
		combo->setCurrentIndex(qMax(0, combo->findData(current)));
		return (combo);
	};
	m_portraitFlip	= flipCombo(settings.PortraitFlip(), tr("Upright"), tr("Upside down"));
	m_landscapeFlip = flipCombo(settings.LandscapeFlip(), tr("Normal"), tr("Reversed"));
	m_portraitFlip->setToolTip(tr("Used when the device orientation is Portrait."));
	m_landscapeFlip->setToolTip(tr("Used when the device orientation is Landscape."));
	launchForm->addRow(tr("Portrait orientation:"), m_portraitFlip);
	launchForm->addRow(tr("Landscape orientation:"), m_landscapeFlip);
#endif
	layout->addLayout(launchForm);

	QGroupBox* roms		  = new QGroupBox(tr("ROM folders"), page);
	QFormLayout* romsForm = new QFormLayout(roms);

	for (Console c : kConsoles)
	{
		m_romFolders[c]		  = new QListWidget(roms);
		QPushButton* addBtn	  = new QPushButton(tr("Add folder..."), roms);
		QPushButton* removeBtn = new QPushButton(tr("Remove"), roms);

		for (const QString& folder : settings.RomFolders(c))
			AddFolderItem(m_romFolders[c], folder);
		m_romFolders[c]->setMaximumHeight(84);
		connect(addBtn, &QPushButton::clicked, this,
				[this, c]()
				{
					const QString dir = FilePicker::Folder(this, tr("ROM folder"));

					if (!dir.isEmpty())
						AddFolderItem(m_romFolders[c], dir);
				});
		connect(removeBtn, &QPushButton::clicked, this,
				[this, c]() { qDeleteAll(m_romFolders[c]->selectedItems()); });
		QVBoxLayout* buttons = new QVBoxLayout();
		buttons->addWidget(addBtn);
#ifdef VDREAM_MOBILE_UI
		/* A tap on a folder offers to remove it; the system's picker refuses the top of the storage and the
		 * Download folder, so a path can be typed as well. */
		removeBtn->hide();
		m_romFolders[c]->setMaximumHeight(QWIDGETSIZE_MAX);
		connect(m_romFolders[c], &QListWidget::itemClicked, this,
				[this, c](QListWidgetItem* item)
				{
					const int row = m_romFolders[c]->row(item);

					Mobile::Sheet(this, item->text(),
								  {{Mobile::Icon(Mobile::Glyph::Close, 24), tr("Remove this folder"),
									[this, c, row]() { delete m_romFolders[c]->takeItem(row); }}});
				});
		QPushButton* typeBtn = new QPushButton(tr("Type a path..."), roms);

		connect(typeBtn, &QPushButton::clicked, this,
				[this, c]()
				{
					bool ok			  = false;
					const QString dir = Dialogs::GetText(this, tr("ROM folder"), tr("Path of the folder:"),
															  QLineEdit::Normal, QStringLiteral("/storage/emulated/0/"), &ok)
											.trimmed();

					if (!ok || dir.isEmpty())
						return;
					if (!QDir(dir).exists() && !AndroidStorage::HasAllFilesAccess())
						AndroidStorage::RequestAllFilesAccess();
					AddFolderItem(m_romFolders[c], dir);
				});
		buttons->addWidget(typeBtn);
#else
		buttons->addWidget(removeBtn);
#endif
		buttons->addStretch(1);
#ifdef VDREAM_MOBILE_UI
		/* the list under its label, the two buttons side by side under the list */
		QVBoxLayout* column = new QVBoxLayout();
		QHBoxLayout* pair	= new QHBoxLayout();

		m_romFolders[c]->setMinimumHeight(64);
		column->addWidget(m_romFolders[c]);
		while (buttons->count() > 0)
		{
			QLayoutItem* item = buttons->takeAt(0);

			if (item->widget())
				pair->addWidget(item->widget(), 1);
			delete item;
		}
		column->addLayout(pair);
		romsForm->addRow(QString::fromUtf8(Console_Name(c)) + ":", column);
		delete buttons;
#else
		QHBoxLayout* row = new QHBoxLayout();
		row->addWidget(m_romFolders[c], 1);
		row->addLayout(buttons);
		romsForm->addRow(QString::fromUtf8(Console_Name(c)) + ":", row);
#endif
	}
	m_recursive = new QCheckBox(tr("Look inside subfolders too"), roms);
	m_recursive->setChecked(settings.RecursiveScan());
	romsForm->addRow(QString(), m_recursive);
	m_showBin = new QCheckBox(tr("V.Flash: also list the .bin of a disc that has a .cue with the same name"), roms);
	m_showBin->setChecked(settings.ShowBinNextToCue());
	romsForm->addRow(QString(), m_showBin);
	m_showAll = new QCheckBox(tr("Show all games in the folders, whatever their hash"), roms);
	m_showAll->setToolTip(tr("When off, only games known from the No-Intro and Redump lists are listed."));
	m_showAll->setChecked(settings.ShowAllGames());
	romsForm->addRow(QString(), m_showAll);
	layout->addWidget(roms);

	QGroupBox* bios		  = new QGroupBox(tr("BIOS"), page);
	QFormLayout* biosForm = new QFormLayout(bios);

	for (Console c : kConsoles)
	{
		const QString key = ConsoleKeyOf(c);

		m_biosPath[c] = new QLineEdit(Value("Bios", key, QString()), bios);
		m_useBios[c]  = new QCheckBox(tr("Use it"), bios);
		m_useBios[c]->setChecked(c == CONSOLE_VFLASH || Value("Bios", "Use." + key, "false") == "true");
		if (c == CONSOLE_VFLASH)
		{
			m_useBios[c]->setEnabled(false);
			m_useBios[c]->setToolTip(tr("V.Flash cannot run without its boot ROM (70004.bin)."));
		}
		QPushButton* browse = new QPushButton(tr("Browse..."), bios);
		connect(browse, &QPushButton::clicked, this,
				[this, c]()
				{
					const QString file = FilePicker::KeptFile(this, tr("BIOS file"), m_biosPath[c]->text());

					if (!file.isEmpty())
						m_biosPath[c]->setText(file);
				});
		QHBoxLayout* row = new QHBoxLayout();
		row->addWidget(m_biosPath[c], 1);
		row->addWidget(m_useBios[c]);
		row->addWidget(browse);
		biosForm->addRow(QString::fromUtf8(Console_Name(c)) + ":", row);
	}
	layout->addWidget(bios);
	layout->addStretch(1);
	return (page);
}

/* ------------------------------------------------- per-console-group helpers */

static const char* const kGroupName[2] = {"VSmile", "VFlash"};

QString SettingsDialog::GroupValue(const char* base, int g, const QString& key, const QString& fallback) const
{
	const QString section = QString("%1.%2").arg(base, kGroupName[g]);
	const auto it		  = m_pending.constFind(Key(section, key));

	if (it != m_pending.constEnd())
		return (*it);
	/* the group's own value, else what older versions saved in the plain section */
	const QString own = CoreSettings::GetString(section, key, QString("\x01"));

	if (own != QString("\x01"))
		return (own);
	return (CoreSettings::GetString(base, key, fallback));
}

void SettingsDialog::PutGroup(const char* base, int g, const QString& key, const QString& value)
{
	Put(QString("%1.%2").arg(base, kGroupName[g]), key, value);
}

/* Resolution entries: the console's own size is "Native x1", the rest "x2"... */
static QString ScaleLabel(int scale)
{
	return (scale <= 1 ? QObject::tr("Native x1") : QString("x%1").arg(scale));
}

/* A tab holding the V.Smile / V.Flash pages of one kind of option. */
static QTabWidget* GroupTabs(QWidget* parent, QWidget* smile, QWidget* flash)
{
	QTabWidget* tabs = new QTabWidget(parent);

	tabs->addTab(smile, QObject::tr("V.Smile / V.Smile Baby"));
	tabs->addTab(flash, QObject::tr("V.Flash"));
	return (tabs);
}

/* --------------------------------------------------------------- Graphics */

QWidget* SettingsDialog::BuildGraphicsTab()
{
	return (GroupTabs(this, BuildGraphicsGroup(0), BuildGraphicsGroup(1)));
}

QWidget* SettingsDialog::BuildGraphicsGroup(int g)
{
	Group& w		  = m_group[g];
	QWidget* page	  = new QWidget();
	QFormLayout* form = new QFormLayout(page);

	/* V.Flash has no separate display API: its Renderer below is the choice */
	if (g == 0)
	{
		w.backend = new QComboBox(page);
		for (const QString& name : BackendsForPlatform())
			w.backend->addItem(BackendLabel(name), name);
		{
			const int at = w.backend->findData(GroupValue("Graphics", g, "Backend", "opengl"));

			w.backend->setCurrentIndex(at < 0 ? 0 : at);
		}
		w.backend->setToolTip(tr("Graphics API of the separate-window core (vdcore); a change needs a restart of that "
								 "window. If one is not available the core falls back to the default. Null draws and "
								 "shows nothing, and also works while a game runs."));
		form->addRow(tr("Graphics API:"), w.backend);
	}

	w.filter = new QComboBox(page);
	w.filter->addItems({"nearest", "linear", "fxaa", "xbrz2", "xbrz3", "xbrz4"});
	w.filter->setCurrentText(GroupValue("Graphics", g, "Filter", "linear"));
	w.filter->setToolTip(tr("How the picture is scaled to the window (applies while a game runs)."));
	form->addRow(tr("Screen filter:"), w.filter);

	w.aspect = new QComboBox(page);
	w.aspect->addItems({"4:3", "frame", "stretch"});
	w.aspect->setCurrentText(GroupValue("Graphics", g, "Aspect", "4:3"));
	w.aspect->setToolTip(tr("4:3: keeps the console's picture shape. frame: keeps the pixel shape of the "
							"emulated frame. stretch: fills the whole window, with no black borders."));
	form->addRow(tr("Aspect ratio (landscape):"), w.aspect);

	w.aspectPortrait = new QComboBox(page);
	w.aspectPortrait->addItems({"4:3", "frame", "stretch"});
	w.aspectPortrait->setCurrentText(GroupValue("Graphics", g, "AspectPortrait", w.aspect->currentText()));
	w.aspectPortrait->setToolTip(tr("The same choice, used while the window is taller than it is wide."));
	form->addRow(tr("Aspect ratio (portrait):"), w.aspectPortrait);

	if (g == 1)
	{
		w.rasterizer = new QComboBox(page);
		{
			struct Entry
			{
				Rasterizer id;
				QString label;
				bool shown;
			};
			const bool windows =
#ifdef Q_OS_WIN
				true;
#else
				false;
#endif
			const Entry entries[] = {{RASTERIZER_SOFTWARE, tr("Software (CPU, native x1 only)"), true},
									 {RASTERIZER_OPENGL, tr("OpenGL (GPU)"), true},
									 {RASTERIZER_OPENGLES, tr("OpenGL ES (GPU)"), true},
									 {RASTERIZER_VULKAN, tr("Vulkan (GPU)"), true},
									 {RASTERIZER_D3D11, tr("Direct3D 11 (GPU)"), windows},
									 {RASTERIZER_D3D12, tr("Direct3D 12 (GPU)"), windows},
									 {RASTERIZER_NULL, tr("Null (no video output)"), true}};
			const QString saved = GroupValue("Graphics", g, "Renderer", "software");
			auto* model			= qobject_cast<QStandardItemModel*>(w.rasterizer->model());

			for (const Entry& e : entries)
			{
				if (!e.shown)
					continue;
				const bool ok = Core_IsRasterizerAvailable(e.id);
				QString label = e.label;

				if (!ok)
					label += (e.id == RASTERIZER_OPENGL || e.id == RASTERIZER_OPENGLES)
								 ? tr(" - no compatible graphics card found")
								 : tr(" - not available in this version yet");
				w.rasterizer->addItem(label, QString::fromUtf8(Rasterizer_Name(e.id)));
				/* an unavailable item can be seen but not chosen */
				if (!ok && model)
					model->item(w.rasterizer->count() - 1)->setEnabled(false);
			}
			const int at = w.rasterizer->findData(saved);

			w.rasterizer->setCurrentIndex(at >= 0 && model && model->item(at)->isEnabled() ? at : 0);
		}
		w.rasterizer->setToolTip(tr("Who draws the 3D engine. The software renderer runs on the CPU at the console's "
									"own resolution. A GPU renderer draws the enlarged picture on the graphics "
									"card and is the only kind that offers resolutions above native. If it cannot "
									"start, the software renderer is used. Null draws and shows nothing. Applies at once, "
									"also while a game runs."));
		form->addRow(tr("Renderer:"), w.rasterizer);

		w.gpuAdapter = new QComboBox(page);
		w.gpuAdapter->setToolTip(tr("Graphics adapter the GPU renderer draws on."));
		form->addRow(tr("Adapter:"), w.gpuAdapter);
		m_savedAdapter[g] = GroupValue("Graphics", g, "GpuAdapter", QString());

		w.wantedScale = qMax(1, GroupValue("Graphics", g, "Resolution", "1").toInt());
		w.scale		  = new QComboBox(page);
		connect(w.scale, QOverload<int>::of(&QComboBox::activated), this,
				[this, g](int) { m_group[g].wantedScale = m_group[g].scale->currentData().toInt(); });
		connect(w.rasterizer, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
				[this, g](int) { UpdateScaleLimit(g); });
		w.scaleNote = new QLabel(page);
		w.scaleNote->setWordWrap(true);
		form->addRow(tr("Resolution:"), w.scale);
		form->addRow(QString(), w.scaleNote);
		UpdateScaleLimit(g);

		w.textureFilter = new QComboBox(page);
		w.textureFilter->addItem(tr("Bilinear"), "bilinear");
		w.textureFilter->addItem(tr("Nearest (original look)"), "nearest");
		w.textureFilter->addItem(tr("Bilinear + smoothed sprites"), "smooth");
		w.textureFilter->setCurrentIndex(
			qMax(0, w.textureFilter->findData(GroupValue("Graphics", g, "TextureFilter", "bilinear"))));
		w.textureFilter->setToolTip(tr("Texture sampling of the enlarged pass (resolution above x1)."));
		form->addRow(tr("Texture filtering:"), w.textureFilter);
		w.stretchVideo = new QCheckBox(tr("Stretch full-motion video (cut the black borders and fill the picture)"), page);
		w.stretchVideo->setChecked(GroupValue("Graphics", g, "StretchVideo", "false") == "true");
		form->addRow(QString(), w.stretchVideo);
	}

	w.fullscreen = new QCheckBox(tr("Full screen"), page);
	w.fullscreen->setChecked(GroupValue("Graphics", g, "Fullscreen", "false") == "true");
	w.integer = new QCheckBox(tr("Integer scaling (sharp pixels, may leave borders)"), page);
	w.integer->setChecked(GroupValue("Graphics", g, "IntegerScale", "false") == "true");
	w.vsync = new QCheckBox(tr("VSync"), page);
	w.vsync->setChecked(GroupValue("Graphics", g, "VSync", "false") == "true");
	w.showFps = new QCheckBox(tr("Show timing details in the status bar (the FPS is always shown there)"), page);
	w.showFps->setChecked(GroupValue("Graphics", g, "ShowFps", "false") == "true");
	form->addRow(QString(), w.fullscreen);
	form->addRow(QString(), w.integer);
	form->addRow(QString(), w.vsync);
	form->addRow(QString(), w.showFps);
	return (page);
}

/* The cards the chosen renderer can use; the one chosen before stays selected when it is still there. */
void SettingsDialog::FillAdapters(int g)
{
	Group& w	  = m_group[g];
	const QString keep = w.gpuAdapter->count() > 0 ? w.gpuAdapter->currentData().toString() : m_savedAdapter[g];
	const Rasterizer r = Rasterizer_FromName(w.rasterizer->currentData().toString().toUtf8().constData(), RASTERIZER_SOFTWARE);
	const bool noGpu   = r == RASTERIZER_SOFTWARE || r == RASTERIZER_NULL;
	char names[4096] = {0};

	w.gpuAdapter->clear();
	if (!noGpu)
		Core_ListGpuAdapters(r, names, sizeof(names));
	for (const QString& name : QString::fromUtf8(names).split('\n', Qt::SkipEmptyParts))
		w.gpuAdapter->addItem(name, name);
	if (w.gpuAdapter->count() == 0)
		w.gpuAdapter->addItem(r == RASTERIZER_SOFTWARE ? tr("Not used by the software renderer")
							  : r == RASTERIZER_NULL   ? tr("Not used without video output")
													   : tr("No adapter available"),
							  QString());
	else
	{
		const int at = w.gpuAdapter->findData(keep);

		w.gpuAdapter->setCurrentIndex(at < 0 ? 0 : at);
	}
	w.gpuAdapter->setEnabled(!w.gpuAdapter->itemData(0).toString().isEmpty());
}

void SettingsDialog::UpdateScaleLimit(int g)
{
	if (g != 1)
		return;
	Group& w	   = m_group[g];
	const QString renderer = w.rasterizer->currentData().toString();
	const bool gpu		   = renderer != "software" && renderer != "null";
	const int max		   = gpu ? SCALE_MAX_VFLASH : 1;

	w.scale->clear();
	for (int i = 1; i <= max; i++)
		w.scale->addItem(ScaleLabel(i), i);
	w.scale->setCurrentIndex(qMax(0, w.scale->findData(qBound(1, w.wantedScale, max))));
	w.scale->setEnabled(max > 1);
	FillAdapters(g);
	w.scaleNote->setText(
		gpu ? tr("Internal resolution of V.Flash: the picture is drawn x-times larger than the console's own "
				 "(Native x1, up to x%1), so edges and textures are sharper; it is not just stretched. Changes apply "
				 "while a game runs.")
					.arg(SCALE_MAX_VFLASH)
			: renderer == "null"
				? tr("Null: nothing is drawn or shown. The game runs with no video work at all, which is useful for "
					 "tests and benchmarks.")
				: tr("The software renderer only draws at the console's own resolution (Native x1). Choose the GPU "
					 "renderer to play at higher resolutions."));
}

/* ------------------------------------------------------------------ Audio */

QWidget* SettingsDialog::BuildAudioTab()
{
	return (GroupTabs(this, BuildAudioGroup(0), BuildAudioGroup(1)));
}

void SettingsDialog::RefreshAudioDevices(int g)
{
	Group& w		   = m_group[g];
	const QString keep = w.device->currentData().toString();

	w.device->clear();
	w.device->addItem(tr("Automatic (follow the system)"), QString());
	for (const QAudioDevice& d : QMediaDevices::audioOutputs())
		w.device->addItem(d.description(), d.description());
	int at = w.device->findData(keep);
	if (at < 0 && !keep.isEmpty())
	{
		/* a saved device that is unplugged right now stays selectable */
		w.device->addItem(tr("%1 (not connected)").arg(keep), keep);
		at = w.device->count() - 1;
	}
	w.device->setCurrentIndex(at < 0 ? 0 : at);
}

QWidget* SettingsDialog::BuildAudioGroup(int g)
{
	Group& w		  = m_group[g];
	QWidget* page	  = new QWidget();
	QFormLayout* form = new QFormLayout(page);

	/* Where the sound goes: Null plays nothing; SDL is the output the launcher uses; Cubeb comes later. */
	w.audioBackend = new QComboBox(page);
	{
		struct Entry
		{
			AudioBackend id;
			QString label;
		};
		const Entry entries[] = {{AUDIO_NULL, tr("Null (no sound)")},
								 {AUDIO_SOFTWARE, tr("Software (system output)")},
								 {AUDIO_SDL, tr("SDL")},
								 {AUDIO_CUBEB, tr("Cubeb")}};
		auto* model			  = qobject_cast<QStandardItemModel*>(w.audioBackend->model());

		for (const Entry& e : entries)
		{
			bool ok = true;
#ifndef VDREAM_GUI_GAMEPAD
			ok = ok && e.id != AUDIO_SDL; /* this build has no SDL */
#endif
#ifndef VDREAM_GUI_CUBEB
			ok = ok && e.id != AUDIO_CUBEB; /* this build has no Cubeb */
#endif

			w.audioBackend->addItem(ok ? e.label : e.label + tr(" - not available in this version yet"),
									QString::fromUtf8(AudioBackend_Name(e.id)));
			if (!ok && model)
				model->item(w.audioBackend->count() - 1)->setEnabled(false);
		}
		const int at = w.audioBackend->findData(GroupValue("Audio", g, "Backend", "software"));

		w.audioBackend->setCurrentIndex(at >= 0 && model && model->item(at)->isEnabled() ? at : 1); /* Software */
	}
	w.audioBackend->setToolTip(tr("Null runs the game but plays no sound. Software is the built-in system output. SDL and Cubeb "
								  "play through those libraries. Applies at once, also while a game runs."));
	form->addRow(tr("Audio backend:"), w.audioBackend);

	w.device = new QComboBox(page);
	w.device->addItem(QString(), QString());
	w.device->setCurrentIndex(0);
	{
		const QString saved = GroupValue("Audio", g, "Device", QString());

		w.device->clear();
		w.device->addItem(tr("Automatic (follow the system)"), QString());
		if (!saved.isEmpty())
			w.device->addItem(saved, saved);
		w.device->setCurrentIndex(saved.isEmpty() ? 0 : 1);
	}
	RefreshAudioDevices(g);
	connect(new QMediaDevices(page), &QMediaDevices::audioOutputsChanged, this, [this, g]() { RefreshAudioDevices(g); });
	w.device->setToolTip(tr("Output device. Automatic follows the system default, also when headphones are "
							"unplugged or a new output appears; a chosen device falls back to it when it goes away."));
	form->addRow(tr("Output device:"), w.device);

	w.volume = new QSlider(Qt::Horizontal, page);
	w.volume->setRange(0, 100);
	w.volume->setValue(GroupValue("Audio", g, "Volume", "100").toInt());
	w.volumeLabel = new QLabel(page);
	connect(w.volume, &QSlider::valueChanged, this, [this, g](int v) { m_group[g].volumeLabel->setText(QString("%1%").arg(v)); });
	w.volumeLabel->setText(QString("%1%").arg(w.volume->value()));
	QHBoxLayout* row = new QHBoxLayout();
	row->addWidget(w.volume, 1);
	row->addWidget(w.volumeLabel);
	form->addRow(tr("Volume:"), row);

	if (g == 1)
	{
		w.interpolation = new QComboBox(page);
		w.interpolation->addItem(tr("Nearest (sharp, aliased)"), "nearest");
		w.interpolation->addItem(tr("Linear"), "linear");
		w.interpolation->addItem(tr("Cubic (smoothest)"), "cubic");
		w.interpolation->setCurrentIndex(
			qMax(0, w.interpolation->findData(GroupValue("Audio", g, "Interpolation", "cubic"))));
		w.interpolation->setToolTip(tr("How the console's 44.1 kHz sound is converted to the output rate."));
		form->addRow(tr("Interpolation:"), w.interpolation);
	}
	w.smoothing = new QComboBox(page);
	w.smoothing->addItem(tr("Off"), "off");
	w.smoothing->addItem(tr("Soft"), "soft");
	w.smoothing->addItem(tr("Medium"), "medium");
	w.smoothing->addItem(tr("Strong"), "strong");
	w.smoothing->setCurrentIndex(qMax(0, w.smoothing->findData(GroupValue("Audio", g, "Smoothing", "off"))));
	w.smoothing->setToolTip(tr("A low-pass filter that rounds off the harsh high frequencies of the old sound chips."));
	form->addRow(tr("Smoothing:"), w.smoothing);

	w.muted = new QCheckBox(tr("Mute"), page);
	w.muted->setChecked(GroupValue("Audio", g, "Muted", "false") == "true");
	form->addRow(QString(), w.muted);

	/* nothing to configure when the sound is thrown away */
	auto syncBackend = [&w]()
	{
		const bool on = w.audioBackend->currentData().toString() != "null";

		w.device->setEnabled(on);
		w.volume->setEnabled(on);
		w.muted->setEnabled(on);
		w.smoothing->setEnabled(on);
		if (w.interpolation)
			w.interpolation->setEnabled(on);
	};
	connect(w.audioBackend, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [syncBackend](int) { syncBackend(); });
	syncBackend();
	return (page);
}

/* -------------------------------------------------------------- Emulation */

QWidget* SettingsDialog::BuildEmulationTab()
{
	QWidget* page		= new QWidget();
	QVBoxLayout* layout = new QVBoxLayout(page);

	layout->addWidget(GroupTabs(page, BuildEmulationGroup(0), BuildEmulationGroup(1)), 1);

	QFormLayout* form = new QFormLayout();
	m_region		  = new QComboBox(page);
	m_region->addItems({"us", "uk", "french", "spanish", "german", "italian", "dutch", "portuguese", "chinese"});
	m_region->setCurrentText(Value("Emulation", "Region", "us"));
	m_region->setToolTip(tr("Language the BIOS menus use (read at boot, so it applies after a reset)."));
	form->addRow(tr("BIOS language:"), m_region);

	m_autoDetect = new QCheckBox(tr("Guess the console when it is not given or does not fit the file"), page);
	m_autoDetect->setChecked(Value("Emulation", "AutoDetectConsole", "true") == "true");
	m_autoDetect->setToolTip(tr("Looks at the file type, the disc signature, the size and the known-game lists."));
	form->addRow(QString(), m_autoDetect);
	m_autoFallback = new QCheckBox(tr("If a game gets stuck or reads garbage, try the other consoles"), page);
	m_autoFallback->setChecked(Value("Emulation", "AutoFallback", "true") == "true");
	m_autoFallback->setToolTip(tr("A V.Flash game started as V.Smile is retried as V.Smile Baby, then as V.Flash."));
	form->addRow(QString(), m_autoFallback);

	for (Console c : kConsoles)
	{
		m_rewind[c] = new QSpinBox(page);
		m_rewind[c]->setRange(0, 120);
		m_rewind[c]->setSuffix(tr(" s"));
		m_rewind[c]->setSpecialValueText(tr("Off"));
		m_rewind[c]->setValue(
			Value("Emulation", "Rewind." + ConsoleKeyOf(c), c == CONSOLE_VFLASH ? "0" : "20").toInt());
		form->addRow(tr("Rewind history, %1:").arg(Console_Name(c)), m_rewind[c]);
	}
	QLabel* hint = new QLabel(tr("Rewind keeps the last seconds of play in memory. On V.Flash every step stores a 16 "
								 "MB machine, so it is off by default."),
							  page);
	hint->setWordWrap(true);
	form->addRow(QString(), hint);
	layout->addLayout(form);
	return (page);
}

QWidget* SettingsDialog::BuildEmulationGroup(int g)
{
	Group& w		  = m_group[g];
	QWidget* page	  = new QWidget();
	QFormLayout* form = new QFormLayout(page);

	w.cpuMode = new QComboBox(page);
	w.cpuMode->addItem(g == 1 ? tr("Recompiler (JIT / fast path)") : tr("Recompiler (JIT)"), "jit");
	w.cpuMode->addItem(tr("Interpreter (exact, slower)"), "interpreter");
	{
		const QString legacy = Value("Emulation", "FastPath", "true") == "true" ? "jit" : "interpreter";

		w.cpuMode->setCurrentIndex(GroupValue("Emulation", g, "CpuMode", legacy) == "interpreter" ? 1 : 0);
	}
	w.cpuMode->setToolTip(g == 1 ? tr("V.Flash ARM926EJ-S: the recompiler translates hot code to native code and skips "
									  "idle loops; the interpreter runs every instruction. Same results, more CPU.")
								 : tr("V.Smile / V.Smile Baby: the unSP recompiler against the plain interpreter. "
									  "Same results, more CPU."));
	form->addRow(g == 1 ? tr("ARM926EJ-S CPU:") : tr("CPU execution:"), w.cpuMode);

	if (g == 1)
	{
		w.dspMode = new QComboBox(page);
		w.dspMode->addItem(tr("Recompiler (JIT)"), "jit");
		w.dspMode->addItem(tr("Interpreter (exact, slower)"), "interpreter");
		w.dspMode->setCurrentIndex(GroupValue("Emulation", g, "DspMode", "jit") == "interpreter" ? 1 : 0);
		w.dspMode->setToolTip(tr("V.Flash ZSP400 DSP, which decodes the full-motion video: the recompiler translates "
								 "hot code to native code; the interpreter runs every instruction. Same results, "
								 "more CPU."));
		form->addRow(tr("ZSP400 DSP:"), w.dspMode);

		w.discSpeed = new QSpinBox(page);
		w.discSpeed->setRange(1, 16);
		w.discSpeed->setSuffix("x");
		w.discSpeed->setValue(qBound(1, GroupValue("Emulation", g, "DiscSpeed", "4").toInt(), 16));
		w.discSpeed->setToolTip(tr("Slowest speed at which the virtual drive reads data, in multiples of a 1x drive "
								   "(75 sectors a second). Higher speeds shorten loading, but the BIOS expects "
								   "the real drive's timing: above 4x some discs stop booting, so lower it if a "
								   "game does not start. Applies at once."));
		form->addRow(tr("Disc read speed:"), w.discSpeed);

		w.preloadDisc = new QCheckBox(tr("Load the whole disc image into memory (starts slower, no loading stutter; "
										 "needs up to about 850 MB of RAM)"),
									  page);
		w.preloadDisc->setChecked(GroupValue("Emulation", g, "PreloadDisc", "false") == "true");
		form->addRow(QString(), w.preloadDisc);
	}

	w.threads = new QSpinBox(page);
	w.threads->setRange(0, 64);
	w.threads->setSpecialValueText(tr("All processor threads"));
	w.threads->setValue(GroupValue("Emulation", g, "Threads", "0").toInt());
	form->addRow(tr("Worker threads:"), w.threads);

	w.skipIntro = new QCheckBox(g == 1 ? tr("Skip the BIOS startup animation")
									   : tr("Skip the VTech intro of the BIOS (applies after a reset)"),
								page);
	w.skipIntro->setChecked(
		(g == 1 ? GroupValue("Emulation", g, "SkipIntro", "false") : Value("Emulation", "SkipIntro", "false")) ==
		"true");
	form->addRow(QString(), w.skipIntro);

	w.speed = new QSpinBox(page);
	w.speed->setRange(10, 800);
	w.speed->setSuffix("%");
	w.speed->setValue(GroupValue("Emulation", g, "Speed", "100").toInt());
	form->addRow(tr("Emulation speed:"), w.speed);

	w.fast = new QSpinBox(page);
	w.fast->setRange(0, 1600);
	w.fast->setSuffix("%");
	w.fast->setSpecialValueText(tr("Unlimited"));
	w.fast->setValue(GroupValue("Emulation", g, "FastForwardSpeed", "300").toInt());
	form->addRow(tr("Fast forward speed:"), w.fast);

	w.slow = new QSpinBox(page);
	w.slow->setRange(5, 100);
	w.slow->setSuffix("%");
	w.slow->setValue(GroupValue("Emulation", g, "SlowMotionSpeed", "50").toInt());
	form->addRow(tr("Slow motion speed:"), w.slow);

	w.frameSkip = new QSpinBox(page);
	w.frameSkip->setRange(0, 9);
	w.frameSkip->setValue(GroupValue("Emulation", g, "FrameSkip", "0").toInt());
	form->addRow(tr("Frames skipped between drawn ones:"), w.frameSkip);

	w.pauseOnFocus = new QCheckBox(tr("Pause when the window loses focus"), page);
	w.pauseOnFocus->setChecked(GroupValue("Emulation", g, "PauseOnFocusLoss", "false") == "true");
	form->addRow(QString(), w.pauseOnFocus);
	return (page);
}

void SettingsDialog::ShowBiosSettings()
{
#ifdef VDREAM_MOBILE_UI
	m_openSection(0);
#else
	m_tabs->setCurrentIndex(0);
#endif
}

/* --------------------------------------------------------------- Controls */

/* A pill-shaped button used for key and pad assignments. */
static void SetChipText(QPushButton* chip, const QString& text)
{
	chip->setText(text.isEmpty() ? QString::fromUtf8("—") : text);
	chip->setProperty("empty", text.isEmpty());
	chip->style()->unpolish(chip);
	chip->style()->polish(chip);
}

QWidget* SettingsDialog::BuildControlsTab()
{
	QWidget* page	  = new QWidget();
	QHBoxLayout* root = new QHBoxLayout(page);

	/* Left: the controller to configure, like the ports list of a console emulator. */
	m_controlsSidebar = new QListWidget(page);
	m_controlsSidebar->setIconSize(QSize(88, 48));
	m_controlsSidebar->setFixedWidth(250);
	m_controlsSidebar->setSpacing(2);
	m_controlsSidebar->setStyleSheet(
		"QListWidget{border:1px solid palette(mid);border-radius:8px;padding:4px;}"
		"QListWidget::item{padding:10px 8px;border-radius:6px;}"
		"QListWidget::item:selected{background:palette(highlight);color:palette(highlighted-text);}");
	for (Console c : kConsoles)
	{
		auto* item = new QListWidgetItem(QIcon(ControllerView::ImagePath(c)), QString::fromUtf8(Console_Name(c)));

		item->setData(Qt::UserRole, (int)c);
		m_controlsSidebar->addItem(item);
	}
	root->addWidget(m_controlsSidebar);

	QVBoxLayout* right = new QVBoxLayout();

	/* Top: which kind of device is being assigned (a segmented switch). */
	m_deviceKeyboard = new QPushButton(tr("Keyboard + Mouse"), page);
	m_devicePad		 = new QPushButton(tr("Gamepad"), page);
	for (QPushButton* b : {m_deviceKeyboard, m_devicePad})
	{
		b->setCheckable(true);
		b->setAutoExclusive(true);
		b->setCursor(Qt::PointingHandCursor);
	}
	m_deviceKeyboard->setChecked(true);
	m_deviceKeyboard->setStyleSheet("QPushButton{padding:7px 22px;border:1px solid palette(mid);"
									"border-top-left-radius:8px;border-bottom-left-radius:8px;}"
									"QPushButton:checked{background:palette(highlight);color:palette(highlighted-text);"
									"border-color:palette(highlight);}");
	m_devicePad->setStyleSheet("QPushButton{padding:7px 22px;border:1px solid palette(mid);"
							   "border-top-right-radius:8px;border-bottom-right-radius:8px;}"
							   "QPushButton:checked{background:palette(highlight);color:palette(highlighted-text);"
							   "border-color:palette(highlight);}");
	QPushButton* restore = new QPushButton(tr("Restore defaults"), page);

	connect(restore, &QPushButton::clicked, this, &SettingsDialog::OnRestoreControls);
	QHBoxLayout* top = new QHBoxLayout();
	top->setSpacing(0);
	top->addWidget(m_deviceKeyboard);
	top->addWidget(m_devicePad);
	top->addStretch(1);
	top->addWidget(restore);
	right->addLayout(top);

	m_controllerView = new ControllerView(page);
	right->addWidget(m_controllerView, 1);

	QLabel* help = new QLabel(tr("Click a button, then press a key to assign it (Esc cancels, right click clears it or opens more "
								 "options). The left stick of a gamepad always works as the d-pad, and a second pad plugs in "
								 "player 2 on V.Smile."),
							  page);
	help->setWordWrap(true);
	help->setStyleSheet("color: palette(mid);");
	right->addWidget(help);
	root->addLayout(right, 1);

	connect(m_deviceKeyboard, &QPushButton::toggled, this,
			[this](bool on)
			{
				if (on)
					m_controllerView->SetDevice(ControllerView::KeyboardMouse);
			});
	connect(m_devicePad, &QPushButton::toggled, this,
			[this](bool on)
			{
				if (on)
					m_controllerView->SetDevice(ControllerView::Gamepad);
			});
	connect(m_controllerView, &ControllerView::BindingActivated, this, &SettingsDialog::OnControllerButtonClicked);
	m_shownConsole = CONSOLE_VSMILE;
	FillControlsTable();
	m_controlsSidebar->setCurrentRow(0);
	connect(m_controlsSidebar, &QListWidget::currentRowChanged, this, [this](int) { OnConsoleForControlsChanged(); });
	return (page);
}

void SettingsDialog::FillControlsTable()
{
	int count			   = 0;
	const BindingDef* defs = Bindings_Get(m_shownConsole, &count);
	const QString key	   = ConsoleKeyOf(m_shownConsole);
	QVector<ControllerView::Binding> rows;

	for (int row = 0; row < count; row++)
	{
		ControllerView::Binding b;
		const QString name = QString::fromUtf8(defs[row].name);
		const QStringList keys =
			Value("Keyboard." + key, name, QString::fromUtf8(defs[row].keys)).split(',', Qt::SkipEmptyParts);
		const QStringList pads =
			Value("Gamepad." + key, name, QString::fromUtf8(defs[row].pad)).split(',', Qt::SkipEmptyParts);

		b.name	 = name;
		/* the V.Flash pad calls the button that V.Smile calls ABC (the book) Menu */
		if (m_shownConsole == CONSOLE_VFLASH && name == QLatin1String("ABC"))
			b.label = tr("Menu");
		b.key[0] = keys.value(0).trimmed();
		b.key[1] = keys.value(1).trimmed();
		b.pad[0] = pads.value(0).trimmed().toLower();
		b.pad[1] = pads.value(1).trimmed().toLower();
		b.mouse	 = Value("Mouse." + key, name, QString::fromUtf8(defs[row].mouse))
					   .split(',', Qt::SkipEmptyParts)
					   .value(0)
					   .trimmed();
		rows.append(b);
	}
	m_controllerView->SetConsole(m_shownConsole, rows);
}

void SettingsDialog::CommitControlsTable()
{
	const QString key = ConsoleKeyOf(m_shownConsole);

	for (const ControllerView::Binding& b : m_controllerView->Bindings())
	{
		QStringList keys, pads;

		for (const QString& k : b.key)
			if (!k.trimmed().isEmpty())
				keys << k.trimmed();
		for (const QString& p : b.pad)
			if (!p.trimmed().isEmpty())
				pads << p.trimmed();
		Put("Keyboard." + key, b.name, keys.join(","));
		Put("Gamepad." + key, b.name, pads.join(","));
		Put("Mouse." + key, b.name, b.mouse);
	}
}

void SettingsDialog::OnConsoleForControlsChanged()
{
	CommitControlsTable();
	QListWidgetItem* item = m_controlsSidebar->currentItem();

	m_shownConsole = item ? static_cast<Console>(item->data(Qt::UserRole).toInt()) : CONSOLE_VSMILE;
	FillControlsTable();
}

void SettingsDialog::OnControllerButtonClicked(int index)
{
	if (index < 0 || index >= m_controllerView->Bindings().size())
		return;
	BindingEditDialog dialog(m_controllerView->Bindings()[index], m_controllerView->CurrentDevice(), this);

	if (Dialogs::Exec(&dialog) == QDialog::Accepted)
		m_controllerView->SetBinding(index, dialog.Result());
}

void SettingsDialog::OnRestoreControls()
{
	int count			   = 0;
	const BindingDef* defs = Bindings_Get(m_shownConsole, &count);
	const QString key	   = ConsoleKeyOf(m_shownConsole);

	for (int i = 0; i < count; i++)
	{
		const QString name = QString::fromUtf8(defs[i].name);

		Put("Keyboard." + key, name, QString::fromUtf8(defs[i].keys));
		Put("Gamepad." + key, name, QString::fromUtf8(defs[i].pad));
		Put("Mouse." + key, name, QString::fromUtf8(defs[i].mouse));
	}
	FillControlsTable();
}

/* ---------------------------------------------------------------- Hotkeys */

namespace
{
struct HotkeyGroup
{
	const char* title;
	int keys[16]; /* Hotkey values, ended by -1 */
};

/* The order and grouping of the hotkeys page. */
const HotkeyGroup kHotkeyGroups[] = {
	{QT_TRANSLATE_NOOP("SettingsDialog", "General"),
	 {HK_PAUSE, HK_RESET, HK_FRAME_ADVANCE, HK_FULLSCREEN, HK_SCREENSHOT, HK_QUIT, -1}},
	{QT_TRANSLATE_NOOP("SettingsDialog", "Save states"), {HK_SAVE_STATE, HK_LOAD_STATE, HK_NEXT_SLOT, HK_PREV_SLOT, -1}},
	{QT_TRANSLATE_NOOP("SettingsDialog", "Speed"),
	 {HK_FAST_FORWARD, HK_SLOW_MOTION, HK_SPEED_UP, HK_SPEED_DOWN, HK_SPEED_RESET, HK_REWIND, -1}},
	{QT_TRANSLATE_NOOP("SettingsDialog", "Sound"), {HK_MUTE, HK_VOLUME_UP, HK_VOLUME_DOWN, -1}},
	{QT_TRANSLATE_NOOP("SettingsDialog", "Picture"),
	 {HK_NEXT_FILTER, HK_SCALE_UP, HK_SCALE_DOWN, HK_RESOLUTION_UP, HK_RESOLUTION_DOWN, HK_SHOW_FPS, -1}},
	{QT_TRANSLATE_NOOP("SettingsDialog", "Free camera"),
	 {HK_FREECAM_TOGGLE, HK_FREECAM_RESET, HK_FREECAM_FORWARD, HK_FREECAM_BACK, HK_FREECAM_LEFT, HK_FREECAM_RIGHT,
	  HK_FREECAM_UP, HK_FREECAM_DOWN, HK_FREECAM_LOOK_LEFT, HK_FREECAM_LOOK_RIGHT, HK_FREECAM_LOOK_UP,
	  HK_FREECAM_LOOK_DOWN, -1}},
};
} // namespace

QWidget* SettingsDialog::BuildHotkeysTab()
{
	QWidget* page		= new QWidget();
	QVBoxLayout* layout = new QVBoxLayout(page);

	QLineEdit* search = new QLineEdit(page);

	search->setPlaceholderText(tr("Search actions..."));
	search->setClearButtonEnabled(true);
	connect(search, &QLineEdit::textChanged, this, &SettingsDialog::FilterHotkeys);
	QPushButton* restore = new QPushButton(tr("Restore defaults"), page);

	connect(restore, &QPushButton::clicked, this, &SettingsDialog::OnRestoreHotkeys);
	QHBoxLayout* top = new QHBoxLayout();
	top->addWidget(search, 1);
	top->addWidget(restore);
	layout->addLayout(top);

	/* column titles, aligned with the chips of the cards below */
	QHBoxLayout* heads = new QHBoxLayout();
	heads->setContentsMargins(14, 0, 24, 0);
	QLabel* a = new QLabel(tr("Action"), page);
	QLabel* k = new QLabel(tr("Keyboard"), page);
	QLabel* p = new QLabel(tr("Gamepad"), page);

	k->setFixedWidth(170);
	p->setFixedWidth(150);
	for (QLabel* l : {a, k, p})
		l->setStyleSheet("color: palette(mid); font-weight: bold;");
	heads->addWidget(a, 1);
	heads->addWidget(k);
	heads->addWidget(p);
	layout->addLayout(heads);

	QScrollArea* scroll = new QScrollArea(page);

	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	m_hotkeyHost = new QWidget();
	m_hotkeyHost->setStyleSheet(
		"QFrame#hotkeyRow{background:palette(base);border:1px solid palette(midlight);border-radius:9px;}"
		"QFrame#hotkeyRow:hover{border-color:palette(highlight);}"
		"QLabel#hotkeyTitle{font-weight:bold;font-size:13px;color:palette(highlight);padding:12px 4px 2px 4px;}"
		"QPushButton#chip{background:palette(window);border:1px solid palette(mid);border-radius:7px;"
		"padding:5px 10px;min-height:20px;}"
		"QPushButton#chip:hover{border-color:palette(highlight);}"
		"QPushButton#chip[empty=\"true\"]{color:palette(mid);border-style:dashed;}");
	m_hotkeyLayout = new QVBoxLayout(m_hotkeyHost);
	m_hotkeyLayout->setContentsMargins(2, 0, 8, 8);
	m_hotkeyLayout->setSpacing(5);
	scroll->setWidget(m_hotkeyHost);
	layout->addWidget(scroll, 1);

	QLabel* help = new QLabel(tr("Click a key or gamepad cell to change it. A gamepad combination such as Select + Start "
								 "needs both buttons held."),
							  page);
	help->setWordWrap(true);
	help->setStyleSheet("color: palette(mid);");
	layout->addWidget(help);
	FillHotkeysTable();
	return (page);
}

void SettingsDialog::FillHotkeysTable()
{
	int count			  = 0;
	const HotkeyDef* defs = Hotkeys_Get(&count);

	/* start from an empty list: this also runs for "Restore defaults" */
	while (QLayoutItem* item = m_hotkeyLayout->takeAt(0))
	{
		if (item->widget())
			item->widget()->deleteLater();
		delete item;
	}
	m_hotkeyRows.clear();
	m_hotkeyTitles.clear();

	int groupIndex = 0;

	for (const HotkeyGroup& group : kHotkeyGroups)
	{
		QLabel* title = new QLabel(QCoreApplication::translate("SettingsDialog", group.title).toUpper(), m_hotkeyHost);

		title->setObjectName("hotkeyTitle");
		m_hotkeyLayout->addWidget(title);
		m_hotkeyTitles.append(title);
		for (int n = 0; group.keys[n] >= 0; n++)
		{
			const int index = group.keys[n];

			if (index >= count)
				continue;
			const QString name = QString::fromUtf8(defs[index].name);
			HotkeyRow row;

			row.index	= index;
			row.group	= groupIndex;
			row.label	= QString::fromUtf8(defs[index].label);
			row.keyText = Value("Hotkeys", name, QString::fromUtf8(defs[index].key)).trimmed();
			row.padText = Value("HotkeysPad", name, QString::fromUtf8(defs[index].pad)).trimmed().toLower();
			row.frame	= new QFrame(m_hotkeyHost);
			row.frame->setObjectName("hotkeyRow");
			QHBoxLayout* h = new QHBoxLayout(row.frame);

			h->setContentsMargins(12, 6, 10, 6);
			h->addWidget(new QLabel(row.label, row.frame), 1);
			row.key = new QPushButton(row.frame);
			row.pad = new QPushButton(row.frame);
			for (QPushButton* chip : {row.key, row.pad})
			{
				chip->setObjectName("chip");
				chip->setCursor(Qt::PointingHandCursor);
				chip->setFocusPolicy(Qt::NoFocus);
			}
			row.key->setFixedWidth(170);
			row.pad->setFixedWidth(150);
			SetChipText(row.key, row.keyText);
			SetChipText(row.pad, PadComboDialog::Pretty(row.padText));
			h->addWidget(row.key);
			h->addWidget(row.pad);
			m_hotkeyLayout->addWidget(row.frame);

			const int at = (int)m_hotkeyRows.size();

			connect(row.key, &QPushButton::clicked, this,
					[this, at]()
					{
						HotkeyRow& r = m_hotkeyRows[at];
						KeyCaptureDialog dialog(r.label, this);

						if (Dialogs::Exec(&dialog) == QDialog::Accepted)
						{
							r.keyText = dialog.Name();
							SetChipText(r.key, r.keyText);
						}
					});
			connect(row.pad, &QPushButton::clicked, this,
					[this, at]()
					{
						HotkeyRow& r = m_hotkeyRows[at];
						PadComboDialog dialog(r.label, r.padText, this);

						if (Dialogs::Exec(&dialog) == QDialog::Accepted)
						{
							r.padText = dialog.Result();
							SetChipText(r.pad, PadComboDialog::Pretty(r.padText));
						}
					});
			m_hotkeyRows.append(row);
		}
		groupIndex++;
	}
	m_hotkeyLayout->addStretch(1);
}

void SettingsDialog::FilterHotkeys(const QString& text)
{
	const QString needle = text.trimmed();
	QVector<int> shown(m_hotkeyTitles.size(), 0);

	for (const HotkeyRow& r : m_hotkeyRows)
	{
		const bool match = needle.isEmpty() || r.label.contains(needle, Qt::CaseInsensitive) ||
						   r.keyText.contains(needle, Qt::CaseInsensitive) ||
						   PadComboDialog::Pretty(r.padText).contains(needle, Qt::CaseInsensitive);

		r.frame->setVisible(match);
		if (match && r.group < shown.size())
			shown[r.group]++;
	}
	for (int i = 0; i < m_hotkeyTitles.size(); i++)
		m_hotkeyTitles[i]->setVisible(shown[i] > 0);
}

void SettingsDialog::CommitHotkeysTable()
{
	int count			  = 0;
	const HotkeyDef* defs = Hotkeys_Get(&count);

	for (const HotkeyRow& r : m_hotkeyRows)
	{
		if (r.index >= count)
			continue;
		Put("Hotkeys", QString::fromUtf8(defs[r.index].name), r.keyText.trimmed());
		Put("HotkeysPad", QString::fromUtf8(defs[r.index].name), r.padText.trimmed().toLower());
	}
}

void SettingsDialog::OnRestoreHotkeys()
{
	int count			  = 0;
	const HotkeyDef* defs = Hotkeys_Get(&count);

	for (int i = 0; i < count; i++)
	{
		Put("Hotkeys", QString::fromUtf8(defs[i].name), QString::fromUtf8(defs[i].key));
		Put("HotkeysPad", QString::fromUtf8(defs[i].name), QString::fromUtf8(defs[i].pad));
	}
	FillHotkeysTable();
}

/* ------------------------------------------------------------------ Touch */

#ifdef VDREAM_MOBILE_UI
DeadZone::Values SettingsDialog::PendingDeadZone() const
{
	DeadZone::Values values;

	if (!m_deadZoneOn)
		return (values);
	values.enabled = m_deadZoneOn->isChecked();
	values.left	   = m_deadZoneSide[0]->value();
	values.top	   = m_deadZoneSide[1]->value();
	values.right   = m_deadZoneSide[2]->value();
	values.bottom  = m_deadZoneSide[3]->value();
	return (DeadZone::Clamped(values));
}
#endif

QWidget* SettingsDialog::BuildTouchTab()
{
	SettingsManager& settings = SettingsManager::Instance();
	QWidget* page			  = new QWidget();
	QFormLayout* form		  = new QFormLayout(page);

	m_touchVisibility = new QComboBox(page);
	m_touchVisibility->addItem(tr("Automatic (touch screens only)"), "auto");
	m_touchVisibility->addItem(tr("Always"), "always");
	m_touchVisibility->addItem(tr("Never"), "never");
	m_touchVisibility->setCurrentIndex(
		qMax(0, m_touchVisibility->findData(settings.Value("Touch/Visibility", "auto").toString())));
	form->addRow(tr("On-screen controls:"), m_touchVisibility);

	m_touchDirection = new QComboBox(page);
	m_touchDirection->addItem(tr("Joystick"), "joystick");
	m_touchDirection->addItem(tr("D-pad"), "dpad");
	m_touchDirection->setCurrentIndex(
		qMax(0, m_touchDirection->findData(settings.Value("Touch/DirectionControl", "joystick").toString())));
	form->addRow(tr("Direction control:"), m_touchDirection);

	m_touchOpacity = new QSlider(Qt::Horizontal, page);
	m_touchOpacity->setRange(10, 100);
	m_touchOpacity->setValue(qRound(settings.Value("Touch/GlobalOpacity", 0.7).toDouble() * 100));
	form->addRow(tr("Opacity of all controls:"), m_touchOpacity);

	QPushButton* reset = new QPushButton(tr("Reset all touch layouts"), page);
	connect(reset, &QPushButton::clicked, this, [this]() { m_resetTouchLayouts = true; });
	form->addRow(QString(), reset);

#ifdef VDREAM_MOBILE_UI
	/* The part of the screen a clip-on controller covers (8BitDo, Razer Kishi, Backbone...): the app and the game
	 * use what is left. */
	const DeadZone::Values dead = DeadZone::Load();
	const QString sides[4]		= {tr("Left:"), tr("Top:"), tr("Right:"), tr("Bottom:")};
	const int saved[4]			= {dead.left, dead.top, dead.right, dead.bottom};

	m_deadZoneOn = new QCheckBox(tr("Dead zone for a clip-on controller"), page);
	m_deadZoneOn->setChecked(dead.enabled);
	form->addRow(QString(), m_deadZoneOn);

	QLabel* deadHelp = new QLabel(tr("Reserves the part of the screen that a controller attached to the phone covers. "
									 "The interface and the games are shown only in the rest of the screen, as if the phone "
									 "had less of it. The most you can reserve is %1% for each side and %2% for the two "
									 "sides of an axis together.")
									  .arg(DeadZone::kMaxSide)
									  .arg(DeadZone::kMaxAxis),
								  page);

	deadHelp->setWordWrap(true);
	form->addRow(QString(), deadHelp);
	for (int i = 0; i < 4; i++)
	{
		QSlider* slider = new QSlider(Qt::Horizontal, page);
		QLabel* value	= new QLabel(page);
		QWidget* row	= new QWidget(page);
		QHBoxLayout* h	= new QHBoxLayout(row);

		slider->setRange(0, DeadZone::kMaxSide);
		slider->setValue(saved[i]);
		value->setMinimumWidth(48);
		value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		h->setContentsMargins(0, 0, 0, 0);
		h->addWidget(slider, 1);
		h->addWidget(value);
		form->addRow(sides[i], row);
		m_deadZoneSide[i] = slider;

		/* the two sides of an axis share the ceiling: the one being dragged gives way */
		const int other = i ^ 2; /* left <-> right, top <-> bottom */

		connect(slider, &QSlider::valueChanged, this,
				[this, i, other, value](int v)
				{
					const int room = DeadZone::kMaxAxis - m_deadZoneSide[other]->value();

					if (v > room)
					{
						m_deadZoneSide[i]->setValue(room);
						return;
					}
					value->setText(QStringLiteral("%1%").arg(v));
					emit DeadZoneChanged(PendingDeadZone());
				});
		value->setText(QStringLiteral("%1%").arg(saved[i]));
	}
	auto enableSides = [this](bool on)
	{
		for (QSlider* slider : m_deadZoneSide)
			slider->setEnabled(on);
		emit DeadZoneChanged(PendingDeadZone());
	};

	connect(m_deadZoneOn, &QCheckBox::toggled, this, enableSides);
	for (QSlider* slider : m_deadZoneSide)
		slider->setEnabled(dead.enabled);
#endif

	QLabel* help = new QLabel(
		tr("Each console has its own layout. To move, resize or fade individual controls, open the in-game menu "
		   "(Esc, the Back button on Android, or the menu button on screen) and choose \"Edit touch controls\". "
		   "To use your own art, drop PNG files named after the control (custom_Red.png, custom_Enter.png, custom_DPad.png...) in assets/mobile/touch/."),
		page);
	help->setWordWrap(true);
	form->addRow(QString(), help);
	return (page);
}

/* ----------------------------------------------------------- Achievements */

QWidget* SettingsDialog::BuildAchievementsTab()
{
	/* its options apply at once, so Apply and Cancel have nothing to do for this tab */
	return (new RaPanel());
}

/* ------------------------------------------------------------ Apply / OK */

void SettingsDialog::OnApply()
{
	SettingsManager& settings = SettingsManager::Instance();

	/* vdream.ini */
	settings.SetCoreLaunchMode(static_cast<LaunchMode>(m_launchMode->currentData().toInt()));
	for (Console c : kConsoles)
	{
		QStringList folders;

		for (int i = 0; i < m_romFolders[c]->count(); i++)
			folders << m_romFolders[c]->item(i)->data(Qt::UserRole).toString();
		settings.SetRomFolders(c, folders);
	}
	settings.SetRecursiveScan(m_recursive->isChecked());
	settings.SetShowBinNextToCue(m_showBin->isChecked());
	settings.SetShowAllGames(m_showAll->isChecked());
	settings.SetThemeMode(m_theme->currentData().toString());
	settings.SetLanguage(m_language->currentData().toString());
	if (m_orientation)
	{
		settings.SetDeviceOrientation(m_orientation->currentData().toString());
		settings.SetPortraitFlip(m_portraitFlip->currentData().toString());
		settings.SetLandscapeFlip(m_landscapeFlip->currentData().toString());
		DeviceOrientation::ApplySaved();
	}
	ThemeManager::SetMode(m_theme->currentData().toString());
	if (m_checkUpdates)
		settings.SetCheckUpdatesOnStartup(m_checkUpdates->isChecked());
	settings.SetValue("Touch/Visibility", m_touchVisibility->currentData().toString());
	settings.SetValue("Touch/DirectionControl", m_touchDirection->currentData().toString());
	settings.SetValue("Touch/GlobalOpacity", m_touchOpacity->value() / 100.0);
#ifdef VDREAM_MOBILE_UI
	DeadZone::Save(PendingDeadZone());
#endif
	if (m_resetTouchLayouts)
	{
		for (Console c : kConsoles)
			settings.Remove("Touch." + ConsoleKeyOf(c));
		m_resetTouchLayouts = false;
	}
	settings.Sync();

	/* vdcore.ini */
	CommitControlsTable();
	CommitHotkeysTable();
	for (Console c : kConsoles)
	{
		const QString key = ConsoleKeyOf(c);

		Put("Bios", key, m_biosPath[c]->text().trimmed());
		Put("Bios", "Use." + key, (c == CONSOLE_VFLASH || m_useBios[c]->isChecked()) ? "true" : "false");
		Put("Emulation", "Rewind." + key, QString::number(m_rewind[c]->value()));
	}
	for (int g = 0; g < 2; g++)
	{
		const Group& w = m_group[g];
		auto tf		   = [](bool v) { return (v ? QString("true") : QString("false")); };

		if (w.backend)
			PutGroup("Graphics", g, "Backend", w.backend->currentData().toString());
		PutGroup("Graphics", g, "Filter", w.filter->currentText());
		PutGroup("Graphics", g, "Aspect", w.aspect->currentText());
		PutGroup("Graphics", g, "AspectPortrait", w.aspectPortrait->currentText());
		if (w.rasterizer)
		{
			PutGroup("Graphics", g, "Renderer", w.rasterizer->currentData().toString());
			if (!w.gpuAdapter->currentData().toString().isEmpty())
				PutGroup("Graphics", g, "GpuAdapter", w.gpuAdapter->currentData().toString());
		}
		/* with the software renderer the list only offers x1: keep the saved choice for the GPU one */
		if (w.scale && w.rasterizer->currentData().toString() != "software" &&
			w.rasterizer->currentData().toString() != "null")
			PutGroup("Graphics", g, "Resolution", QString::number(w.scale->currentData().toInt()));
		if (w.textureFilter)
			PutGroup("Graphics", g, "TextureFilter", w.textureFilter->currentData().toString());

		if (w.stretchVideo)
			PutGroup("Graphics", g, "StretchVideo", tf(w.stretchVideo->isChecked()));
		PutGroup("Graphics", g, "Fullscreen", tf(w.fullscreen->isChecked()));
		PutGroup("Graphics", g, "IntegerScale", tf(w.integer->isChecked()));
		PutGroup("Graphics", g, "VSync", tf(w.vsync->isChecked()));
		PutGroup("Graphics", g, "ShowFps", tf(w.showFps->isChecked()));
		PutGroup("Audio", g, "Backend", w.audioBackend->currentData().toString());
		PutGroup("Audio", g, "Device", w.device->currentData().toString());
		PutGroup("Audio", g, "Volume", QString::number(w.volume->value()));
		PutGroup("Audio", g, "Muted", tf(w.muted->isChecked()));
		if (w.interpolation)
			PutGroup("Audio", g, "Interpolation", w.interpolation->currentData().toString());
		PutGroup("Audio", g, "Smoothing", w.smoothing->currentData().toString());
		PutGroup("Emulation", g, "CpuMode", w.cpuMode->currentData().toString());
		if (w.dspMode)
		{
			PutGroup("Emulation", g, "DspMode", w.dspMode->currentData().toString());
			PutGroup("Emulation", g, "DiscSpeed", QString::number(w.discSpeed->value()));
			PutGroup("Emulation", g, "PreloadDisc", tf(w.preloadDisc->isChecked()));
		}
		PutGroup("Emulation", g, "Threads", QString::number(w.threads->value()));
		PutGroup("Emulation", g, "Speed", QString::number(w.speed->value()));
		PutGroup("Emulation", g, "FastForwardSpeed", QString::number(w.fast->value()));
		PutGroup("Emulation", g, "SlowMotionSpeed", QString::number(w.slow->value()));
		PutGroup("Emulation", g, "FrameSkip", QString::number(w.frameSkip->value()));
		PutGroup("Emulation", g, "PauseOnFocusLoss", tf(w.pauseOnFocus->isChecked()));
		if (g == 1)
			PutGroup("Emulation", g, "SkipIntro", tf(w.skipIntro->isChecked()));
		else
			Put("Emulation", "SkipIntro", tf(w.skipIntro->isChecked())); /* read by the V.Smile BIOS */
	}
	Put("Emulation", "Region", m_region->currentText());
	Put("Emulation", "AutoDetectConsole", m_autoDetect->isChecked() ? "true" : "false");
	Put("Emulation", "AutoFallback", m_autoFallback->isChecked() ? "true" : "false");

	for (auto it = m_pending.constBegin(); it != m_pending.constEnd(); ++it)
	{
		const int slash = it.key().indexOf('/');

		CoreSettings::SetString(it.key().left(slash), it.key().mid(slash + 1), it.value());
	}
	CoreSettings::Save();
	emit SettingsApplied();
}

void SettingsDialog::OnAccept()
{
	OnApply();
	accept();
}
