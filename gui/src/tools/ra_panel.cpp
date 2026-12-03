// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "ra_panel.h"
#include "ra_client.h"
#include "settings/settings_manager.h"
#include <QCheckBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

extern "C"
{
#include "core.h"
}

namespace
{
constexpr int kIconSize = 64;
}

RaPanel::RaPanel(QWidget* parent) : QWidget(parent)
{
	SettingsManager& settings = SettingsManager::Instance();

	RaClient::Instance().Start();

	auto* layout = new QVBoxLayout(this);

	/* sign in / account */
	m_pages = new QStackedWidget(this);

	auto* loginPage = new QWidget(m_pages);
	auto* loginForm = new QVBoxLayout(loginPage);
	auto* intro		= new QLabel(tr("Sign in with your RetroAchievements account to earn achievements while you play."),
								 loginPage);

	loginForm->setContentsMargins(0, 0, 0, 0);
	intro->setWordWrap(true);
	m_user = new QLineEdit(RaClient::Instance().SavedUser(), loginPage);
	m_user->setPlaceholderText(tr("Username"));
	m_password = new QLineEdit(loginPage);
	m_password->setPlaceholderText(tr("Password"));
	m_password->setEchoMode(QLineEdit::Password);
	m_loginButton = new QPushButton(tr("Log in"), loginPage);
	m_status	  = new QLabel(loginPage);
	m_status->setWordWrap(true);

	auto* register_ = new QLabel(tr("<a href=\"https://retroachievements.org\">Create an account on retroachievements.org</a>"),
								 loginPage);

	register_->setOpenExternalLinks(true);
	loginForm->addWidget(intro);
	loginForm->addWidget(m_user);
	loginForm->addWidget(m_password);
	loginForm->addWidget(m_loginButton, 0, Qt::AlignLeft);
	loginForm->addWidget(m_status);
	loginForm->addWidget(register_);

	auto* accountPage = new QWidget(m_pages);
	auto* accountRow  = new QHBoxLayout(accountPage);
	auto* logout	  = new QPushButton(tr("Log out"), accountPage);

	accountRow->setContentsMargins(0, 0, 0, 0);
	m_account = new QLabel(accountPage);
	m_account->setTextFormat(Qt::RichText);
	accountRow->addWidget(m_account, 1);
	accountRow->addWidget(logout);

	m_pages->addWidget(loginPage);
	m_pages->addWidget(accountPage);

	auto* account	  = new QGroupBox(tr("Account"), this);
	auto* accountBox = new QVBoxLayout(account);

	accountBox->addWidget(m_pages);
	layout->addWidget(account);

	/* options */
	auto* options	  = new QGroupBox(tr("Options"), this);
	auto* optionsBox = new QVBoxLayout(options);
	auto* hardcore	  = new QCheckBox(tr("Hardcore mode (save states, rewind and slow motion are disabled)"), options);
	auto* notices	  = new QCheckBox(tr("Show a message when an achievement unlocks"), options);
	auto* autoLoad	  = new QCheckBox(tr("Recognise the game when it starts"), options);

	hardcore->setChecked(settings.HardcoreAchievements());
	notices->setChecked(settings.AchievementNotices());
	autoLoad->setChecked(settings.AchievementsAutoLoad());
	optionsBox->addWidget(hardcore);
	optionsBox->addWidget(notices);
	optionsBox->addWidget(autoLoad);
	layout->addWidget(options);

	/* the running game */
	auto* game	  = new QGroupBox(tr("Current game"), this);
	auto* gameBox = new QVBoxLayout(game);
	auto* head	  = new QHBoxLayout();
	auto* texts	  = new QVBoxLayout();

	m_icon = new QLabel(game);
	m_icon->setFixedSize(kIconSize, kIconSize);
	m_icon->setAlignment(Qt::AlignCenter);
	m_gameTitle = new QLabel(game);
	m_gameTitle->setTextFormat(Qt::RichText);
	m_gameTitle->setWordWrap(true);
	m_gameLine = new QLabel(game);
	m_gameLine->setWordWrap(true);
	m_presence = new QLabel(game);
	m_presence->setWordWrap(true);
	texts->addWidget(m_gameTitle);
	texts->addWidget(m_gameLine);
	texts->addWidget(m_presence);
	texts->addStretch(1);
	head->addWidget(m_icon, 0, Qt::AlignTop);
	head->addLayout(texts, 1);
	m_list = new QListWidget(game);
	m_list->setMinimumHeight(140);
	gameBox->addLayout(head);
	gameBox->addWidget(m_list, 1);
	layout->addWidget(game, 1);

	m_support = new QLabel(this);
	m_support->setWordWrap(true);
	m_support->setTextFormat(Qt::RichText);
	layout->addWidget(m_support);

	connect(m_loginButton, &QPushButton::clicked, this, &RaPanel::OnLogin);
	connect(m_password, &QLineEdit::returnPressed, this, &RaPanel::OnLogin);
	connect(m_user, &QLineEdit::returnPressed, this, &RaPanel::OnLogin);
	connect(logout, &QPushButton::clicked, this, []() { RaClient::Instance().Logout(); });
	connect(hardcore, &QCheckBox::toggled, this,
			[](bool on)
			{
				SettingsManager::Instance().SetHardcoreAchievements(on);
				Achievements_SetHardcore(on);
			});
	connect(notices, &QCheckBox::toggled, this, [](bool on) { SettingsManager::Instance().SetAchievementNotices(on); });
	connect(autoLoad, &QCheckBox::toggled, this,
			[](bool on)
			{
				SettingsManager::Instance().SetAchievementsAutoLoad(on);
				RaClient::Instance().RelookGame();
			});
	connect(&RaClient::Instance(), &RaClient::LoginFinished, this, &RaPanel::OnLoginFinished);
	connect(&RaClient::Instance(), &RaClient::LoggedOut, this, &RaPanel::Refresh);
	connect(&RaClient::Instance(), &RaClient::GameChanged, this, &RaPanel::RefreshGame);
	Refresh();
}

void RaPanel::OnLogin()
{
	if (m_user->text().trimmed().isEmpty() || m_password->text().isEmpty())
	{
		m_status->setText(tr("Enter your username and password."));
		return;
	}
	m_loginButton->setEnabled(false);
	m_status->setText(tr("Signing in..."));
	RaClient::Instance().Login(m_user->text().trimmed(), m_password->text());
}

void RaPanel::OnLoginFinished(bool ok, const QString& error)
{
	m_loginButton->setEnabled(true);
	m_password->clear();
	m_status->setText(ok ? QString() : tr("Could not sign in: %1").arg(error));
	Refresh();
}

void RaPanel::Refresh()
{
	AchievementsUser user;
	const bool in = Achievements_GetUser(&user);

	m_pages->setCurrentIndex(in ? 1 : 0);
	if (in)
		m_account->setText(tr("Signed in as <b>%1</b> &middot; %2 points (%3 in softcore)")
							   .arg(QString::fromUtf8(user.name))
							   .arg(user.score)
							   .arg(user.softcoreScore));

	bool any = false;

	for (Console c : { CONSOLE_VSMILE, CONSOLE_VSMILEBABY, CONSOLE_VFLASH })
		any = any || Achievements_IsSupported(c);
	m_support->setText(any ? QString()
						   : tr("RetroAchievements does not have achievement sets for V.Smile, V.Smile Baby or V.Flash yet. "
								"You can sign in now; achievements will work as soon as these systems are added there."));
	RefreshGame();
}

void RaPanel::RefreshGame()
{
	const RaGame& game = RaClient::Instance().Game();

	m_list->clear();
	m_presence->setText(game.presence);
	m_icon->clear();
	m_gameTitle->clear();
	m_gameLine->clear();

	switch (game.state)
	{
	case RaGameState::None:
		m_gameLine->setText(tr("Start a game to see its achievements here."));
		return;
	case RaGameState::SignedOut:
		m_gameLine->setText(tr("Sign in to look this game up on RetroAchievements."));
		return;
	case RaGameState::Unsupported:
		m_gameLine->setText(tr("RetroAchievements cannot identify games of this console yet, so there are no achievements to earn."));
		return;
	case RaGameState::Looking:
		m_gameLine->setText(tr("Looking the game up..."));
		return;
	case RaGameState::Unknown:
		m_gameLine->setText(game.error.isEmpty() ? tr("This game has no achievements on RetroAchievements.")
												 : tr("No achievements for this game: %1").arg(game.error));
		return;
	case RaGameState::Loaded:
		break;
	}

	if (!game.icon.isNull())
		m_icon->setPixmap(game.icon.scaled(kIconSize, kIconSize, Qt::KeepAspectRatio, Qt::SmoothTransformation));
	m_gameTitle->setText(QStringLiteral("<b>%1</b>").arg(game.title.toHtmlEscaped()));
	if (game.total == 0)
		m_gameLine->setText(tr("This game has no achievements yet."));
	else
		m_gameLine->setText(tr("%1 of %2 achievements, %3 of %4 points")
								.arg(game.unlocked)
								.arg(game.total)
								.arg(game.pointsUnlocked)
								.arg(game.pointsTotal));

	AchievementInfo list[256];
	const int count = Achievements_GetList(list, 256);

	for (int i = 0; i < count; i++)
	{
		auto* item = new QListWidgetItem(QStringLiteral("%1 (%2) - %3")
											 .arg(QString::fromUtf8(list[i].title))
											 .arg(list[i].points)
											 .arg(QString::fromUtf8(list[i].description)),
										 m_list);

		item->setCheckState(list[i].unlocked ? Qt::Checked : Qt::Unchecked);
		item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
	}
}
