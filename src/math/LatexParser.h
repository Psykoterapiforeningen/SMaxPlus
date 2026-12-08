#pragma once

#include "MathAst.h"

#include <QString>

class LatexParser
{
public:
    static MathAst::ParseResult parse(const QString &latex);
    static QString preprocessMaximaLatex(const QString &latex);
};
