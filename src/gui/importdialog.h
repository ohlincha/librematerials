#pragma once
// New sample from a folder: the files with their suggested technique and sample, to confirm or correct
// (several rows at once: select them, pick or type a sample, Set). Analyses nothing itself.
#include "core/importer.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QLineEdit;
class QTableWidget;

class ImportDialog : public QDialog {
    Q_OBJECT
public:
    ImportDialog(const QString &folder, QWidget *parent = nullptr);
    QVector<lm::ImportRow> rows() const;   // as confirmed
    QString name() const;
    QString chemistry() const;             // "" : none

private:
    void fill();
    void setSelectedStage();
    void updateSummary();

    QVector<lm::ImportRow> m_rows;
    QLineEdit *m_name = nullptr;
    QComboBox *m_chem = nullptr, *m_stageFor = nullptr;
    QTableWidget *m_table = nullptr;
    QLabel *m_summary = nullptr;
};
