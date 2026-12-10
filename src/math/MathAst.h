#pragma once

#include <QString>
#include <QVector>
#include <memory>

namespace MathAst {

inline constexpr int kMaxNestingDepth = 128;

enum class NodeKind {
    Row,
    Text,      // identifier, number, function name, symbol
    Operator,  // +, -, =, <, >, :=, etc. (spaced)
    Fraction,  // numerator / denominator
    Sqrt,      // optional index + radicand
    Script,    // base with optional sub and/or sup
    BigOp,     // integral, sum, prod, lim with optional lower/upper limits
    Delimited, // stretching left/right delimiters around body
    Matrix,    // rows x cols grid with optional brackets
    Space,     // horizontal spacing
};

enum class MatrixAlignment {
    Center,
    Left,
    AlternatingRightLeft,
};

struct Node;
using NodePtr = std::shared_ptr<Node>;

struct Node {
    NodeKind kind = NodeKind::Row;
    QString text;
    bool italic = false;
    bool bold = false;
    double spaceEm = 0.0;

    QString leftDelim;
    QString rightDelim;

    QVector<NodePtr> children;
    NodePtr primary;   // numerator / radicand / base / body
    NodePtr secondary; // denominator / root-index / subscript / lower-limit
    NodePtr tertiary;  // superscript / upper-limit

    QVector<QVector<NodePtr>> matrixRows;
    MatrixAlignment matrixAlignment = MatrixAlignment::Center;

    static NodePtr makeRow(QVector<NodePtr> items = {})
    {
        auto n = std::make_shared<Node>();
        n->kind = NodeKind::Row;
        n->children = std::move(items);
        return n;
    }

    static NodePtr makeText(QString t, bool isItalic = false, bool isBold = false)
    {
        auto n = std::make_shared<Node>();
        n->kind = NodeKind::Text;
        n->text = std::move(t);
        n->italic = isItalic;
        n->bold = isBold;
        return n;
    }

    static NodePtr makeOperator(QString op)
    {
        auto n = std::make_shared<Node>();
        n->kind = NodeKind::Operator;
        n->text = std::move(op);
        return n;
    }

    static NodePtr makeSpace(double em)
    {
        auto n = std::make_shared<Node>();
        n->kind = NodeKind::Space;
        n->spaceEm = em;
        return n;
    }
};

struct ParseResult {
    NodePtr root;
    bool ok = true;
    int unknownCommandCount = 0;
};

} // namespace MathAst
