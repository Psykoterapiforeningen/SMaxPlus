#include "LatexParser.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace {

using namespace MathAst;

const QHash<QString, QString> &symbolMap()
{
    static const QHash<QString, QString> map = {
        // Lowercase Greek
        {QStringLiteral("alpha"), QStringLiteral("α")},
        {QStringLiteral("beta"), QStringLiteral("β")},
        {QStringLiteral("gamma"), QStringLiteral("γ")},
        {QStringLiteral("delta"), QStringLiteral("δ")},
        {QStringLiteral("epsilon"), QStringLiteral("ϵ")},
        {QStringLiteral("varepsilon"), QStringLiteral("ε")},
        {QStringLiteral("zeta"), QStringLiteral("ζ")},
        {QStringLiteral("eta"), QStringLiteral("η")},
        {QStringLiteral("theta"), QStringLiteral("θ")},
        {QStringLiteral("vartheta"), QStringLiteral("ϑ")},
        {QStringLiteral("iota"), QStringLiteral("ι")},
        {QStringLiteral("kappa"), QStringLiteral("κ")},
        {QStringLiteral("lambda"), QStringLiteral("λ")},
        {QStringLiteral("mu"), QStringLiteral("μ")},
        {QStringLiteral("nu"), QStringLiteral("ν")},
        {QStringLiteral("xi"), QStringLiteral("ξ")},
        {QStringLiteral("pi"), QStringLiteral("π")},
        {QStringLiteral("varpi"), QStringLiteral("ϖ")},
        {QStringLiteral("rho"), QStringLiteral("ρ")},
        {QStringLiteral("sigma"), QStringLiteral("σ")},
        {QStringLiteral("tau"), QStringLiteral("τ")},
        {QStringLiteral("upsilon"), QStringLiteral("υ")},
        {QStringLiteral("phi"), QStringLiteral("φ")},
        {QStringLiteral("varphi"), QStringLiteral("φ")},
        {QStringLiteral("chi"), QStringLiteral("χ")},
        {QStringLiteral("psi"), QStringLiteral("ψ")},
        {QStringLiteral("omega"), QStringLiteral("ω")},
        // Uppercase Greek
        {QStringLiteral("Gamma"), QStringLiteral("Γ")},
        {QStringLiteral("Delta"), QStringLiteral("Δ")},
        {QStringLiteral("Theta"), QStringLiteral("Θ")},
        {QStringLiteral("Lambda"), QStringLiteral("Λ")},
        {QStringLiteral("Xi"), QStringLiteral("Ξ")},
        {QStringLiteral("Pi"), QStringLiteral("Π")},
        {QStringLiteral("Sigma"), QStringLiteral("Σ")},
        {QStringLiteral("Upsilon"), QStringLiteral("Υ")},
        {QStringLiteral("Phi"), QStringLiteral("Φ")},
        {QStringLiteral("Psi"), QStringLiteral("Ψ")},
        {QStringLiteral("Omega"), QStringLiteral("Ω")},
        // Constants & symbols
        {QStringLiteral("infty"), QStringLiteral("∞")},
        {QStringLiteral("partial"), QStringLiteral("∂")},
        {QStringLiteral("nabla"), QStringLiteral("∇")},
        {QStringLiteral("forall"), QStringLiteral("∀")},
        {QStringLiteral("exists"), QStringLiteral("∃")},
        {QStringLiteral("emptyset"), QStringLiteral("∅")},
        {QStringLiteral("ldots"), QStringLiteral("…")},
        {QStringLiteral("cdots"), QStringLiteral("⋯")},
        {QStringLiteral("vdots"), QStringLiteral("⋮")},
        {QStringLiteral("ddots"), QStringLiteral("⋱")},
        {QStringLiteral("dots"), QStringLiteral("…")},
        {QStringLiteral("ell"), QStringLiteral("ℓ")},
        {QStringLiteral("hbar"), QStringLiteral("ℏ")},
        {QStringLiteral("Re"), QStringLiteral("ℜ")},
        {QStringLiteral("Im"), QStringLiteral("ℑ")},
        {QStringLiteral("aleph"), QStringLiteral("ℵ")},
        {QStringLiteral("degree"), QStringLiteral("°")},
        {QStringLiteral("prime"), QStringLiteral("′")},
        {QStringLiteral("therefore"), QStringLiteral("∴")},
        {QStringLiteral("because"), QStringLiteral("∵")},
        {QStringLiteral("angle"), QStringLiteral("∠")},
        {QStringLiteral("triangle"), QStringLiteral("△")},
        {QStringLiteral("perp"), QStringLiteral("⊥")},
        {QStringLiteral("parallel"), QStringLiteral("∥")},
    };
    return map;
}

const QSet<QString> &italicGreekSymbols()
{
    static const QSet<QString> syms = {
        QStringLiteral("alpha"),   QStringLiteral("beta"),       QStringLiteral("gamma"),
        QStringLiteral("delta"),   QStringLiteral("epsilon"),    QStringLiteral("varepsilon"),
        QStringLiteral("zeta"),    QStringLiteral("eta"),        QStringLiteral("theta"),
        QStringLiteral("vartheta"),QStringLiteral("iota"),       QStringLiteral("kappa"),
        QStringLiteral("lambda"),  QStringLiteral("mu"),         QStringLiteral("nu"),
        QStringLiteral("xi"),      QStringLiteral("varpi"),      QStringLiteral("rho"),
        QStringLiteral("sigma"),   QStringLiteral("tau"),        QStringLiteral("upsilon"),
        QStringLiteral("phi"),     QStringLiteral("varphi"),     QStringLiteral("chi"),
        QStringLiteral("psi"),     QStringLiteral("omega"),
    };
    return syms;
}

const QHash<QString, QString> &operatorMap()
{
    static const QHash<QString, QString> map = {
        {QStringLiteral("pm"), QStringLiteral("±")},
        {QStringLiteral("mp"), QStringLiteral("∓")},
        {QStringLiteral("cdot"), QStringLiteral("·")},
        {QStringLiteral("times"), QStringLiteral("×")},
        {QStringLiteral("div"), QStringLiteral("÷")},
        {QStringLiteral("ast"), QStringLiteral("∗")},
        {QStringLiteral("star"), QStringLiteral("⋆")},
        {QStringLiteral("leq"), QStringLiteral("≤")},
        {QStringLiteral("le"), QStringLiteral("≤")},
        {QStringLiteral("geq"), QStringLiteral("≥")},
        {QStringLiteral("ge"), QStringLiteral("≥")},
        {QStringLiteral("neq"), QStringLiteral("≠")},
        {QStringLiteral("ne"), QStringLiteral("≠")},
        {QStringLiteral("approx"), QStringLiteral("≈")},
        {QStringLiteral("equiv"), QStringLiteral("≡")},
        {QStringLiteral("sim"), QStringLiteral("∼")},
        {QStringLiteral("simeq"), QStringLiteral("≃")},
        {QStringLiteral("cong"), QStringLiteral("≅")},
        {QStringLiteral("propto"), QStringLiteral("∝")},
        {QStringLiteral("rightarrow"), QStringLiteral("→")},
        {QStringLiteral("to"), QStringLiteral("→")},
        {QStringLiteral("leftarrow"), QStringLiteral("←")},
        {QStringLiteral("leftrightarrow"), QStringLiteral("↔")},
        {QStringLiteral("Rightarrow"), QStringLiteral("⇒")},
        {QStringLiteral("implies"), QStringLiteral("⇒")},
        {QStringLiteral("Leftarrow"), QStringLiteral("⇐")},
        {QStringLiteral("Leftrightarrow"), QStringLiteral("⇔")},
        {QStringLiteral("iff"), QStringLiteral("⇔")},
        {QStringLiteral("mapsto"), QStringLiteral("↦")},
        {QStringLiteral("in"), QStringLiteral("∈")},
        {QStringLiteral("notin"), QStringLiteral("∉")},
        {QStringLiteral("subset"), QStringLiteral("⊂")},
        {QStringLiteral("subseteq"), QStringLiteral("⊆")},
        {QStringLiteral("supset"), QStringLiteral("⊃")},
        {QStringLiteral("supseteq"), QStringLiteral("⊇")},
        {QStringLiteral("cup"), QStringLiteral("∪")},
        {QStringLiteral("cap"), QStringLiteral("∩")},
        {QStringLiteral("land"), QStringLiteral("∧")},
        {QStringLiteral("wedge"), QStringLiteral("∧")},
        {QStringLiteral("lor"), QStringLiteral("∨")},
        {QStringLiteral("vee"), QStringLiteral("∨")},
        {QStringLiteral("neg"), QStringLiteral("¬")},
        {QStringLiteral("lnot"), QStringLiteral("¬")},
        {QStringLiteral("oplus"), QStringLiteral("⊕")},
        {QStringLiteral("otimes"), QStringLiteral("⊗")},
        {QStringLiteral("circ"), QStringLiteral("∘")},
    };
    return map;
}

const QSet<QString> &knownFunctions()
{
    static const QSet<QString> funcs = {
        QStringLiteral("sin"), QStringLiteral("cos"), QStringLiteral("tan"),
        QStringLiteral("cot"), QStringLiteral("sec"), QStringLiteral("csc"),
        QStringLiteral("arcsin"), QStringLiteral("arccos"), QStringLiteral("arctan"),
        QStringLiteral("sinh"), QStringLiteral("cosh"), QStringLiteral("tanh"),
        QStringLiteral("coth"), QStringLiteral("log"), QStringLiteral("ln"),
        QStringLiteral("exp"), QStringLiteral("det"), QStringLiteral("dim"),
        QStringLiteral("ker"), QStringLiteral("deg"), QStringLiteral("gcd"),
        QStringLiteral("max"), QStringLiteral("min"), QStringLiteral("sup"),
        QStringLiteral("inf"), QStringLiteral("arg"), QStringLiteral("mod"),
        QStringLiteral("sgn"), QStringLiteral("erf"), QStringLiteral("erfc"),
    };
    return funcs;
}

QString toBlackboardBold(const QString &input)
{
    static const QHash<QChar, QString> kMap = {
        {QLatin1Char('C'), QStringLiteral("ℂ")},
        {QLatin1Char('H'), QStringLiteral("ℍ")},
        {QLatin1Char('N'), QStringLiteral("ℕ")},
        {QLatin1Char('P'), QStringLiteral("ℙ")},
        {QLatin1Char('Q'), QStringLiteral("ℚ")},
        {QLatin1Char('R'), QStringLiteral("ℝ")},
        {QLatin1Char('Z'), QStringLiteral("ℤ")},
        {QLatin1Char('A'), QStringLiteral("𝔸")},
        {QLatin1Char('B'), QStringLiteral("𝔹")},
        {QLatin1Char('D'), QStringLiteral("𝔻")},
        {QLatin1Char('E'), QStringLiteral("𝔼")},
        {QLatin1Char('F'), QStringLiteral("𝔽")},
        {QLatin1Char('K'), QStringLiteral("𝕂")},
        {QLatin1Char('1'), QStringLiteral("𝟙")},
    };
    QString out;
    for (const QChar ch : input) {
        out += kMap.value(ch, QString(ch));
    }
    return out;
}

void applyCombiningAccent(const NodePtr &node, QChar combiningMark)
{
    if (!node) {
        return;
    }
    if (node->kind == NodeKind::Text && !node->text.isEmpty()) {
        node->text.insert(1, combiningMark);
        return;
    }
    if (node->kind == NodeKind::Row && !node->children.isEmpty()) {
        applyCombiningAccent(node->children.first(), combiningMark);
    }
}

bool followsOperator(const QVector<NodePtr> &items)
{
    for (auto it = items.crbegin(); it != items.crend(); ++it) {
        const NodePtr &node = *it;
        if (node->kind == NodeKind::Space) {
            continue;
        }
        if (node->kind == NodeKind::Operator) {
            return true;
        }
        if (node->kind == NodeKind::Row && node->children.size() == 2
            && node->children.first()->text == QStringLiteral(",")
            && node->children.last()->kind == NodeKind::Space) {
            return true;
        }
        return node->kind == NodeKind::Text && node->text.size() == 1
            && QStringLiteral("([{+−").contains(node->text);
    }
    return true;
}

class ParserState
{
public:
    explicit ParserState(QString input)
        : m_src(std::move(input))
    {
    }

    int unknownCommands() const { return m_unknownCommands; }

    NodePtr parseRoot()
    {
        return parseSequence({});
    }

private:
    bool atEnd() const { return m_pos >= m_src.size(); }
    QChar peek(int offset = 0) const
    {
        return (m_pos + offset < m_src.size()) ? m_src.at(m_pos + offset) : QChar();
    }
    void skipSpaces()
    {
        while (!atEnd() && m_src.at(m_pos).isSpace()) {
            ++m_pos;
        }
    }

    QString readCommandName()
    {
        // Assumes m_src[m_pos] == '\\'
        ++m_pos;
        if (atEnd()) {
            return {};
        }
        if (!m_src.at(m_pos).isLetter()) {
            return QString(m_src.at(m_pos++));
        }
        const int start = m_pos;
        while (!atEnd() && m_src.at(m_pos).isLetter()) {
            ++m_pos;
        }
        return m_src.mid(start, m_pos - start);
    }

    QString readDelimiterToken()
    {
        skipSpaces();
        if (atEnd()) {
            return {};
        }
        if (peek() == QLatin1Char('\\')) {
            const QString cmd = readCommandName();
            if (cmd == QStringLiteral("{") || cmd == QStringLiteral("lbrace")) return QStringLiteral("{");
            if (cmd == QStringLiteral("}") || cmd == QStringLiteral("rbrace")) return QStringLiteral("}");
            if (cmd == QStringLiteral("|") || cmd == QStringLiteral("Vert")) return QStringLiteral("‖");
            if (cmd == QStringLiteral("vert")) return QStringLiteral("|");
            if (cmd == QStringLiteral("langle")) return QStringLiteral("⟨");
            if (cmd == QStringLiteral("rangle")) return QStringLiteral("⟩");
            if (cmd == QStringLiteral("lfloor")) return QStringLiteral("⌊");
            if (cmd == QStringLiteral("rfloor")) return QStringLiteral("⌋");
            if (cmd == QStringLiteral("lceil")) return QStringLiteral("⌈");
            if (cmd == QStringLiteral("rceil")) return QStringLiteral("⌉");
            return cmd;
        }
        const QChar c = m_src.at(m_pos++);
        if (c == QLatin1Char('.')) {
            return {}; // invisible delimiter
        }
        return QString(c);
    }

    QString readBraceLiteral()
    {
        skipSpaces();
        if (peek() != QLatin1Char('{')) {
            return {};
        }
        ++m_pos;
        QString out;
        int depth = 1;
        while (!atEnd() && depth > 0) {
            const QChar c = m_src.at(m_pos++);
            if (c == QLatin1Char('{')) {
                ++depth;
                out.append(c);
            } else if (c == QLatin1Char('}')) {
                --depth;
                if (depth > 0) out.append(c);
            } else {
                out.append(c);
            }
        }
        return out;
    }

    bool peekCommand(const QString &target) const
    {
        int p = m_pos;
        while (p < m_src.size() && m_src.at(p).isSpace()) {
            ++p;
        }
        if (p >= m_src.size() || m_src.at(p) != QLatin1Char('\\')) {
            return false;
        }
        ++p;
        const int start = p;
        while (p < m_src.size() && m_src.at(p).isLetter()) {
            ++p;
        }
        return m_src.mid(start, p - start) == target;
    }

    NodePtr parseGroupOrAtom(bool forceRoman = false)
    {
        skipSpaces();
        if (atEnd()) {
            return Node::makeRow();
        }
        if (peek() == QLatin1Char('{')) {
            ++m_pos;
            NodePtr inner = parseSequence({QStringLiteral("}")}, forceRoman);
            if (!atEnd() && peek() == QLatin1Char('}')) {
                ++m_pos;
            }
            return inner;
        }
        return parseAtom(forceRoman);
    }

    NodePtr parseSequence(const QSet<QString> &stopTokens, bool forceRoman = false)
    {
        QVector<NodePtr> items;
        bool hasOver = false;
        QVector<NodePtr> overNum;
        bool localRoman = forceRoman;
        bool localItalic = false;
        bool localBold = false;

        while (!atEnd()) {
            skipSpaces();
            if (atEnd()) {
                break;
            }
            const QChar c = peek();
            if (stopTokens.contains(QString(c))) {
                break;
            }
            if (c == QLatin1Char('}') && !stopTokens.contains(QStringLiteral("}"))) {
                break;
            }
            if (c == QLatin1Char('\\')) {
                if (stopTokens.contains(QStringLiteral("\\right")) && peekCommand(QStringLiteral("right"))) {
                    break;
                }
                if (stopTokens.contains(QStringLiteral("\\end")) && peekCommand(QStringLiteral("end"))) {
                    break;
                }
                if (stopTokens.contains(QStringLiteral("\\cr")) && (peekCommand(QStringLiteral("cr")) || peek(1) == QLatin1Char('\\'))) {
                    break;
                }
                if (peekCommand(QStringLiteral("over"))) {
                    readCommandName();
                    hasOver = true;
                    overNum = std::move(items);
                    items.clear();
                    continue;
                }
                if (peekCommand(QStringLiteral("it"))) {
                    readCommandName();
                    localItalic = true;
                    localRoman = false;
                    continue;
                }
                if (peekCommand(QStringLiteral("rm"))) {
                    readCommandName();
                    localRoman = true;
                    localItalic = false;
                    continue;
                }
                if (peekCommand(QStringLiteral("bf"))) {
                    readCommandName();
                    localBold = true;
                    continue;
                }
                if (peekCommand(QStringLiteral("displaystyle"))
                    || peekCommand(QStringLiteral("textstyle"))
                    || peekCommand(QStringLiteral("scriptstyle"))
                    || peekCommand(QStringLiteral("limits"))
                    || peekCommand(QStringLiteral("nolimits"))) {
                    readCommandName();
                    continue;
                }
            }

            NodePtr atom = parseAtomWithScripts(localRoman, localItalic, localBold,
                                               (c == QLatin1Char('+') || c == QLatin1Char('-'))
                                                   && followsOperator(items));
            if (atom) {
                items.append(atom);
            }
        }

        auto wrapItems = [](QVector<NodePtr> list) -> NodePtr {
            if (list.size() == 1) {
                return list.first();
            }
            return Node::makeRow(std::move(list));
        };

        if (hasOver) {
            auto frac = std::make_shared<Node>();
            frac->kind = NodeKind::Fraction;
            frac->primary = wrapItems(std::move(overNum));
            frac->secondary = wrapItems(std::move(items));
            return frac;
        }
        return wrapItems(std::move(items));
    }

    NodePtr parseAtomWithScripts(bool forceRoman, bool forceItalic, bool forceBold, bool unarySign)
    {
        bool namedFunction = false;
        NodePtr base = parseAtom(forceRoman, forceItalic, forceBold, &namedFunction);
        if (!base) {
            return nullptr;
        }

        if (unarySign && base->kind == NodeKind::Operator) {
            base->kind = NodeKind::Text;
        }

        NodePtr sub;
        NodePtr sup;
        while (true) {
            skipSpaces();
            if (atEnd()) break;
            if (peek() == QLatin1Char('_') && !sub) {
                ++m_pos;
                sub = parseGroupOrAtom(false);
            } else if (peek() == QLatin1Char('^') && !sup) {
                ++m_pos;
                sup = parseGroupOrAtom(false);
            } else if (peek() == QLatin1Char('\'')) {
                int primes = 0;
                while (!atEnd() && peek() == QLatin1Char('\'')) {
                    ++primes;
                    ++m_pos;
                }
                if (!sup) {
                    sup = Node::makeText(QString(primes, QChar(0x2032)), false);
                }
            } else {
                break;
            }
        }

        if (sub || sup) {
            if (base->kind == NodeKind::BigOp) {
                base->secondary = sub;
                base->tertiary = sup;
                return base;
            }
            auto script = std::make_shared<Node>();
            script->kind = NodeKind::Script;
            script->primary = base;
            script->secondary = sub;
            script->tertiary = sup;
            base = std::move(script);
        }
        if (namedFunction) {
            return Node::makeRow({std::move(base), Node::makeSpace(0.16)});
        }
        return base;
    }

    NodePtr parseMatrixBody(const QString &envName, const QString &leftD, const QString &rightD)
    {
        auto mat = std::make_shared<Node>();
        mat->kind = NodeKind::Matrix;
        mat->leftDelim = leftD;
        mat->rightDelim = rightD;

        QVector<NodePtr> currentRow;
        const QSet<QString> cellStops = {
            QStringLiteral("&"),
            QStringLiteral("\\cr"),
            QStringLiteral("\\end"),
        };

        while (!atEnd()) {
            skipSpaces();
            if (peekCommand(QStringLiteral("end"))) {
                readCommandName();
                (void)readBraceLiteral();
                break;
            }
            NodePtr cell = parseSequence(cellStops);
            currentRow.append(cell);
            skipSpaces();
            if (atEnd()) {
                break;
            }
            if (peek() == QLatin1Char('&')) {
                ++m_pos;
                continue;
            }
            if (peek() == QLatin1Char('\\') && peek(1) == QLatin1Char('\\')) {
                m_pos += 2;
                mat->matrixRows.append(std::move(currentRow));
                currentRow.clear();
                continue;
            }
            if (peekCommand(QStringLiteral("cr"))) {
                readCommandName();
                mat->matrixRows.append(std::move(currentRow));
                currentRow.clear();
                continue;
            }
            if (peekCommand(QStringLiteral("end"))) {
                readCommandName();
                (void)readBraceLiteral();
                break;
            }
            // Safety progress guard
            break;
        }
        // Only append last row if non-empty (avoid trailing empty row after final \cr)
        bool rowHasContent = false;
        for (const auto &c : currentRow) {
            if (c && (c->kind != NodeKind::Row || !c->children.isEmpty())) {
                rowHasContent = true;
                break;
            }
        }
        if (rowHasContent) {
            mat->matrixRows.append(std::move(currentRow));
        }
        if (envName == QStringLiteral("align") || envName == QStringLiteral("align*")
            || envName == QStringLiteral("aligned") || envName == QStringLiteral("split")) {
            mat->matrixAlignment = MatrixAlignment::AlternatingRightLeft;
        } else if (envName == QStringLiteral("cases")) {
            mat->matrixAlignment = MatrixAlignment::Left;
        }
        return mat;
    }

    NodePtr parseAtom(bool forceRoman = false, bool forceItalic = false, bool forceBold = false,
                      bool *namedFunction = nullptr)
    {
        skipSpaces();
        if (atEnd()) {
            return nullptr;
        }
        const QChar c = peek();

        if (c == QLatin1Char('{')) {
            ++m_pos;
            NodePtr inner = parseSequence({QStringLiteral("}")}, forceRoman);
            if (!atEnd() && peek() == QLatin1Char('}')) {
                ++m_pos;
            }
            return inner;
        }

        if (c == QLatin1Char('\\')) {
            const QString cmd = readCommandName();
            if (cmd == QStringLiteral("frac") || cmd == QStringLiteral("dfrac") || cmd == QStringLiteral("tfrac")) {
                auto frac = std::make_shared<Node>();
                frac->kind = NodeKind::Fraction;
                frac->primary = parseGroupOrAtom();
                frac->secondary = parseGroupOrAtom();
                return frac;
            }
            if (cmd == QStringLiteral("binom") || cmd == QStringLiteral("dbinom") || cmd == QStringLiteral("tbinom")) {
                auto mat = std::make_shared<Node>();
                mat->kind = NodeKind::Matrix;
                mat->leftDelim = QStringLiteral("(");
                mat->rightDelim = QStringLiteral(")");
                mat->matrixRows.append({parseGroupOrAtom()});
                mat->matrixRows.append({parseGroupOrAtom()});
                return mat;
            }
            if (cmd == QStringLiteral("sqrt")) {
                auto sq = std::make_shared<Node>();
                sq->kind = NodeKind::Sqrt;
                skipSpaces();
                if (peek() == QLatin1Char('[')) {
                    ++m_pos;
                    sq->secondary = parseSequence({QStringLiteral("]")});
                    if (peek() == QLatin1Char(']')) ++m_pos;
                }
                sq->primary = parseGroupOrAtom();
                return sq;
            }
            if (cmd == QStringLiteral("left")) {
                auto del = std::make_shared<Node>();
                del->kind = NodeKind::Delimited;
                del->leftDelim = readDelimiterToken();
                del->primary = parseSequence({QStringLiteral("\\right")});
                if (peekCommand(QStringLiteral("right"))) {
                    readCommandName();
                    del->rightDelim = readDelimiterToken();
                }
                return del;
            }
            if (cmd == QStringLiteral("begin")) {
                const QString env = readBraceLiteral().trimmed();
                if (env == QStringLiteral("pmatrix")) {
                    return parseMatrixBody(env, QStringLiteral("("), QStringLiteral(")"));
                }
                if (env == QStringLiteral("bmatrix")) {
                    return parseMatrixBody(env, QStringLiteral("["), QStringLiteral("]"));
                }
                if (env == QStringLiteral("vmatrix")) {
                    return parseMatrixBody(env, QStringLiteral("|"), QStringLiteral("|"));
                }
                if (env == QStringLiteral("Bmatrix")) {
                    return parseMatrixBody(env, QStringLiteral("{"), QStringLiteral("}"));
                }
                if (env == QStringLiteral("Vmatrix")) {
                    return parseMatrixBody(env, QStringLiteral("‖"), QStringLiteral("‖"));
                }
                if (env == QStringLiteral("matrix") || env == QStringLiteral("array") || env == QStringLiteral("cases")
                    || env == QStringLiteral("align") || env == QStringLiteral("align*")
                    || env == QStringLiteral("aligned") || env == QStringLiteral("gather")
                    || env == QStringLiteral("gather*") || env == QStringLiteral("gathered")
                    || env == QStringLiteral("split")) {
                    if (env == QStringLiteral("array")) {
                        (void)readBraceLiteral(); // column spec like {cc}
                    }
                    const QString l = (env == QStringLiteral("cases")) ? QStringLiteral("{") : QString();
                    return parseMatrixBody(env, l, QString());
                }
                if (env == QStringLiteral("equation") || env == QStringLiteral("equation*")) {
                    NodePtr inner = parseSequence({QStringLiteral("\\end")});
                    if (peekCommand(QStringLiteral("end"))) {
                        readCommandName();
                        (void)readBraceLiteral();
                    }
                    return inner;
                }
                ++m_unknownCommands;
                return Node::makeText(env, false);
            }
            if (cmd == QStringLiteral("int") || cmd == QStringLiteral("iint")
                || cmd == QStringLiteral("iiint") || cmd == QStringLiteral("oint")
                || cmd == QStringLiteral("sum") || cmd == QStringLiteral("prod")
                || cmd == QStringLiteral("lim")) {
                auto op = std::make_shared<Node>();
                op->kind = NodeKind::BigOp;
                if (cmd == QStringLiteral("int")) op->text = QStringLiteral("∫");
                else if (cmd == QStringLiteral("iint")) op->text = QStringLiteral("∬");
                else if (cmd == QStringLiteral("iiint")) op->text = QStringLiteral("∭");
                else if (cmd == QStringLiteral("oint")) op->text = QStringLiteral("∮");
                else if (cmd == QStringLiteral("sum")) op->text = QStringLiteral("∑");
                else if (cmd == QStringLiteral("prod")) op->text = QStringLiteral("∏");
                else op->text = QStringLiteral("lim");
                return op;
            }
            if (cmd == QStringLiteral("text") || cmd == QStringLiteral("mbox")) {
                skipSpaces();
                if (peek() == QLatin1Char('{')) {
                    const QString literal = readBraceLiteral();
                    return Node::makeText(literal, false, forceBold);
                }
                return parseGroupOrAtom(true);
            }
            if (cmd == QStringLiteral("mathrm") || cmd == QStringLiteral("operatorname")) {
                return parseGroupOrAtom(true);
            }
            if (cmd == QStringLiteral("mathbb")) {
                skipSpaces();
                const QString literal = (peek() == QLatin1Char('{'))
                    ? readBraceLiteral()
                    : (!atEnd() ? QString(m_src.at(m_pos++)) : QString());
                return Node::makeText(toBlackboardBold(literal), false, false);
            }
            if (cmd == QStringLiteral("vec") || cmd == QStringLiteral("hat") || cmd == QStringLiteral("widehat")
                || cmd == QStringLiteral("bar") || cmd == QStringLiteral("overline")
                || cmd == QStringLiteral("tilde") || cmd == QStringLiteral("widetilde")
                || cmd == QStringLiteral("dot") || cmd == QStringLiteral("ddot")) {
                NodePtr inner = parseGroupOrAtom(false);
                QChar mark(0x0302);
                if (cmd == QStringLiteral("vec")) mark = QChar(0x20D7);
                else if (cmd == QStringLiteral("bar") || cmd == QStringLiteral("overline")) mark = QChar(0x0304);
                else if (cmd == QStringLiteral("tilde") || cmd == QStringLiteral("widetilde")) mark = QChar(0x0303);
                else if (cmd == QStringLiteral("dot")) mark = QChar(0x0307);
                else if (cmd == QStringLiteral("ddot")) mark = QChar(0x0308);
                applyCombiningAccent(inner, mark);
                return inner;
            }
            if (cmd == QStringLiteral("mathbf") || cmd == QStringLiteral("boldsymbol")) {
                NodePtr n = parseGroupOrAtom(true);
                if (n) n->bold = true;
                return n;
            }
            if (cmd == QStringLiteral("mathit")) {
                return parseGroupOrAtom(false);
            }
            if (cmd == QStringLiteral(",")) return Node::makeSpace(0.18);
            if (cmd == QStringLiteral(";")) return Node::makeSpace(0.28);
            if (cmd == QStringLiteral(":")) return Node::makeSpace(0.22);
            if (cmd == QStringLiteral("!")) return Node::makeSpace(-0.12);
            if (cmd == QStringLiteral(" ")) return Node::makeSpace(0.25);
            if (cmd == QStringLiteral("quad")) return Node::makeSpace(0.8);
            if (cmd == QStringLiteral("qquad")) return Node::makeSpace(1.4);
            if (cmd == QStringLiteral("{") || cmd == QStringLiteral("}")
                || cmd == QStringLiteral("_") || cmd == QStringLiteral("%")
                || cmd == QStringLiteral("&") || cmd == QStringLiteral("$")) {
                return Node::makeText(cmd, false, forceBold);
            }

            if (knownFunctions().contains(cmd)) {
                if (namedFunction) {
                    *namedFunction = true;
                }
                return Node::makeText(cmd, false, forceBold);
            }
            if (symbolMap().contains(cmd)) {
                const bool italic = italicGreekSymbols().contains(cmd) && !forceRoman;
                return Node::makeText(symbolMap().value(cmd), italic, forceBold);
            }
            if (operatorMap().contains(cmd)) {
                return Node::makeOperator(operatorMap().value(cmd));
            }

            ++m_unknownCommands;
            return Node::makeText(cmd, false);
        }

        // Numbers (including decimals)
        if (c.isDigit()) {
            const int start = m_pos;
            while (!atEnd() && (peek().isDigit() || (peek() == QLatin1Char('.') && peek(1).isDigit()))) {
                ++m_pos;
            }
            return Node::makeText(m_src.mid(start, m_pos - start), false, forceBold);
        }

        // Multi-letter or single-letter identifiers
        if (c.isLetter()) {
            if (forceItalic || forceRoman) {
                // Inside {\it foo\_bar} or {\rm text} read full contiguous word
                const int start = m_pos;
                while (!atEnd() && (peek().isLetterOrNumber())) {
                    ++m_pos;
                }
                return Node::makeText(m_src.mid(start, m_pos - start), !forceRoman, forceBold);
            }
            ++m_pos;
            return Node::makeText(QString(c), true, forceBold);
        }

        // Compound operators like :=
        if (c == QLatin1Char(':') && peek(1) == QLatin1Char('=')) {
            m_pos += 2;
            return Node::makeOperator(QStringLiteral(":="));
        }

        if (c == QLatin1Char('+') || c == QLatin1Char('-') || c == QLatin1Char('=')
            || c == QLatin1Char('<') || c == QLatin1Char('>')) {
            ++m_pos;
            const QString opStr = (c == QLatin1Char('-')) ? QStringLiteral("−") : QString(c);
            return Node::makeOperator(opStr);
        }

        if (c == QLatin1Char(',')) {
            ++m_pos;
            return Node::makeRow({
                Node::makeText(QStringLiteral(","), false),
                Node::makeSpace(0.24),
            });
        }

        // Other punctuation: (, ), [, ], !, :, /, |, etc.
        ++m_pos;
        return Node::makeText(QString(c), false, forceBold);
    }

    QString m_src;
    int m_pos = 0;
    int m_unknownCommands = 0;
};

} // namespace

QString LatexParser::preprocessMaximaLatex(const QString &latex)
{
    QString s = latex.trimmed();

    // Strip outer $$ ... $$, \[ ... \], \( ... \), or $ ... $ if present
    if (s.startsWith(QStringLiteral("$$")) && s.endsWith(QStringLiteral("$$")) && s.size() >= 4) {
        s = s.mid(2, s.size() - 4).trimmed();
    } else if (s.startsWith(QStringLiteral("\\[")) && s.endsWith(QStringLiteral("\\]")) && s.size() >= 4) {
        s = s.mid(2, s.size() - 4).trimmed();
    } else if (s.startsWith(QStringLiteral("\\(")) && s.endsWith(QStringLiteral("\\)")) && s.size() >= 4) {
        s = s.mid(2, s.size() - 4).trimmed();
    } else if (s.startsWith(QLatin1Char('$')) && s.endsWith(QLatin1Char('$')) && s.size() >= 2
               && s.indexOf(QLatin1Char('$'), 1) == s.size() - 1) {
        s = s.mid(1, s.size() - 2).trimmed();
    }

    // Normalize Maxima's conditional pmatrix wrapper:
    // \ifx\endpmatrix\undefined\pmatrix{\else\begin{pmatrix}\fi ... \ifx\endpmatrix\undefined}\else\end{pmatrix}\fi
    s.replace(
        QStringLiteral("\\ifx\\endpmatrix\\undefined\\pmatrix{\\else\\begin{pmatrix}\\fi"),
        QStringLiteral("\\begin{pmatrix}"));
    s.replace(
        QStringLiteral("\\ifx\\endpmatrix\\undefined}\\else\\end{pmatrix}\\fi"),
        QStringLiteral("\\end{pmatrix}"));

    // Normalize Maxima's \mbox{...} spaces and \it\space quirks
    static const QRegularExpression reDoubleSpace(QStringLiteral(R"(\s+)"));
    s.replace(reDoubleSpace, QStringLiteral(" "));
    return s;
}

MathAst::ParseResult LatexParser::parse(const QString &latex)
{
    MathAst::ParseResult result;
    const QString cleaned = preprocessMaximaLatex(latex);
    if (cleaned.isEmpty()) {
        result.root = MathAst::Node::makeRow();
        result.ok = true;
        return result;
    }

    ParserState state(cleaned);
    result.root = state.parseRoot();
    result.unknownCommandCount = state.unknownCommands();
    result.ok = (result.root != nullptr);
    return result;
}
