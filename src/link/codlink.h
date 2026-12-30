#pragma once
// The Crystallography Open Database through LibreXRD's search window. What it fetches is kept in one folder that both
// programs use.
#include <QStringList>

class QDialog;
class QWidget;

namespace lm {

bool searchOpenDatabase(QWidget *parent);   // true: structures were added
QDialog *openDatabaseWindow(QWidget *parent);   // the same search, not modal (commands from outside); accepted: structures were added
void searchOpenDatabaseFor(QDialog *window, const QString &text);   // a search in that window (goes online)
QStringList fetchedStructures();            // the CIFs fetched so far, by either program

}  // namespace lm
