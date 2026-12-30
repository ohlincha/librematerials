#pragma once
// Driving the window from outside: librematerials-cli --remote COMMAND [arguments], for people, scripts and AI agents. Local
// socket (same user, same computer; remotename.h): on Unix in a private folder of the user, on Windows the pipe
// librematerials-<user>; $LIBREMATERIALS_REMOTE names it otherwise. One JSON object per line:
//   {"cmd":"select","args":["2"],"cwd":"/data"}  ->  {"ok":true,...}   or {"ok":false,"error":"...","choices":["..."]}
// commands() is the one list of actions. bind() names the commands of every control (property "commands"); uncovered() lists the
// controls without one, and the window test fails when there are any.
#include <QJsonObject>
#include <QLockFile>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVector>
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

private:
    void add(const char *name, const char *args, const char *help, const char *example, Run run);
    void addSample();   // new, open, import, save, export, send, the composition
    void addTable();    // the table of measurements, its rows and their menu
    void addReferences();
    void bind();
    void read(QLocalSocket *s);
    QString path(const QString &p) const;
    QJsonObject state() const;
    QJsonObject target(QStringList a, const QString &command, const QStringList &ends, QString *file) const;   // FILE [--replace]
    QJsonObject unsaved(const QString &command) const;   // empty: nothing unsaved
    QJsonObject row(const QString &n, int *r) const;     // a row of the table shown (from 1); empty: found
    QJsonObject evidence() const;
    QTableWidget *shownTable() const;
    MainWindow *w_;
    QVector<Command> commands_;
    QString cwd_;
    int depth_ = 0;
    QPointer<QDialog> search_;   // the open database's search window
    std::unique_ptr<QLockFile> lock_;
    QLocalServer *server_ = nullptr;
};
