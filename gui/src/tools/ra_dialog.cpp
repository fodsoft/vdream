#include "ra_dialog.h"
#include "ra_panel.h"
#include <QDialogButtonBox>
#include <QVBoxLayout>

RaDialog::RaDialog(QWidget* parent) : QDialog(parent)
{
	setWindowTitle(tr("RetroAchievements"));
	setMinimumWidth(520);

	auto* layout  = new QVBoxLayout(this);
	auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);

	layout->addWidget(new RaPanel(this), 1);
	layout->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
}
