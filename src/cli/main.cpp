// librematerials-cli: drives the open LibreMaterials window (--remote). The window itself takes a project, --example,
// --import FOLDER [--send FILE.lmsample] and SAMPLE --export FILE.json|.txt (src/gui/main.cpp).
#include "gui/remoteclient.h"

#include <QCoreApplication>
#include <cstdio>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().value(1) == QLatin1String("--remote")) return materialsRemote(app.arguments().mid(2));
    std::printf("librematerials-cli --remote COMMAND [arguments]   drives the open window; --remote help lists the commands\n"
                "LibreMaterials SAMPLE.lmproj|SAMPLE.lmsample|--example --export FILE.json|FILE.txt   the result without a window\n");
    return 1;
}
