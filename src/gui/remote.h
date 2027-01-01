#pragma once
// Driving the window from outside: librematerials-cli --remote COMMAND [arguments], for people, scripts and AI agents.
// The window listens from the start on a local socket of this user (same computer): in a private folder of the user on Linux and
// macOS, a pipe for this user only on Windows (remotename.h); $LIBREMATERIALS_REMOTE names another. Only the window opened first
// listens (it holds a lock as long as it lives). At most 8 connections at once; a command must arrive whole within 10 s. One JSON
// object per line:
//   {"cmd":"select","args":["2"],"cwd":"/data"}  ->  {"ok":true,...}   or {"ok":false,"error":"...","choices":["..."]}
// commands() is the one list of actions. bind() names the commands of every control (property "commands"); uncovered() lists the
// controls without one, and the window test fails when there are any.
#include <QJsonObject>
#include <QLockFile>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVector>
#include <QWidget>
#include <functional>
#include <memory>

class MainWindow;
class QDialog;
class QLocalServer;
class QLocalSocket;
class QTableWidget;

class Remote : public QObject {
    Q_OBJECT
public:
    using Run = std::function<QJsonObject(QStringList)>;
    struct Command { QString name, args, help, example; Run run; };
    explicit Remote(MainWindow *w);
    ~Remote() override;
    const QVector<Command> &commands() const { return commands_; }
    bool listen(QString *why);   // false: another window has the socket
    QJsonObject handle(const QJsonObject &request);
    QStringList uncovered();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;   // notes every modal dialog shown

private:
    bool busy();   // a window action is still in a dialog's event loop, or a dialog it showed is open
    // writes data to f, never through a link: replaced atomically with replace, else made new (never over a file that appeared meanwhile)
    static bool place(const QString &f, bool replace, const QByteArray &data, QString *why);
    void add(const char *name, const char *args, const char *help, const char *example, Run run);
    void addSample();   // new, open, import, save, export, send, the composition
    void addTable();    // the table of measurements, its rows and their menu
    void addReferences();
    void bind();
    void read(QLocalSocket *s);
    QString path(const QString &p) const;
    QJsonObject state() const;
    QJsonObject target(QStringList a, const QString &command, const QStringList &ends, QString *file, bool *replace) const;   // FILE [--replace]
    QJsonObject unsaved(const QString &command) const;   // empty: nothing unsaved
    QJsonObject row(const QString &n, int *r) const;     // a row of the table shown (from 1); empty: found
    QJsonObject evidence() const;
    QTableWidget *shownTable() const;
    MainWindow *w_;
    QVector<Command> commands_;
    QString cwd_;
    int depth_ = 0;
    bool quitting_ = false;   // quit asked, the window closes in a moment: no more changes
    QString quitWhy_;         // why the last quit was dropped (state: "quit")
    QVector<QPair<QPointer<QWidget>, int>> modal_;   // modal dialogs shown, with the event-loop level they were shown at
    int clients_ = 0;
    QPointer<QDialog> search_;   // the open database's search window
    std::unique_ptr<QLockFile> lock_;
    QLocalServer *server_ = nullptr;
};
