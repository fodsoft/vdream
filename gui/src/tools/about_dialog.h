#ifndef VDREAM_ABOUT_DIALOG_H
#define VDREAM_ABOUT_DIALOG_H

#include <QDialog>

/* Help > About: the logo, the version, what V.Dream is and where to find it. */
class AboutDialog : public QDialog
{
	Q_OBJECT

  public:
	explicit AboutDialog(QWidget* parent = nullptr);
};

#endif
