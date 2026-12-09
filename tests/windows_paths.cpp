#include "inputpaths.h"
#include <cstdio>

int main(int argc, char **argv) {
    // Emulate a launcher supplying lossy ANSI argv, including an edited program
    // name. Qt can use those narrow arguments even though the OS retains UTF-16.
    QByteArray wrapper("test-launcher.exe");
    QByteArray narrowed("D:/unknown/?.mp4");
    if (argc != 2) return 1;
    argv[0] = wrapper.data();
    argv[1] = narrowed.data();
    StartupArguments startup(argc, argv);
    QCoreApplication app(argc, argv);
    const QString expected = QStringLiteral("D:/原音 𠮷/#1 %20.mp4");
    const QStringList args = startup.afterQt(argc, argv);
    if (args.size() != 2 || args.at(1) != expected) return 2;
    if (mediaInputPath(args.at(1)) != expected) return 3;
    if (mediaInputPath(QStringLiteral("file:///D:/原音%20𠮷/%231%20%2520.mp4")) != expected) return 4;
    if (mediaInputPath('"' + QDir::toNativeSeparators(expected) + '"') != expected) return 5;
    if (mediaInputPath("file://server/share/clip%201.mp4") != "//server/share/clip 1.mp4") return 6;
    std::puts("Windows Unicode arguments and local paths passed.");
}
