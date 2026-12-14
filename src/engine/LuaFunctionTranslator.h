#pragma once

#include <QString>
#include <QStringList>

// Translates published Lua functions (canonical `function(...) ... end`
// source with a single `return <expression>` body) into expressions that
// Maxima and Gnuplot can evaluate.
class LuaFunctionTranslator
{
public:
    static bool isFunctionSource(const QString &source);
    static bool toMaximaLambda(const QString &source, QString *output,
                               QString *errorOut = nullptr);
    static bool toMaximaCall(const QString &source, const QStringList &arguments,
                             QString *output, QString *errorOut = nullptr);

    // Parses a simple `name(arg1, arg2)` placeholder key. Returns false when
    // the text is not a single top-level call.
    static bool parseCall(const QString &text, QString *nameOut,
                          QStringList *argumentsOut, QString *errorOut = nullptr);

private:
    LuaFunctionTranslator() = delete;
};
