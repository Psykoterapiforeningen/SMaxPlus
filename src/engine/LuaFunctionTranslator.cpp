#include "LuaFunctionTranslator.h"

#include <KLocalizedString>

#include <QHash>
#include <QSet>
#include <QVector>

#include <memory>

namespace {

enum class TokenKind {
    Identifier,
    Number,
    String,
    Symbol,
};

struct Token {
    TokenKind kind;
    QString text;
};

bool isIdentifierStart(QChar ch)
{
    return ch == QLatin1Char('_')
        || (ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
        || (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))
        || ch.unicode() >= 0x80;
}

bool isIdentifierPart(QChar ch)
{
    return isIdentifierStart(ch)
        || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'));
}

int longBracketEnd(const QString &text, int pos)
{
    if (pos < 0 || pos >= text.size() || text.at(pos) != QLatin1Char('[')) {
        return -1;
    }
    int i = pos + 1;
    while (i < text.size() && text.at(i) == QLatin1Char('=')) {
        ++i;
    }
    if (i >= text.size() || text.at(i) != QLatin1Char('[')) {
        return -1;
    }
    const int level = i - pos - 1;
    const QString closing = QLatin1Char(']') + QString(level, QLatin1Char('=')) + QLatin1Char(']');
    const qsizetype end = text.indexOf(closing, i + 1);
    return end < 0 ? static_cast<int>(text.size()) : static_cast<int>(end) + closing.size();
}

int shortStringEnd(const QString &text, int pos)
{
    const QChar quote = text.at(pos);
    ++pos;
    while (pos < text.size()) {
        if (text.at(pos) == QLatin1Char('\\')) {
            pos += 2;
            continue;
        }
        if (text.at(pos) == quote) {
            return pos + 1;
        }
        ++pos;
    }
    return pos;
}

bool tokenize(const QString &source, QVector<Token> *tokens, QString *errorOut)
{
    tokens->clear();
    int i = 0;
    const auto fail = [errorOut](const QString &message) {
        if (errorOut) {
            *errorOut = message;
        }
        return false;
    };

    while (i < source.size()) {
        const QChar ch = source.at(i);
        if (ch.isSpace()) {
            ++i;
            continue;
        }
        if (ch == QLatin1Char('-') && i + 1 < source.size()
            && source.at(i + 1) == QLatin1Char('-')) {
            int end = i + 2;
            if (end < source.size() && source.at(end) == QLatin1Char('[')) {
                const int longEnd = longBracketEnd(source, end);
                if (longEnd > end) {
                    i = longEnd;
                    continue;
                }
            }
            while (end < source.size() && source.at(end) != QLatin1Char('\n')) {
                ++end;
            }
            i = end;
            continue;
        }
        if (ch == QLatin1Char('[')) {
            const int longEnd = longBracketEnd(source, i);
            if (longEnd > i) {
                tokens->append({TokenKind::String, source.mid(i, longEnd - i)});
                i = longEnd;
                continue;
            }
        }
        if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
            const int end = shortStringEnd(source, i);
            tokens->append({TokenKind::String, source.mid(i, end - i)});
            i = end;
            continue;
        }
        if ((ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
            || (ch == QLatin1Char('.') && i + 1 < source.size()
                && source.at(i + 1) >= QLatin1Char('0')
                && source.at(i + 1) <= QLatin1Char('9'))) {
            const int start = i;
            while (i < source.size()
                   && ((source.at(i) >= QLatin1Char('0') && source.at(i) <= QLatin1Char('9'))
                       || source.at(i) == QLatin1Char('.'))) {
                ++i;
            }
            if (i < source.size()
                && (source.at(i) == QLatin1Char('e') || source.at(i) == QLatin1Char('E'))) {
                int exponent = i + 1;
                if (exponent < source.size()
                    && (source.at(exponent) == QLatin1Char('+')
                        || source.at(exponent) == QLatin1Char('-'))) {
                    ++exponent;
                }
                if (exponent < source.size()
                    && source.at(exponent) >= QLatin1Char('0')
                    && source.at(exponent) <= QLatin1Char('9')) {
                    i = exponent;
                    while (i < source.size()
                           && source.at(i) >= QLatin1Char('0')
                           && source.at(i) <= QLatin1Char('9')) {
                        ++i;
                    }
                }
            }
            if (i < source.size() && isIdentifierPart(source.at(i))) {
                return fail(i18n("Unsupported Lua number in published function."));
            }
            tokens->append({TokenKind::Number, source.mid(start, i - start)});
            continue;
        }
        if (isIdentifierStart(ch)) {
            const int start = i;
            ++i;
            while (i < source.size() && isIdentifierPart(source.at(i))) {
                ++i;
            }
            tokens->append({TokenKind::Identifier, source.mid(start, i - start)});
            continue;
        }
        if (i + 2 < source.size() && QStringView(source).mid(i, 3) == u"...") {
            tokens->append({TokenKind::Symbol, QStringLiteral("...")});
            i += 3;
            continue;
        }
        if (i + 1 < source.size()) {
            const QString pair = source.mid(i, 2);
            if (pair == QStringLiteral("==") || pair == QStringLiteral("~=")
                || pair == QStringLiteral("<=") || pair == QStringLiteral(">=")
                || pair == QStringLiteral("//") || pair == QStringLiteral("..")
                || pair == QStringLiteral("<<") || pair == QStringLiteral(">>")
                || pair == QStringLiteral("::")) {
                tokens->append({TokenKind::Symbol, pair});
                i += 2;
                continue;
            }
        }
        tokens->append({TokenKind::Symbol, QString(ch)});
        ++i;
    }
    return true;
}

struct ParsedFunction {
    QStringList parameters;
    QVector<Token> body;
};

bool parseFunctionInternal(const QString &source, ParsedFunction *out, QString *errorOut)
{
    const auto fail = [errorOut](const QString &message) {
        if (errorOut) {
            *errorOut = message;
        }
        return false;
    };
    QVector<Token> tokens;
    if (!tokenize(source, &tokens, errorOut)) {
        return false;
    }
    if (tokens.isEmpty() || tokens.at(0).kind != TokenKind::Identifier
        || tokens.at(0).text != QStringLiteral("function")) {
        return fail(i18n("Published value is not a Lua function."));
    }
    int i = 1;
    if (i >= tokens.size() || tokens.at(i).kind != TokenKind::Symbol
        || tokens.at(i).text != QStringLiteral("(")) {
        return fail(i18n("Unsupported Lua function declaration."));
    }
    ++i;

    QStringList parameters;
    if (i < tokens.size() && tokens.at(i).kind == TokenKind::Symbol
        && tokens.at(i).text == QStringLiteral(")")) {
        ++i;
    } else {
        while (true) {
            if (i >= tokens.size() || tokens.at(i).kind != TokenKind::Identifier) {
                return fail(i18n("Only named parameters are supported for published Lua functions."));
            }
            const QString parameter = tokens.at(i).text;
            if (parameters.contains(parameter)) {
                return fail(i18n("Duplicate parameter '%1' in published Lua function.", parameter));
            }
            parameters.append(parameter);
            ++i;
            if (i >= tokens.size()) {
                return fail(i18n("Unclosed parameter list in published Lua function."));
            }
            if (tokens.at(i).kind == TokenKind::Symbol && tokens.at(i).text == QStringLiteral(",")) {
                ++i;
                continue;
            }
            if (tokens.at(i).kind == TokenKind::Symbol && tokens.at(i).text == QStringLiteral(")")) {
                ++i;
                break;
            }
            return fail(i18n("Unsupported parameter list in published Lua function."));
        }
    }

    const int bodyStart = i;
    int depth = 0;
    int bodyEnd = -1;
    for (; i < tokens.size(); ++i) {
        const Token &token = tokens.at(i);
        if (token.kind != TokenKind::Identifier) {
            continue;
        }
        if (token.text == QStringLiteral("function")
            || token.text == QStringLiteral("if")
            || token.text == QStringLiteral("do")
            || token.text == QStringLiteral("repeat")) {
            ++depth;
        } else if (token.text == QStringLiteral("end")
                   || token.text == QStringLiteral("until")) {
            if (depth == 0) {
                bodyEnd = i;
                ++i;
                break;
            }
            --depth;
        }
    }
    if (bodyEnd < 0) {
        return fail(i18n("Unbalanced body in published Lua function."));
    }
    while (i < tokens.size() && tokens.at(i).kind == TokenKind::Symbol
           && tokens.at(i).text == QStringLiteral(";")) {
        ++i;
    }
    if (i != tokens.size()) {
        return fail(i18n("Unexpected tokens after published Lua function."));
    }

    out->parameters = parameters;
    out->body = tokens.mid(bodyStart, bodyEnd - bodyStart);
    return true;
}

struct ExprNode {
    enum class Kind {
        Number,
        Identifier,
        Constant,
        Unary,
        Binary,
        Call,
    };

    Kind kind = Kind::Number;
    QString text;
    QVector<std::shared_ptr<ExprNode>> children;
};

using ExprPtr = std::shared_ptr<ExprNode>;

ExprPtr makeLeaf(ExprNode::Kind kind, const QString &text)
{
    auto node = std::make_shared<ExprNode>();
    node->kind = kind;
    node->text = text;
    return node;
}

ExprPtr makeUnary(const QString &op, ExprPtr child)
{
    if (!child) {
        return {};
    }
    auto node = std::make_shared<ExprNode>();
    node->kind = ExprNode::Kind::Unary;
    node->text = op;
    node->children.append(std::move(child));
    return node;
}

ExprPtr makeBinary(const QString &op, ExprPtr left, ExprPtr right)
{
    if (!left || !right) {
        return {};
    }
    auto node = std::make_shared<ExprNode>();
    node->kind = ExprNode::Kind::Binary;
    node->text = op;
    node->children.append(std::move(left));
    node->children.append(std::move(right));
    return node;
}

ExprPtr makeCall(const QString &name, QVector<ExprPtr> arguments)
{
    auto node = std::make_shared<ExprNode>();
    node->kind = ExprNode::Kind::Call;
    node->text = name;
    node->children = std::move(arguments);
    return node;
}

bool isReservedKeyword(const QString &word)
{
    static const QSet<QString> keywords = {
        QStringLiteral("and"), QStringLiteral("break"), QStringLiteral("do"),
        QStringLiteral("else"), QStringLiteral("elseif"), QStringLiteral("end"),
        QStringLiteral("false"), QStringLiteral("for"), QStringLiteral("function"),
        QStringLiteral("goto"), QStringLiteral("if"), QStringLiteral("in"),
        QStringLiteral("local"), QStringLiteral("nil"), QStringLiteral("not"),
        QStringLiteral("or"), QStringLiteral("repeat"), QStringLiteral("return"),
        QStringLiteral("then"), QStringLiteral("true"), QStringLiteral("until"),
        QStringLiteral("while"),
    };
    return keywords.contains(word);
}

class ExpressionParser
{
public:
    ExpressionParser(const QVector<Token> &tokens, QString *errorOut)
        : m_tokens(tokens)
        , m_errorOut(errorOut)
    {
    }

    ExprPtr parse()
    {
        if (m_tokens.isEmpty()) {
            return fail(i18n("Lua function body must return an expression."));
        }
        if (!(m_tokens.first().kind == TokenKind::Identifier
              && m_tokens.first().text == QStringLiteral("return"))) {
            return fail(i18n(
                "Only Lua functions with a single 'return <expression>' body can be called from Maxima or Gnuplot."));
        }
        m_index = 1;
        if (m_index < m_tokens.size() && m_tokens.at(m_index).kind == TokenKind::Symbol
            && m_tokens.at(m_index).text == QStringLiteral(";")) {
            return fail(i18n("Lua function must return a value."));
        }
        ExprPtr expression = parseOr();
        if (!expression) {
            return {};
        }
        if (m_index < m_tokens.size() && m_tokens.at(m_index).kind == TokenKind::Symbol
            && m_tokens.at(m_index).text == QStringLiteral(";")) {
            ++m_index;
        }
        if (m_index != m_tokens.size()) {
            const Token &token = m_tokens.at(m_index);
            return fail(i18n("Unsupported Lua statement or expression near '%1'.", token.text));
        }
        return expression;
    }

private:
    const Token *peek() const
    {
        return m_index < m_tokens.size() ? &m_tokens.at(m_index) : nullptr;
    }

    bool checkIdentifier(const QString &text) const
    {
        const Token *token = peek();
        return token && token->kind == TokenKind::Identifier && token->text == text;
    }

    bool checkSymbol(const QString &text) const
    {
        const Token *token = peek();
        return token && token->kind == TokenKind::Symbol && token->text == text;
    }

    bool matchIdentifier(const QString &text)
    {
        if (!checkIdentifier(text)) {
            return false;
        }
        ++m_index;
        return true;
    }

    bool matchSymbol(const QString &text)
    {
        if (!checkSymbol(text)) {
            return false;
        }
        ++m_index;
        return true;
    }

    ExprPtr fail(const QString &message)
    {
        if (m_errorOut) {
            *m_errorOut = message;
        }
        return {};
    }

    ExprPtr parseOr()
    {
        ExprPtr left = parseAnd();
        if (!left) {
            return {};
        }
        while (matchIdentifier(QStringLiteral("or"))) {
            ExprPtr right = parseAnd();
            if (!right) {
                return {};
            }
            left = makeBinary(QStringLiteral("or"), std::move(left), std::move(right));
        }
        return left;
    }

    ExprPtr parseAnd()
    {
        ExprPtr left = parseComparison();
        if (!left) {
            return {};
        }
        while (matchIdentifier(QStringLiteral("and"))) {
            ExprPtr right = parseComparison();
            if (!right) {
                return {};
            }
            left = makeBinary(QStringLiteral("and"), std::move(left), std::move(right));
        }
        return left;
    }

    ExprPtr parseComparison()
    {
        ExprPtr left = parseConcat();
        if (!left) {
            return {};
        }
        while (true) {
            const Token *token = peek();
            if (!token || token->kind != TokenKind::Symbol) {
                break;
            }
            QString op;
            if (token->text == QStringLiteral("==")) {
                op = QStringLiteral("=");
            } else if (token->text == QStringLiteral("~=")) {
                op = QStringLiteral("#");
            } else if (token->text == QStringLiteral("<") || token->text == QStringLiteral("<=")
                       || token->text == QStringLiteral(">") || token->text == QStringLiteral(">=")) {
                op = token->text;
            } else {
                break;
            }
            ++m_index;
            ExprPtr right = parseConcat();
            if (!right) {
                return {};
            }
            left = makeBinary(op, std::move(left), std::move(right));
        }
        return left;
    }

    ExprPtr parseConcat()
    {
        ExprPtr left = parseAdditive();
        if (!left) {
            return {};
        }
        if (checkSymbol(QStringLiteral(".."))) {
            return fail(i18n("Lua string concatenation is not supported in published functions."));
        }
        return left;
    }

    ExprPtr parseAdditive()
    {
        ExprPtr left = parseMultiplicative();
        if (!left) {
            return {};
        }
        while (checkSymbol(QStringLiteral("+")) || checkSymbol(QStringLiteral("-"))) {
            const QString op = m_tokens.at(m_index++).text;
            ExprPtr right = parseMultiplicative();
            if (!right) {
                return {};
            }
            left = makeBinary(op, std::move(left), std::move(right));
        }
        return left;
    }

    ExprPtr parseMultiplicative()
    {
        ExprPtr left = parseUnary();
        if (!left) {
            return {};
        }
        while (true) {
            const Token *token = peek();
            if (!token || token->kind != TokenKind::Symbol) {
                break;
            }
            if (token->text == QStringLiteral("*") || token->text == QStringLiteral("/")) {
                const QString op = token->text;
                ++m_index;
                ExprPtr right = parseUnary();
                if (!right) {
                    return {};
                }
                left = makeBinary(op, std::move(left), std::move(right));
                continue;
            }
            if (token->text == QStringLiteral("//")) {
                ++m_index;
                ExprPtr right = parseUnary();
                if (!right) {
                    return {};
                }
                QVector<ExprPtr> args;
                args.append(makeBinary(QStringLiteral("/"), std::move(left), std::move(right)));
                left = makeCall(QStringLiteral("floor"), std::move(args));
                continue;
            }
            if (token->text == QStringLiteral("%")) {
                return fail(i18n("The Lua modulo operator is not supported in published functions."));
            }
            break;
        }
        return left;
    }

    ExprPtr parseUnary()
    {
        if (matchIdentifier(QStringLiteral("not"))) {
            ExprPtr child = parseUnary();
            if (!child) {
                return {};
            }
            return makeUnary(QStringLiteral("not"), std::move(child));
        }
        if (checkSymbol(QStringLiteral("-")) || checkSymbol(QStringLiteral("+"))) {
            const QString op = m_tokens.at(m_index++).text;
            ExprPtr child = parseUnary();
            if (!child) {
                return {};
            }
            return op == QStringLiteral("+") ? child : makeUnary(op, std::move(child));
        }
        return parsePower();
    }

    ExprPtr parsePower()
    {
        ExprPtr left = parsePrimary();
        if (!left) {
            return {};
        }
        if (matchSymbol(QStringLiteral("^"))) {
            ExprPtr right = parseUnary();
            if (!right) {
                return {};
            }
            left = makeBinary(QStringLiteral("^"), std::move(left), std::move(right));
        }
        return left;
    }

    ExprPtr parsePrimary()
    {
        const Token *token = peek();
        if (!token) {
            return fail(i18n("Unexpected end of Lua expression."));
        }
        if (token->kind == TokenKind::Number) {
            const QString number = token->text;
            ++m_index;
            return makeLeaf(ExprNode::Kind::Number, number);
        }
        if (token->kind == TokenKind::String) {
            return fail(i18n("String values are not supported in published Lua functions."));
        }
        if (token->kind == TokenKind::Symbol && token->text == QStringLiteral("(")) {
            ++m_index;
            ExprPtr inner = parseOr();
            if (!inner) {
                return {};
            }
            if (!matchSymbol(QStringLiteral(")"))) {
                return fail(i18n("Unclosed parenthesis in published Lua function."));
            }
            return inner;
        }
        if (token->kind != TokenKind::Identifier) {
            return fail(i18n("Unsupported Lua expression near '%1'.", token->text));
        }

        const QString first = token->text;
        ++m_index;
        QString dotted = first;
        while (matchSymbol(QStringLiteral("."))) {
            const Token *member = peek();
            if (!member || member->kind != TokenKind::Identifier) {
                return fail(i18n("Unsupported field access in published Lua function."));
            }
            dotted += QLatin1Char('.') + member->text;
            ++m_index;
        }

        if (matchSymbol(QStringLiteral("("))) {
            QVector<ExprPtr> arguments;
            if (!matchSymbol(QStringLiteral(")"))) {
                while (true) {
                    ExprPtr argument = parseOr();
                    if (!argument) {
                        return {};
                    }
                    arguments.append(std::move(argument));
                    if (matchSymbol(QStringLiteral(","))) {
                        continue;
                    }
                    if (matchSymbol(QStringLiteral(")"))) {
                        break;
                    }
                    return fail(i18n("Expected ',' or ')' in Lua function call."));
                }
            }
            return translateCall(dotted, std::move(arguments));
        }

        if (dotted.contains(QLatin1Char('.'))) {
            if (dotted == QStringLiteral("math.pi")) {
                return makeLeaf(ExprNode::Kind::Constant, QStringLiteral("%pi"));
            }
            if (dotted == QStringLiteral("math.huge")) {
                return makeLeaf(ExprNode::Kind::Constant, QStringLiteral("inf"));
            }
            return fail(i18n("Unsupported Lua expression '%1' in published function.", dotted));
        }
        if (first == QStringLiteral("true") || first == QStringLiteral("false")) {
            return makeLeaf(ExprNode::Kind::Constant, first);
        }
        if (first == QStringLiteral("nil")) {
            return fail(i18n("Lua nil is not supported in published functions."));
        }
        if (isReservedKeyword(first)) {
            return fail(i18n("Unsupported Lua expression near '%1'.", first));
        }
        return makeLeaf(ExprNode::Kind::Identifier, first);
    }

    ExprPtr translateCall(const QString &dotted, QVector<ExprPtr> arguments)
    {
        bool mathPrefix = false;
        QString name = dotted;
        if (dotted.startsWith(QStringLiteral("math."))) {
            mathPrefix = true;
            name = dotted.mid(5);
        } else if (dotted.contains(QLatin1Char('.'))) {
            return fail(i18n("Unsupported Lua function '%1' in published function.", dotted));
        }

        static const QHash<QString, QString> mathFunctions = {
            {QStringLiteral("sin"), QStringLiteral("sin")},
            {QStringLiteral("cos"), QStringLiteral("cos")},
            {QStringLiteral("tan"), QStringLiteral("tan")},
            {QStringLiteral("asin"), QStringLiteral("asin")},
            {QStringLiteral("acos"), QStringLiteral("acos")},
            {QStringLiteral("atan"), QStringLiteral("atan")},
            {QStringLiteral("atan2"), QStringLiteral("atan2")},
            {QStringLiteral("sinh"), QStringLiteral("sinh")},
            {QStringLiteral("cosh"), QStringLiteral("cosh")},
            {QStringLiteral("tanh"), QStringLiteral("tanh")},
            {QStringLiteral("asinh"), QStringLiteral("asinh")},
            {QStringLiteral("acosh"), QStringLiteral("acosh")},
            {QStringLiteral("atanh"), QStringLiteral("atanh")},
            {QStringLiteral("sqrt"), QStringLiteral("sqrt")},
            {QStringLiteral("abs"), QStringLiteral("abs")},
            {QStringLiteral("exp"), QStringLiteral("exp")},
            {QStringLiteral("log"), QStringLiteral("log")},
            {QStringLiteral("log10"), QStringLiteral("log10")},
            {QStringLiteral("floor"), QStringLiteral("floor")},
            {QStringLiteral("ceil"), QStringLiteral("ceiling")},
            {QStringLiteral("pow"), QStringLiteral("pow")},
        };

        if (name == QStringLiteral("pow") && arguments.size() == 2) {
            ExprPtr base = arguments.at(0);
            ExprPtr exponent = arguments.at(1);
            return makeBinary(QStringLiteral("^"), std::move(base), std::move(exponent));
        }
        if (name == QStringLiteral("atan") && arguments.size() == 2) {
            return makeCall(QStringLiteral("atan2"), std::move(arguments));
        }
        if (mathFunctions.contains(name)) {
            return makeCall(mathFunctions.value(name), std::move(arguments));
        }
        if (mathPrefix) {
            return fail(i18n("Unsupported Lua math function 'math.%1' in published function.", name));
        }
        // Bare names may refer to Maxima/Gnuplot built-ins as well.
        return makeCall(name, std::move(arguments));
    }

    const QVector<Token> &m_tokens;
    QString *m_errorOut = nullptr;
    int m_index = 0;
};

int precedence(const ExprNode &node)
{
    if (node.kind == ExprNode::Kind::Binary) {
        if (node.text == QStringLiteral("or")) return 1;
        if (node.text == QStringLiteral("and")) return 2;
        if (node.text == QStringLiteral("=") || node.text == QStringLiteral("#")
            || node.text == QStringLiteral("<") || node.text == QStringLiteral("<=")
            || node.text == QStringLiteral(">") || node.text == QStringLiteral(">=")) {
            return 3;
        }
        if (node.text == QStringLiteral("+") || node.text == QStringLiteral("-")) return 4;
        if (node.text == QStringLiteral("*") || node.text == QStringLiteral("/")) return 5;
        if (node.text == QStringLiteral("^")) return 7;
    }
    if (node.kind == ExprNode::Kind::Unary) {
        return 6;
    }
    return 8;
}

bool isSimpleArgument(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    bool digitOnly = true;
    for (const QChar ch : trimmed) {
        if (ch == QLatin1Char('.')) {
            continue;
        }
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
            digitOnly = false;
            break;
        }
    }
    if (digitOnly) {
        return true;
    }
    if (!isIdentifierStart(trimmed.at(0))) {
        return false;
    }
    for (qsizetype i = 1; i < trimmed.size(); ++i) {
        if (!isIdentifierPart(trimmed.at(i))) {
            return false;
        }
    }
    return true;
}

QString renderExpression(const ExprPtr &node,
                         const QHash<QString, QString> &substitutions,
                         int parentPrecedence = 0,
                         bool rightChild = false)
{
    if (!node) {
        return {};
    }
    switch (node->kind) {
    case ExprNode::Kind::Number:
    case ExprNode::Kind::Constant:
        return node->text;
    case ExprNode::Kind::Identifier: {
        if (substitutions.contains(node->text)) {
            const QString value = substitutions.value(node->text);
            return isSimpleArgument(value) ? value.trimmed() : QLatin1Char('(') + value + QLatin1Char(')');
        }
        return node->text;
    }
    case ExprNode::Kind::Call: {
        QStringList arguments;
        arguments.reserve(node->children.size());
        for (const ExprPtr &child : node->children) {
            arguments.append(renderExpression(child, substitutions));
        }
        return node->text + QLatin1Char('(') + arguments.join(QStringLiteral(", "))
            + QLatin1Char(')');
    }
    case ExprNode::Kind::Unary: {
        const int prec = precedence(*node);
        const QString child = renderExpression(node->children.first(), substitutions, prec, false);
        const QString result = (node->text == QStringLiteral("not") ? QStringLiteral("not ") : node->text)
            + child;
        return prec < parentPrecedence ? QLatin1Char('(') + result + QLatin1Char(')') : result;
    }
    case ExprNode::Kind::Binary: {
        const int prec = precedence(*node);
        const bool rightAssociative = node->text == QStringLiteral("^");
        const QString left = renderExpression(node->children.at(0), substitutions, prec, false);
        const QString right = renderExpression(node->children.at(1), substitutions, prec, true);
        const QString result = left + QLatin1Char(' ') + node->text + QLatin1Char(' ') + right;
        bool needsParentheses = prec < parentPrecedence;
        if (prec == parentPrecedence) {
            needsParentheses = rightAssociative ? !rightChild : rightChild;
        }
        return needsParentheses ? QLatin1Char('(') + result + QLatin1Char(')') : result;
    }
    }
    return {};
}

ExprPtr parseFunctionBody(const ParsedFunction &function, QString *errorOut)
{
    ExpressionParser parser(function.body, errorOut);
    return parser.parse();
}

bool translateFunction(const QString &source, ParsedFunction *function, ExprPtr *expression,
                       QString *errorOut)
{
    if (!parseFunctionInternal(source, function, errorOut)) {
        return false;
    }
    *expression = parseFunctionBody(*function, errorOut);
    return *expression != nullptr;
}

} // namespace

bool LuaFunctionTranslator::isFunctionSource(const QString &source)
{
    const QString trimmed = source.trimmed();
    if (!trimmed.startsWith(QStringLiteral("function"))) {
        return false;
    }
    ParsedFunction function;
    return parseFunctionInternal(source, &function, nullptr);
}

bool LuaFunctionTranslator::toMaximaLambda(const QString &source, QString *output,
                                           QString *errorOut)
{
    if (errorOut) {
        errorOut->clear();
    }
    ParsedFunction function;
    ExprPtr expression;
    if (!translateFunction(source, &function, &expression, errorOut)) {
        return false;
    }
    const QString body = renderExpression(expression, {});
    if (output) {
        *output = QStringLiteral("lambda([%1], %2)")
                      .arg(function.parameters.join(QStringLiteral(", ")), body);
    }
    return true;
}

bool LuaFunctionTranslator::toMaximaCall(const QString &source, const QStringList &arguments,
                                         QString *output, QString *errorOut)
{
    if (errorOut) {
        errorOut->clear();
    }
    ParsedFunction function;
    ExprPtr expression;
    if (!translateFunction(source, &function, &expression, errorOut)) {
        return false;
    }
    if (arguments.size() != function.parameters.size()) {
        if (errorOut) {
            *errorOut = i18n("Lua function expects %1 argument(s), but %2 were provided.",
                             function.parameters.size(), arguments.size());
        }
        return false;
    }
    QHash<QString, QString> substitutions;
    for (int i = 0; i < function.parameters.size(); ++i) {
        substitutions.insert(function.parameters.at(i), arguments.at(i));
    }
    if (output) {
        *output = renderExpression(expression, substitutions);
    }
    return true;
}

bool LuaFunctionTranslator::parseCall(const QString &text, QString *nameOut,
                                      QStringList *argumentsOut, QString *errorOut)
{
    if (errorOut) {
        errorOut->clear();
    }
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || !isIdentifierStart(trimmed.at(0))) {
        return false;
    }
    int i = 1;
    while (i < trimmed.size() && isIdentifierPart(trimmed.at(i))) {
        ++i;
    }
    const QString name = trimmed.left(i);
    while (i < trimmed.size() && trimmed.at(i).isSpace()) {
        ++i;
    }
    if (i >= trimmed.size() || trimmed.at(i) != QLatin1Char('(')) {
        return false;
    }
    const int open = i;
    int parenDepth = 0;
    int bracketDepth = 0;
    int braceDepth = 0;
    int close = -1;
    for (; i < trimmed.size(); ++i) {
        const QChar ch = trimmed.at(i);
        if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
            i = shortStringEnd(trimmed, static_cast<int>(i)) - 1;
            continue;
        }
        if (ch == QLatin1Char('(')) {
            ++parenDepth;
        } else if (ch == QLatin1Char(')')) {
            --parenDepth;
            if (parenDepth == 0) {
                close = i;
                break;
            }
        } else if (ch == QLatin1Char('[')) {
            ++bracketDepth;
        } else if (ch == QLatin1Char(']')) {
            --bracketDepth;
        } else if (ch == QLatin1Char('{')) {
            ++braceDepth;
        } else if (ch == QLatin1Char('}')) {
            --braceDepth;
        }
        if (parenDepth < 0 || bracketDepth < 0 || braceDepth < 0) {
            return false;
        }
    }
    if (close < 0) {
        return false;
    }
    for (int after = close + 1; after < trimmed.size(); ++after) {
        if (!trimmed.at(after).isSpace()) {
            return false;
        }
    }

    QStringList arguments;
    const QString inner = trimmed.mid(open + 1, close - open - 1).trimmed();
    if (!inner.isEmpty()) {
        int depth = 0;
        int start = 0;
        for (int j = 0; j <= inner.size(); ++j) {
            const bool atEnd = j == inner.size();
            const QChar ch = atEnd ? QChar() : inner.at(j);
            if (!atEnd && (ch == QLatin1Char('"') || ch == QLatin1Char('\''))) {
                j = shortStringEnd(inner, j) - 1;
                continue;
            }
            if (!atEnd && (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'))) {
                ++depth;
                continue;
            }
            if (!atEnd && (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}'))) {
                --depth;
                if (depth < 0) {
                    return false;
                }
                continue;
            }
            if (atEnd || (ch == QLatin1Char(',') && depth == 0)) {
                const QString argument = inner.mid(start, j - start).trimmed();
                if (argument.isEmpty()) {
                    if (errorOut) {
                        *errorOut = i18n("Empty argument in Lua function call.");
                    }
                    return false;
                }
                arguments.append(argument);
                start = j + 1;
            }
        }
        if (depth != 0) {
            return false;
        }
    }
    if (nameOut) {
        *nameOut = name;
    }
    if (argumentsOut) {
        *argumentsOut = arguments;
    }
    return true;
}
