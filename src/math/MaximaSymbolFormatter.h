#pragma once

#include <QString>

class MaximaSymbolFormatter
{
public:
    // Replace Maxima symbolic constants (%pi, %e, %i, %phi, %gamma, inf, minf)
    // and Greek letter names (alpha..omega, Gamma..Omega) with Unicode characters.
    // Preserves identifier boundaries and skips function calls like gamma(x).
    static QString formatInline(const QString &text);

    // Format Maxima 2D pretty-printed text. Single-line output is formatted compactly;
    // multi-line output pads shorter replacements to preserve column alignment for
    // fractions, exponents, and matrices.
    static QString format2DText(const QString &text);

    // Format Maxima symbols in literal Gnuplot labels and titles.
    static QString formatGnuplotScriptStrings(const QString &script);

    // Format labels and titles on a single Gnuplot command line.
    static QString formatGnuplotLineStrings(const QString &line);
};
