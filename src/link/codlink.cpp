#include "link/codlink.h"

#include "core/cod.h"
#include "gui/coddialog.h"

#include <QDir>

namespace lm {

bool searchOpenDatabase(QWidget *parent) {
    CodDialog d(parent);
    return d.exec() == QDialog::Accepted && !d.files().isEmpty();
}

QDialog *openDatabaseWindow(QWidget *parent) {
    auto *d = new CodDialog(parent);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->show();
    return d;
}

void searchOpenDatabaseFor(QDialog *window, const QString &text) {
    if (auto *d = qobject_cast<CodDialog *>(window)) d->searchFor(text);
}

QStringList fetchedStructures() {
    QStringList l;
    for (const QFileInfo &f : QDir(xrd::codFolder()).entryInfoList({"*.cif"}, QDir::Files, QDir::Name)) l << f.absoluteFilePath();
    return l;
}

}  // namespace lm
