#ifndef VDREAM_RA_DIALOG_H
#define VDREAM_RA_DIALOG_H

#include <QDialog>

/* Help > RetroAchievements: the same panel Settings > Achievements shows. */
class RaDialog : public QDialog
{
	Q_OBJECT

  public:
	explicit RaDialog(QWidget* parent = nullptr);
};

#endif
