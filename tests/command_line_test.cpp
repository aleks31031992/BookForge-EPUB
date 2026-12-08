#include "../src/app/command_line.h"

#include <QtTest>

class CommandLineTest : public QObject {
    Q_OBJECT

private slots:
    void noInputFiles() {
        QCOMPARE(inputFileArguments({QStringLiteral("BookForgeEPUB.exe")}), QStringList{});
    }

    void preservesQuotedUnicodePath() {
        const QString path = QString::fromUtf8("C:/Books/Книга с пробелами.epub");
        QCOMPARE(inputFileArguments({QStringLiteral("BookForgeEPUB.exe"), path}), QStringList{path});
    }

    void acceptsMultipleFiles() {
        const QStringList paths{
            QStringLiteral("C:/Books/one.epub"),
            QString::fromUtf8("D:/Книги/two book.epub")
        };
        QCOMPARE(inputFileArguments(QStringList{QStringLiteral("BookForgeEPUB.exe")} + paths), paths);
    }
};

QTEST_APPLESS_MAIN(CommandLineTest)
#include "command_line_test.moc"
