#pragma once

#include <QStringList>

// QApplication::arguments() supplies already separated arguments, so paths
// containing spaces or non-ASCII characters remain intact.
inline QStringList inputFileArguments(const QStringList &arguments) {
    return arguments.mid(arguments.isEmpty() ? 0 : 1);
}
