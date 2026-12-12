# Native 2D Math Renderer (`src/math/`)

This document describes the built-in 2D mathematical typesetting path used by the
**2D Math** (`math2d`) output view and as the fallback for LaTeX cells: the `MathAst` node
model, `LatexParser`, `MathFormulaRenderer`, the `MathFormulaItem` QML type, and
`MaximaSymbolFormatter`.

For term definitions (**native 2D math renderer**, **output view mode**, `math2d`,
**LaTeX fallback**) see the [Glossary](../GLOSSARY.md). For the cell/plot/image structures
that supply the input text see [DATA_MODEL.md](DATA_MODEL.md). For how rendered math is
written into reports see [EXPORT.md](EXPORT.md). For the subsystem overview and build/test
commands see [ARCHITECTURE.md](ARCHITECTURE.md) and [BUILDING.md](BUILDING.md).

Authoritative sources:

- [`src/math/MathAst.h`](../../src/math/MathAst.h) — `MathAst::NodeKind`, `Node`,
  `MatrixAlignment`, `ParseResult`, `kMaxNestingDepth`.
- [`src/math/LatexParser.h`](../../src/math/LatexParser.h) /
  [`LatexParser.cpp`](../../src/math/LatexParser.cpp) — preprocessing and the
  recursive-descent parser.
- [`src/math/MathFormulaRenderer.h`](../../src/math/MathFormulaRenderer.h) /
  [`MathFormulaRenderer.cpp`](../../src/math/MathFormulaRenderer.cpp) — box measurement,
  paint-command layout, painting, and offscreen image rendering.
- [`src/math/MathFormulaItem.h`](../../src/math/MathFormulaItem.h) /
  [`MathFormulaItem.cpp`](../../src/math/MathFormulaItem.cpp) — the `QQuickPaintedItem`
  wrapper.
- [`src/math/MaximaSymbolFormatter.h`](../../src/math/MaximaSymbolFormatter.h) /
  [`MaximaSymbolFormatter.cpp`](../../src/math/MaximaSymbolFormatter.cpp) — Unicode symbol
  replacement in text and Gnuplot labels.
- [`tests/tst_latexparser.cpp`](../../tests/tst_latexparser.cpp) and
  [`tests/tst_maximasymbolformatter.cpp`](../../tests/tst_maximasymbolformatter.cpp) —
  verified parser, layout, painting, item, and formatter behavior.

---

## 1. Purpose & Responsibility

The module turns a LaTeX string into a laid-out, paintable 2D formula without invoking
`pdflatex` or any external process. It has four layers:

```text
LaTeX / Maxima tex1() text
        │
        ▼
LatexParser::preprocessMaximaLatex()   strip comments, unwrap $$…$$, normalize pmatrix, collapse whitespace
        │
        ▼
LatexParser::parse()  ──►  MathAst::ParseResult { root, ok, unknownCommandCount }
        │
        ▼
MathFormulaRenderer  ──►  BoxMetrics (measure)  ──►  Layout (paint commands)  ──►  QPainter / QImage
        │
        ├── MathFormulaItem (QML, interactive, QQuickPaintedItem)
        └── renderToImage() / renderToPngFile() (offscreen, high-DPI PNG for exports/clipboard)
```

Responsibilities:

1. **Parse** Maxima `tex1()` output and hand-written LaTeX fragments into a typed AST,
   normalizing the known Maxima quirks that would otherwise be unparseable.
2. **Measure and paint** that AST with `QPainter` in a single shared geometry model, so the
   space reserved during layout is the space used when drawing.
3. **Expose** the result to QML as `MathFormulaItem` with `implicitWidth`/`implicitHeight`
   so wide formulas can be scrolled horizontally.
4. **Report** when the result is not trustworthy, through `ParseResult::ok`,
   `ParseResult::unknownCommandCount`, and `MathFormulaItem::fallbackRecommended`.
5. **Format Maxima symbols** into Unicode for 2D text output and Gnuplot labels.

What it does **not** do:

- It does not run `maxima`, `pdflatex`, `dvisvgm`, or `gnuplot`. Maxima supplies
  `outputLatex`; LaTeX cells call `LatexEngine` ([LATEX_ENGINE.md](LATEX_ENGINE.md)); plot
  labels go through `GnuplotEngine` ([GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md)).
- It does not decide which output view mode is active. `NotebookDocument`/`CellModel` store
  `outputViewMode`; `MathCellCard.qml` chooses between `MathFormulaItem`, the 2D-text
  `TextArea`, and the plain-text views.
- It does not write report files. `NotebookExporter` calls
  `MathFormulaRenderer::renderToPngFile()` and owns file naming and asset directories
  ([EXPORT.md](EXPORT.md)).

**Build targets.** All four implementation units are part of the `smaxplus_core` static
library ([`CMakeLists.txt`](../../CMakeLists.txt) lines 83–91), which the `smaxplus`
executable and every QtTest target link. The QML type is registered in
[`src/main.cpp`](../../src/main.cpp) via
`qmlRegisterType<MathFormulaItem>("dk.insanitysmp.smaxplus", 1, 0, "MathFormulaItem")`.
There are no command-line options and no settings owned by this module; colors and font
size are supplied by callers (`Kirigami.Theme` in QML, constants in exporters).

---

## 2. Public API

### 2.1 AST model (`MathAst.h`)

Everything lives in `namespace MathAst`. The nesting limit is
`inline constexpr int kMaxNestingDepth = 128;` and is shared by the parser (input depth) and
the renderer (`kMaxRenderDepth = kMaxNestingDepth * 2`).

```cpp
enum class NodeKind {
    Row,        // horizontal sequence
    Text,       // identifier, number, function name, symbol
    Operator,   // +, -, =, <, >, := (spaced)
    Fraction,   // numerator / denominator
    Sqrt,       // optional index + radicand
    Script,     // base with optional sub and/or sup
    BigOp,      // integral, sum, prod, lim with optional limits
    Delimited,  // stretching left/right delimiters around body
    Matrix,     // rows x cols grid with optional brackets
    Space,      // horizontal spacing
};

enum class MatrixAlignment {
    Center,
    Left,
    AlternatingRightLeft,
};

struct ParseResult {
    NodePtr root;
    bool ok = true;
    int unknownCommandCount = 0;
};
```

`NodePtr` is `std::shared_ptr<Node>`.

| Node kind | Fields the renderer/parser use | Meaning |
| --- | --- | --- |
| `Row` | `children` | Horizontal sequence; used for groups, comma pairs, and wrapped lists. |
| `Text` | `text`, `italic`, `bold` | Rendered with `makeFont(px, italic, bold)`. Numbers, identifiers, Greek names, function names, `\text{}` literals. |
| `Operator` | `text`, `bold` | Rendered with 0.24 em padding on each side. `+ - = < >` and `:=`; `-` is stored as `−` (U+2212). |
| `Fraction` | `primary` = numerator, `secondary` = denominator | `\frac`, `\dfrac`, `\tfrac`, infix `\over`. |
| `Sqrt` | `primary` = radicand, `secondary` = optional index | `\sqrt{x}` and `\sqrt[n]{x}`. |
| `Script` | `primary` = base, `secondary` = subscript, `tertiary` = superscript | `_`, `^`, primes, or a row of combined scripts. |
| `BigOp` | `text` = glyph, `secondary` = lower limit, `tertiary` = upper limit, `bold` | `\int`, `\iint`, `\iiint`, `\oint`, `\sum`, `\prod`, `\lim`. A `BigOp` base absorbs following scripts directly instead of creating a `Script` node. |
| `Delimited` | `leftDelim`, `rightDelim`, `primary` = body | `\left … \right`. Empty delimiters mean “invisible” (`.`). |
| `Matrix` | `matrixRows` (`QVector<QVector<NodePtr>>`), `leftDelim`, `rightDelim`, `matrixAlignment` | Matrix/`cases`/`align` environments and binomial coefficients. |
| `Space` | `spaceEm` | `\,`, `\;`, `\:`, `\!`, `\ `, `\quad`, `\qquad`, and the trailing 0.16 em after named functions. |

Factory helpers on `Node` (all `static`, returning `NodePtr`):

```cpp
static NodePtr Node::makeRow(QVector<NodePtr> items = {});
static NodePtr Node::makeText(QString t, bool isItalic = false, bool isBold = false);
static NodePtr Node::makeOperator(QString op);
static NodePtr Node::makeSpace(double em);
```

`MathAst::ParseResult::ok` is `true` by default; `root` is null only when the parser hit the
nesting limit (or when a caller constructs an empty result). The renderer treats a null
`root` as “nothing to draw” but must be prepared for `root != nullptr` with `ok == false`,
which is the normal result of malformed braces.

### 2.2 `LatexParser`

Declared in [`src/math/LatexParser.h`](../../src/math/LatexParser.h); a class with two
static functions and no state.

```cpp
class LatexParser
{
public:
    static MathAst::ParseResult parse(const QString &latex);
    static QString preprocessMaximaLatex(const QString &latex);
};
```

| Function | Parameters | Returns | Behavior |
| --- | --- | --- | --- |
| `parse` | `latex`: Maxima `tex1()` output or a LaTeX fragment | `MathAst::ParseResult` | Preprocesses, then runs a recursive-descent parse. Empty/whitespace-only input yields an empty `Row` with `ok == true`. `root` is null when the nesting limit is exceeded. `ok` is `root != nullptr && !malformed`. `unknownCommandCount` counts every unrecognized macro and unknown `\begin{env}`. |
| `preprocessMaximaLatex` | `latex`: raw text | `QString` | Comment stripping, wrapper removal, Maxima `pmatrix` normalization, whitespace collapsing (see §2.2.1). Also used directly by `NotebookExporter` when it needs preprocessed TeX for reports. |

#### 2.2.1 Preprocessing rules

`preprocessMaximaLatex()` applies, in order:

| Step | Rule | Notes |
| --- | --- | --- |
| 1. Comment stripping | A `%` that is **not** escaped by a backslash removes the rest of the line. `\%` is preserved. | Implemented by `stripComments()`; the result is `.trimmed()`. |
| 2. Display-block unwrapping | If the text starts with `$$`, consecutive `$$…$$` blocks are split, individually trimmed, and rejoined with `" \\quad "`. | `unwrapDisplayBlocks()`; if trailing text follows the last block or a block is unterminated, the original string is returned unchanged. |
| 3. Bracket delimiters | `\[ … \]` and `\( … \)` are stripped when both ends match and the text is at least 4 characters. | Otherwise left untouched. |
| 4. Single-dollar delimiters | `$ … $` is stripped only when the closing `$` is the last character and there is no earlier `$` after index 0. | Prevents a stray `$` in prose from swallowing content. |
| 5. Maxima `pmatrix` normalization | Two exact replacements (below). | This is the `\ifx\endpmatrix` quirk. |
| 6. Whitespace collapsing | `QRegularExpression(R"(\s+)")` replaces every whitespace run with a single space. | This also collapses newlines and runs of spaces inside `\text{}`/`\mbox{}` literals. |

The exact `pmatrix` replacements (copied from the source):

```text
\ifx\endpmatrix\undefined\pmatrix{\else\begin{pmatrix}\fi   ->  \begin{pmatrix}
\ifx\endpmatrix\undefined}\else\end{pmatrix}\fi             ->  \end{pmatrix}
```

Maxima emits these conditional wrappers because older Maxima versions lack the `pmatrix`
environment. After replacement, the parser sees an ordinary
`\begin{pmatrix} … \end{pmatrix}`.

#### 2.2.2 Supported constructs

| Construct | TeX input | AST result | Notes |
| --- | --- | --- | --- |
| Fractions | `\frac{a}{b}`, `\dfrac`, `\tfrac` | `Fraction` | Arguments use “group or single atom”. |
| Infix fractions | `{a \over b}` | `Fraction` | The `\over` splits the current sequence into numerator/denominator. |
| Roots | `\sqrt{x}`, `\sqrt[n]{x}` | `Sqrt` | Index is `secondary`; omitted index is null. |
| Binomials | `\binom{n}{k}`, `\dbinom`, `\tbinom` | `Matrix` 2×1 with `(` `)` | Implemented via `makeBinomial()`. |
| Infix binomials | `{n \choose k}` | `Matrix` 2×1 with `(` `)` | Uppercase row first. |
| Scripts | `x_i`, `x^2`, `x_i^2` | `Script` | A `BigOp` base keeps limits on the operator node. |
| Primes | `y''`, `f^2'` | `Script` with `tertiary` row of `′` | Each run of `'` becomes that many U+2032 characters. |
| Big operators | `\int`, `\iint`, `\iiint`, `\oint`, `\sum`, `\prod`, `\lim` | `BigOp` | Glyphs: `∫ ∬ ∭ ∮ ∑ ∏`, and the literal text `lim`. |
| Delimiters | `\left( … \right)`, `\left. … \right\|` | `Delimited` | `.` produces an empty delimiter. |
| Matrices | `pmatrix`, `bmatrix`, `vmatrix`, `Bmatrix`, `Vmatrix` | `Matrix` | See the environment table below. |
| Alignment environments | `matrix`, `array`, `cases`, `align`, `align*`, `aligned`, `gather`, `gather*`, `gathered`, `split` | `Matrix` | `array` consumes a column spec (`{cc}`) and ignores it. |
| Equation wrappers | `equation`, `equation*` | body only | The environment is unwrapped, not represented as a matrix. |
| Text | `\text{…}`, `\mbox{…}` | `Text` (roman) | `readBraceLiteral(true)` unescapes `\{ \} \_ \% \& \# \$ \\` and escaped space. |
| Blackboard bold | `\mathbb{R}` | `Text` with Unicode | `toBlackboardBold()` maps `C H N P Q R Z A B D E F K 1` to `ℂ ℍ ℕ ℙ ℚ ℝ ℤ 𝔸 𝔹 𝔻 𝔼 𝔽 𝕂 𝟙`. |
| Accents | `\vec`, `\hat`, `\widehat`, `\bar`, `\overline`, `\tilde`, `\widetilde`, `\dot`, `\ddot` | Combining mark inserted into the base `Text` | Marks: U+20D7, U+0302, U+0304, U+0303, U+0307, U+0308. Applied to the first grapheme of a `Text`, the first child of a `Row`, or the `primary` of a `Script`. |
| Font commands | `\mathrm`, `\operatorname`, `\mathbf`, `\boldsymbol`, `\mathit` | Styled `Text`/subtree | `\mathbf`/`\boldsymbol` set `bold`; `\mathrm`/`\operatorname` set roman; `\mathit` sets italic. |
| Font declarations | `\it`, `\rm`, `\bf` | Rest of the enclosing sequence | They mutate the parser style, not a node. |
| Spacing | `\,` 0.18 em, `\;` 0.28, `\:` 0.22, `\!` −0.12, `\ ` 0.25, `\quad` 0.8, `\qquad` 1.4 | `Space` | Measured as `spaceEm * pxSize`; `Space` has no ascent/descent. |
| Style switches | `\displaystyle`, `\textstyle`, `\scriptstyle`, `\limits`, `\nolimits` | ignored | Consumed and discarded. |
| Symbol macros | Greek, `\infty`, `\partial`, … | `Text` | See the symbol table below. |
| Operator macros | `\pm`, `\times`, `\leq`, `\to`, … | `Operator` | See the operator table below. |
| Named functions | `\sin`, `\cos`, `\log`, … | `Text` + trailing `Space(0.16)` | `parseAtomWithScripts()` wraps the function in a `Row` so an exponent attaches to the name. |
| Numbers | digits and `12.5` | `Text` | A `.` is only absorbed when followed by a digit. |
| Identifiers | `x`, `AB` | `Text` | Single letters are italic; contiguous words are only read as a unit inside `\it`/`\rm` style. |
| Compound operator | `:=` | `Operator` | |
| Punctuation | `,`, `(`, `)`, `[`, `]`, `!`, `:`, `/`, `\|`, … | `Text` or comma row | A comma becomes `Row{Text(","), Space(0.24)}`. |
| Unary signs | `-x`, `+y`, `a + -b` | `Text` for the sign | A `+`/`-` directly after another operator, `(`, `[`, `{`, or `,` is reclassified as `Text` so it does not receive operator padding. |

Delimiter tokens accepted by `\left`/`\right` (`delimiterMap()`):

| Input | Rendered delimiter |
| --- | --- |
| `{`, `}` | `{`, `}` |
| `\lbrace`, `\rbrace` | `{`, `}` |
| `\vert` | `\|` (single bar) |
| `\|` (raw `\|` character) | `‖` (double bar) |
| `\Vert` | `‖` |
| `\langle`, `\rangle` | `⟨`, `⟩` |
| `\lfloor`, `\rfloor` | `⌊`, `⌋` |
| `\lceil`, `\rceil` | `⌈`, `⌉` |
| `.` | empty (invisible) |

Note the asymmetry: a literal `|` delimiter is mapped to `‖`, while `\vert` maps to a
single `|`. `\left|…\right|` therefore renders double bars; use `\left\vert…\right\vert`
for a single bar.

Matrix environments:

| Environment | `leftDelim` / `rightDelim` | `matrixAlignment` |
| --- | --- | --- |
| `pmatrix` | `(` / `)` | `Center` |
| `bmatrix` | `[` / `]` | `Center` |
| `vmatrix` | `\|` / `\|` | `Center` |
| `Bmatrix` | `{` / `}` | `Center` |
| `Vmatrix` | `‖` / `‖` | `Center` |
| `matrix`, `array`, `gather`, `gather*`, `gathered` | none | `Center` |
| `cases` | `{` / none | `Left` |
| `align`, `align*`, `aligned`, `split` | none | `AlternatingRightLeft` |

Rows are separated by `\\` or `\cr`; cells by `&`. A trailing separator does not create an
empty final row.

Symbol macros map to Unicode `Text`. Lowercase Greek in `italicGreekSymbols()` is italic
unless a roman style is active; **`\pi` is deliberately absent from that set**, so `π`
renders upright. Uppercase Greek, constants, and relation-like symbols are upright. Notable
mappings:

| Category | Examples |
| --- | --- |
| Lowercase Greek | `\alpha` α, `\beta` β, `\epsilon` ϵ, `\varepsilon` ε, `\phi`/`\varphi` φ, `\omega` ω |
| Uppercase Greek | `\Gamma` Γ, `\Delta` Δ, `\Sigma` Σ, `\Omega` Ω |
| Constants/symbols | `\infty` ∞, `\partial` ∂, `\nabla` ∇, `\forall` ∀, `\exists` ∃, `\ldots` …, `\cdots` ⋯, `\ddots` ⋱, `\ell` ℓ, `\hbar` ℏ, `\Re` ℜ, `\Im` ℑ, `\aleph` ℵ, `\degree` °, `\prime` ′, `\therefore` ∴, `\angle` ∠, `\perp` ⊥, `\parallel` ∥ |

Operator macros (all become `Operator`): `\pm` ±, `\mp` ∓, `\cdot` ·, `\times` ×,
`\div` ÷, `\ast` ∗, `\star` ⋆, `\leq`/`\le` ≤, `\geq`/`\ge` ≥, `\neq`/`\ne` ≠,
`\approx` ≈, `\equiv` ≡, `\sim` ∼, `\simeq` ≃, `\cong` ≅, `\propto` ∝, `\rightarrow`/`\to` →,
`\leftarrow` ←, `\downarrow` ↓, `\uparrow` ↑, `\leftrightarrow` ↔, `\Rightarrow`/`\implies` ⇒,
`\Leftarrow` ⇐, `\Leftrightarrow`/`\iff` ⇔, `\mapsto` ↦, `\in` ∈, `\notin` ∉, `\subset` ⊂,
`\subseteq` ⊆, `\supset` ⊃, `\supseteq` ⊇, `\cup` ∪, `\cap` ∩, `\land`/`\wedge` ∧,
`\lor`/`\vee` ∨, `\neg`/`\lnot` ¬, `\oplus` ⊕, `\otimes` ⊗, `\circ` ∘.

Known functions (`knownFunctions()`, rendered as roman `Text` with a trailing 0.16 em
space): `sin cos tan cot sec csc arcsin arccos arctan sinh cosh tanh coth log ln exp det dim
ker deg gcd max min sup inf arg mod sgn erf erfc`.

Escaped literal characters: `\_`, `\%`, `\&`, `\$` render the character itself as `Text`.

#### 2.2.3 Unsupported constructs and fallback triggers

The parser never throws. Problems are reported through the `ParseResult` and surface in QML
as `MathFormulaItem::fallbackRecommended`.

| Situation | Parser effect | Rendered result | Fallback signal |
| --- | --- | --- | --- |
| Unknown macro, e.g. `\weirdmacro{x}` | `unknownCommandCount++`, node is `Text` with the macro name | The macro name is drawn literally, followed by its argument | `fallbackRecommended == true` |
| Unknown `\begin{env}` | `unknownCommandCount++`, node is `Text(env)` | Environment name is drawn, body is parsed as ordinary text | `fallbackRecommended == true` |
| Unmatched `}` / unbalanced group | `malformed = true` | Parsing stops at the stray brace; whatever was parsed is drawn | `ok == false` → `fallbackRecommended == true` |
| Nesting deeper than `kMaxNestingDepth` (128) | `m_tooDeep = true`, parser jumps to end | `root == nullptr` | `ok == false`; `renderToImage()` returns a **null** `QImage` |
| Empty/whitespace-only input | Empty `Row`, `ok == true` | Nothing to draw; layout falls back to `{0, fontSize, fontSize*0.25}` | `false` |

Important distinction, verified in `testNestingLimits()`: an unknown macro **still renders**
(`renderToImage("{{n}\\choose{k}}")` is non-null; `renderToImage` of a 128-deep `\sqrt`
chain is null). `renderToImage()` checks only `parsed.root`, not `parsed.ok`, so malformed
but non-empty expressions are drawn as far as the parser got.

`MathCellCard.qml` uses `fallbackRecommended` only as a *signal*, never as a hard switch: it
shows an information banner and renders the Maxima 2D-text output alongside the native
result (see §3.2).

### 2.3 `MathFormulaRenderer`

Declared in [`src/math/MathFormulaRenderer.h`](../../src/math/MathFormulaRenderer.h). All
members are static; the class has no instances and no QObject base.

```cpp
struct BoxMetrics {
    qreal width = 0.0;
    qreal ascent = 0.0;
    qreal descent = 0.0;
    qreal height() const { return ascent + descent; }
};

class Layout
{
public:
    QSizeF size() const { return m_size; }
private:
    friend class MathFormulaRenderer;
    QSizeF m_size;
    std::shared_ptr<const LayoutData> m_data;
};
```

| Member | Signature | Returns / effect |
| --- | --- | --- |
| `kPaddingX` | `static constexpr qreal = 10.0` | Horizontal padding added on both sides of the measured box. |
| `kPaddingY` | `static constexpr qreal = 8.0` | Vertical padding added above and below. |
| `makeFont` | `static QFont makeFont(qreal pxSize, bool italic = false, bool bold = false)` | Serif/math font with a pixel size of `max(9, round(pxSize))`. |
| `measure` | `static BoxMetrics measure(const MathAst::NodePtr &node, qreal pxSize)` | Measures one node with a fresh internal cache. Null node → empty metrics. |
| `layoutSize` | `static QSizeF layoutSize(const MathAst::ParseResult &parsed, qreal fontSize, BoxMetrics *rootMetricsOut = nullptr)` | Padded size for the whole formula; optionally reports the unpadded root metrics. |
| `prepareLayout` | `static Layout prepareLayout(const MathAst::ParseResult &parsed, qreal fontSize)` | Two-pass build: measure, then record paint commands. |
| `paint` | `static void paint(QPainter *painter, const Layout &layout, const QColor &textColor)` | Draws a prepared layout. No-op when `painter` is null or the layout has no data. |
| `paint` | `static void paint(QPainter *painter, const MathAst::ParseResult &parsed, const BoxMetrics &rootMetrics, qreal fontSize, const QColor &textColor)` | Convenience overload; builds a layout from the supplied metrics and paints it immediately. |
| `renderToImage` | see §2.3.5 | `QImage` of the formula. |
| `renderToPngFile` | see §2.3.5 | `bool`; `false` when the image is null or `QImage::save()` fails. |

`buildLayout(…)` is private and equivalent to `prepareLayout` with an optional
pre-measured root box.

#### 2.3.1 Fonts and fallback list

`makeFont()` requests, in order:

| Order | Family |
| --- | --- |
| 1 | `STIX Two Math` |
| 2 | `DejaVu Math TeX Gyre` |
| 3 | `Latin Modern Math` |
| 4 | `Cambria Math` |
| 5 | `DejaVu Serif` |
| 6 | `Liberation Serif` |
| 7 | `Noto Serif` |
| 8 | `Serif` (generic) |

with `QFont::Serif` as the style hint. Qt font substitution picks the first installed family.

Because several math fonts draw `π` like a boxy Cyrillic `п`, a separate resolver
(`makePiFont`) is used for the single character `π`. It checks `QFontDatabase::hasFamily()`
in this order and falls back to `makeFont()` if none is installed:

| Order | Family |
| --- | --- |
| 1 | `STIX Two Math` |
| 2 | `Latin Modern Math` |
| 3 | `Cambria Math` |
| 4 | `Noto Serif` |
| 5 | `Liberation Serif` |
| 6 | `Times New Roman` |
| 7 | `Georgia` |

Fonts are cached inside a `LayoutBuilder` by a key built from
`pixels * 8 + italic + 2 * bold + 4 * pi`, so a formula that uses many sizes does not
recreate `QFontMetricsF` objects repeatedly. Font size is quantized to whole pixels
(`max(9, qRound(pxSize))`), so a request below 9 px still measures at 9 px.

#### 2.3.2 Measurement, layout, and drawing

The renderer uses the same box model for measurement and painting, in two passes:

1. **Measure** (`LayoutBuilder::measure`/`measureNode`): produce `BoxMetrics`
   (`width`, `ascent`, `descent`) for a node at a given pixel size. Results are memoized by
   the pair `(node pointer, pxSize)` for the duration of one layout build.
2. **Record** (`LayoutBuilder::recordNode`): at a given `(x, baselineY, pxSize)`, append
   paint commands to `LayoutData`. Each command is one of:

| Command | Payload | Used for |
| --- | --- | --- |
| `TextCommand` | `text`, `QFont`, baseline `QPointF` | Text, operators, big-operator glyphs |
| `CenteredTextCommand` | `text`, `QFont`, `QRectF` | Unknown delimiters, centered in the delimiter slot |
| `PathCommand` | `QPainterPath`, stroke width | Fraction rules, radicals, vector delimiters |

Painting enables `QPainter::Antialiasing` and `QPainter::TextAntialiasing`, then applies the
supplied `textColor` to every command. Because colors are applied at paint time and not
baked into the commands, a `textColor` change does not rebuild the layout. A font-size
change does rebuild it.

Padded layout size:

```text
width  = ceil(metrics.width + 2 * kPaddingX)                       // kPaddingX = 10
height = ceil(max(fontSize * 1.4, metrics.height()) + 2 * kPaddingY) // kPaddingY = 8
```

The extra `fontSize * 1.4` floor keeps a single-line formula from collapsing when the
measured ascent/descent is smaller than a text line. A missing root (`root == nullptr`) uses
the fallback box `{0, fontSize, fontSize * 0.25}`.

Geometry constants used consistently by both passes:

| Element | Rule |
| --- | --- |
| Script size | `max(10, pxSize * 0.72)`; limit size `max(10, pxSize * 0.65)` |
| Fraction children | `max(10, pxSize * 0.88)` |
| Fraction axis | `pxSize * 0.30` below baseline; rule half-thickness `max(1.0, pxSize * 0.04)`; gap `pxSize * 0.16`; horizontal padding `pxSize * 0.18` |
| Fraction rule pen | `max(1.1, pxSize * 0.065)` |
| Operator padding | `pxSize * 0.24` on each side |
| Text italic padding | `pxSize * 0.07` added to the advance |
| Delimiter slot width | `pxSize * 0.36` (`Delimited`), `pxSize * 0.42` (`Matrix`) |
| Delimiter stroke | `max(1.1, pxSize * 0.075)` |
| Radical hook width | `pxSize * 0.58`; top gap `pxSize * 0.18`; pen `max(1.0, pxSize * 0.06)` |
| Matrix cell size | `pxSize * 0.94`; column gap `pxSize * 0.65`; row gap `pxSize * 0.28` |
| Big operator glyph | `pxSize * 1.55` for integrals/sums/prods, `pxSize` for `lim` |

#### 2.3.3 Delimiters and radicals

Delimiters are drawn as vector paths (not glyphs) so they can stretch to the body height.
`recordDelimiter()` handles:

| Delimiter | Drawing |
| --- | --- |
| `(`, `)` | Cubic Bézier curves spanning the full delimiter height |
| `[`, `]` | Vertical stroke with short horizontal ticks at top and bottom |
| `⌊`, `⌋`, `⌈`, `⌉` | Vertical stroke plus one horizontal tick at the floor/ceiling end |
| `⟨`, `⟩` | Two-line chevron path |
| `{`, `}` | Quadratic curves forming the middle cusp |
| `\|` | Single vertical line |
| `‖` | Two parallel vertical lines |
| anything else | `CenteredTextCommand` with the default font, centered in the slot |

Radicals are drawn as a five-point polyline (`moveTo` + four `lineTo` calls) from the small
left hook through the V-shaped bottom to the horizontal overbar. The nth-root index is
painted at the position computed by `radicalLayout()`, which also reserves extra width when
the index is wide.

Fraction bars, radicals, and delimiters all use `RoundCap`/`RoundJoin` strokes and
`Qt::NoBrush`.

Big operators place limits differently by class: integrals put both limits to the **right**
of the glyph (`lowerX == upperX == width + gap`), while sums, products, and `lim` center the
limits above and below the glyph.

Matrix cell alignment comes from `matrixAlignment`:

| Alignment | Offset within the column |
| --- | --- |
| `Center` | `extraWidth * 0.5` |
| `Left` | `0` |
| `AlternatingRightLeft` | `extraWidth` in even columns, `0` in odd columns (equation alignment) |

#### 2.3.4 Caching and invalidation

| Cache | Scope | Invalidated by |
| --- | --- | --- |
| `LayoutBuilder::m_boxes` (`QHash<(node*, pxSize), BoxMetrics>`) | One `measure()` or `prepareLayout()` call | Discarded with the builder |
| `LayoutBuilder::m_fonts` (`QHash<int, FontMetrics>`) | One layout build | Discarded with the builder |
| `MathFormulaRenderer::Layout` | Held by the caller (or by `MathFormulaItem`) | Caller must call `prepareLayout()` again for a new font size or expression |
| `MathFormulaItem::m_parsed` | Item lifetime | `setLatex()` only |
| `MathFormulaItem::m_layout` | Item lifetime | `setLatex()` and `setFontSize()` |

The `Layout` owns its paint commands through `std::shared_ptr<const LayoutData>`, which is
why the parsed AST can be released after `prepareLayout()` and the layout can still be
painted (verified by `testPreparedLayoutCanBeRepainted()`). A `textColor` change does not
touch the layout; the item simply schedules a repaint via `update()`.

#### 2.3.5 `renderToImage` / `renderToPngFile` and high-DPI behavior

```cpp
static QImage MathFormulaRenderer::renderToImage(
    const QString &latex,
    qreal fontSize = 18.0,
    const QColor &textColor = QColor(QStringLiteral("#232629")),
    qreal scaleFactor = 3.0,
    QSizeF *logicalSizeOut = nullptr,
    const QColor &backgroundColor = Qt::transparent);

static bool MathFormulaRenderer::renderToPngFile(
    const QString &latex,
    const QString &filePath,
    qreal fontSize = 18.0,
    const QColor &textColor = QColor(QStringLiteral("#232629")),
    qreal scaleFactor = 3.0,
    QSizeF *logicalSizeOut = nullptr);
```

Behavior:

1. Empty/whitespace-only `latex` → null `QImage`. Parse failure with `root == nullptr`
   (nesting limit) → null `QImage`.
2. `fontSize` is clamped to `10.0 … 42.0`; `scaleFactor` is clamped to `1.0 … 6.0`.
3. The formula is laid out at the **clamped logical font size**; the raster is
   `ceil(logicalSize * scale)` in each dimension, filled transparent, and given
   `devicePixelRatio = scale` while painting.
4. The raster is **tight-cropped to non-transparent ink bounds**, with symmetric padding of
   `max(2, round(6 * scale))` pixels.
5. `logicalSizeOut`, when non-null, receives `cropped pixel size / scale` (CSS pixels at
   96 DPI), so callers can size an `<img>` or `\includegraphics` without knowing the scale.
6. The returned image has `devicePixelRatio == scale`.
7. `renderToPngFile()` calls `renderToImage()` with a transparent background and writes the
   result with `QImage::save(filePath, "PNG")`. The PNG therefore contains the full physical
   pixel grid; the DPR metadata is a Qt-side hint only.

The `backgroundColor` parameter exists only on `renderToImage()`; the clipboard path uses
`Qt::white` for readability, while report exports use a transparent background. Font size
and color in export calls are fixed constants in `NotebookExporter`
(`kMathExportFontSize = 18.0`, `kMathExportScale = 5.0`, color `#232629`).

### 2.4 `MathFormulaItem`

Declared in [`src/math/MathFormulaItem.h`](../../src/math/MathFormulaItem.h); a
`QQuickPaintedItem` registered as `MathFormulaItem` in the
`dk.insanitysmp.smaxplus 1.0` QML module.

```cpp
class MathFormulaItem : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(QString latex READ latex WRITE setLatex NOTIFY latexChanged)
    Q_PROPERTY(QColor textColor READ textColor WRITE setTextColor NOTIFY textColorChanged)
    Q_PROPERTY(QColor accentColor READ accentColor WRITE setAccentColor NOTIFY accentColorChanged)
    Q_PROPERTY(qreal fontSize READ fontSize WRITE setFontSize NOTIFY fontSizeChanged)
    Q_PROPERTY(bool fallbackRecommended READ fallbackRecommended NOTIFY latexChanged)

public:
    explicit MathFormulaItem(QQuickItem *parent = nullptr);
    // getters/setters for the four read/write properties
    bool fallbackRecommended() const;
    void paint(QPainter *painter) override;
};
```

| Property | Type | Default | Read/write | Behavior |
| --- | --- | --- | --- | --- |
| `latex` | `QString` | empty | RW, `NOTIFY latexChanged` | Stores the source, re-parses with `LatexParser::parse()`, rebuilds the layout, and updates `implicitWidth`/`implicitHeight`. |
| `textColor` | `QColor` | `#232629` | RW, `NOTIFY textColorChanged` | Color passed to `MathFormulaRenderer::paint()`. Changing it only requests a repaint; no reparse or relayout. |
| `accentColor` | `QColor` | `#3daee9` | RW, `NOTIFY accentColorChanged` | Stored and exposed to QML, but **not consulted by `paint()`** in the current source. [NEEDS REVIEW: whether accent-colored drawing is planned; the property is currently inert.] |
| `fontSize` | `qreal` | `18.0` | RW, `NOTIFY fontSizeChanged` | Clamped to `10.0 … 42.0` with `qBound`, compared with `qFuzzyCompare`, then relayouts. |
| `fallbackRecommended` | `bool` | derived | Read-only, `NOTIFY latexChanged` | `!m_parsed.ok \|\| m_parsed.unknownCommandCount > 0`. |

Construction:

- `setAntialiasing(true)`.
- `setRenderTarget(QQuickPaintedItem::FramebufferObject)`.
- No fill color is set, so the item paints on a transparent background.

How sizing works:

- `relayout()` calls `MathFormulaRenderer::prepareLayout(m_parsed, m_fontSize)`, then
  `setImplicitWidth(layout.size().width())` and `setImplicitHeight(layout.size().height())`.
- The constructor does **not** call `relayout()`, so a freshly created item with no `latex`
  reports `implicitWidth == 0` and `implicitHeight == 0` until `latex` is assigned.
- QML consumers normally bind `width: implicitWidth` and `height: implicitHeight` inside a
  `Flickable` so wide formulas scroll instead of clipping.
- `setFontSize()` changes `implicitWidth`/`implicitHeight` but deliberately does **not**
  re-parse, and does not emit `latexChanged` (verified by
  `testFormulaItemRelayoutKeepsParserStatus`).

`paint(QPainter *)` is a one-line delegation to
`MathFormulaRenderer::paint(painter, m_layout, m_textColor)`.

High-DPI: the item paints in logical (device-independent) coordinates. The
`FramebufferObject` render target combined with QML's device pixel ratio means Qt renders
the item's back buffer at the screen scale. There is no explicit scale property on the item;
for deterministic pixel dimensions use `renderToImage()`/`renderToPngFile()`.

### 2.5 `MaximaSymbolFormatter`

Declared in [`src/math/MaximaSymbolFormatter.h`](../../src/math/MaximaSymbolFormatter.h).
Four static functions; no state, no QObject.

```cpp
static QString MaximaSymbolFormatter::formatInline(const QString &text);
static QString MaximaSymbolFormatter::format2DText(const QString &text);
static QString MaximaSymbolFormatter::formatGnuplotScriptStrings(const QString &script);
static QString MaximaSymbolFormatter::formatGnuplotLineStrings(const QString &line);
```

| Function | Input | Returns | Use |
| --- | --- | --- | --- |
| `formatInline` | Plain text | Text with symbols replaced compactly | Gnuplot titles/labels; single-line text |
| `format2DText` | Maxima 2D pretty-print | Formatted text that preserves column alignment | `NotebookCell::output2D` |
| `formatGnuplotScriptStrings` | Whole Gnuplot script | Script with label-position strings formatted | `GnuplotEngine` script output |
| `formatGnuplotLineStrings` | One command line | Same, delegated to `formatGnuplotScriptStrings` | Convenience for callers holding one line |

#### 2.5.1 Transformations

The replacement table (`maximaSymbolMap()`):

| Input token | Output |
| --- | --- |
| `%pi` | `π` |
| `%e` | `e` |
| `%i` | `i` |
| `%phi` | `φ` |
| `%gamma` | `γ` |
| `inf` | `∞` |
| `minf` | `-∞` |
| `alpha … omega` (incl. `omicron`) | `α … ω` |
| `Gamma … Omega` | `Γ … Ω` |

Rules applied by `formatTextImpl()`:

1. **Token boundaries.** A token may start with a letter, or with `%` followed by a letter.
   It must be preceded by a character that is not an identifier character
   (`isLetterOrNumber()`, `_`, `%`). `x_pi` and `alpha1` therefore stay untouched.
2. **Token extent.** The token continues while characters are identifier characters, so the
   whole word (`info`, not `in` + `fo`) is looked up.
3. **Function calls are preserved.** A non-`%` token immediately followed by `(` is not
   replaced: `gamma(x)` and `beta(a, b)` stay literal, while a label such as
   `theta (%pi)` still becomes `θ (π)`.
4. **Combining marks travel with the symbol.** After a replacement, any following Unicode
   combining marks (`QChar::isMark()`) are copied after the replacement, so
   `alpha\u0302\u0301` becomes `α̂́` rather than losing the accents.
5. **Column-preserving padding** (only when `preserveColumnWidth == true`, used by
   `format2DText()` for multi-line input): if the replacement is shorter than the token, the
   difference is split into left/right spaces around the replacement and its combining
   marks. This keeps the visual columns of a Maxima 2D fraction or exponent intact.
6. In the multi-line path, **trailing spaces are trimmed** from each line after padding.

`format2DText()` is compact (`formatTextImpl(text, false)`) for single-line input and
column-preserving for multi-line input. Verified alignment (`test2DTextSingleAndMultiLineAlignment`):

```text
"%pi\n---\n 2"      ->  " π\n---\n 2"
```

`formatGnuplotScriptStrings()` scans the script and only rewrites the contents of quoted
strings that are in a **label position**:

| Context | Formatted? |
| --- | --- |
| `set title "…"`, `set xlabel/ylabel/zlabel/x2label/y2label/cblabel "…"` | Yes |
| `set label "…"` | Yes |
| `set key title "…"` | Yes |
| `plot`/`splot`/`replot … title "…"` at bracket depth 0, not after `with` | Yes |
| `set output`, `set table`, `set print`, `print`, `set format`, `sprintf(...)`, file names | No |
| Comments (`#` to end of line) | No |
| Anything inside parentheses/brackets/braces (`depth > 0`) | No |

It preserves escape sequences (`\"`, `''`, octal escapes), line continuations (`\` +
newline), and single-quoted vs double-quoted string styles. Verified by
`testGnuplotScriptPreservesSyntax()`.

---

## 3. Key Data Flows & Dependencies

### 3.1 Pipeline for the `math2d` view

```mermaid
flowchart LR
    MAX["MaximaSession\noutputLatex (tex1)"] --> CELL["CellModel\nNotebookCell.outputLatex"]
    CELL --> CARD["MathCellCard.qml"]
    CARD --> ITEM["MathFormulaItem\nlatex / textColor / fontSize"]
    ITEM --> PARSER["LatexParser::parse"]
    PARSER --> AST["MathAst::ParseResult"]
    AST --> LAYOUT["MathFormulaRenderer::prepareLayout"]
    LAYOUT --> PAINT["paint() into QQuickPaintedItem"]
    CELL --> EXP["NotebookExporter\nrenderToPngFile"]
    CELL --> CLIP["WorkspaceManager::copyCellOutput\nrenderToImage"]
    ITEM -. "fallbackRecommended" .-> CARD
    CARD --> TEXT["output2D TextArea\n(MaximaSymbolFormatter::format2DText)"]
```

1. Maxima returns `latex` from `tex1()`; `MaximaSession` stores it as
   `MaximaEvalResult::latex`, and `NotebookDocument` writes `NotebookCell::outputLatex`
   ([MAXIMA_ENGINE.md](MAXIMA_ENGINE.md), [DATA_MODEL.md](DATA_MODEL.md)).
2. `MathCellCard.qml` binds `outputLatex` to `MathFormulaItem.latex`.
3. The item parses and lays out once per expression/font size; painting is a replay of
   cached commands.
4. If `fallbackRecommended` is true, the card shows an explanation and the 2D-text view
   (`output2D`, already Unicode-formatted by `MaximaSession`).
5. The same `outputLatex` string is rendered offscreen by `NotebookExporter` and the
   clipboard path, so on-screen and exported formulas share parser + layout code.

### 3.2 Interactions with `MathCellCard.qml`

Relevant excerpt ([`src/qml/MathCellCard.qml`](../../src/qml/MathCellCard.qml)):

```qml
MathFormulaItem {
    id: formulaItem
    latex: card.outputLatex
    textColor: Kirigami.Theme.textColor
    accentColor: Kirigami.Theme.highlightColor
    fontSize: Math.max(15, AppSettings.editorFontSize * 1.65)
    width: implicitWidth
    height: implicitHeight
}
```

- The item is hosted inside a `Flickable` whose `contentWidth`/`contentHeight` are the
  item's implicit size; the `Flickable` height is capped at
  `min(gridUnit * 18, implicitHeight + smallSpacing)` and both scrollbars are `AsNeeded`.
- Visibility: `outputSection.hasResult && cell.outputViewMode === "math2d" &&
  cell.outputLatex.length > 0`.
- `fontSize` is derived from `AppSettings.editorFontSize` with a floor of 15.
- The fallback banner appears when
  `outputViewMode === "math2d" && formulaItem.fallbackRecommended && output2D.length > 0`
  with the text “Showing 2D text output alongside rendered math because this expression uses
  unsupported formatting.”
- The 2D-text `TextArea` is shown when the mode is `unicode2d`, **or** when the mode is
  `math2d` and either `fallbackRecommended` or `outputLatex` is empty. It uses the
  fixed-width editor font and shows `output2D` (falling back to `outputLinear`).
- `accentColor` is assigned but has no rendering effect (§2.4).
- Copy/export buttons call out to `Workspace`; they do not use the item directly.

`LatexCellCard.qml` uses the same type for the native fallback preview: it binds
`latex: document.latexFallbackText(cellInput)` (`LatexEngine::stripMathDelimitersForFallback`)
and `fontSize: AppSettings.editorFontSize + 5`, inside a horizontally flickable area shown
only when `latexFallback` is true.

### 3.3 Interactions with `NotebookExporter`

`NotebookExporter` calls `MathFormulaRenderer::renderToPngFile()` for three distinct cases
(all with font size `18.0`, text color `#232629`, scale `5.0`):

| Case | File name | Logical size handling |
| --- | --- | --- |
| Markdown, `options.math2dAsLatex == false` | `<base>_assets/math_<row+1>.png` | `ExportAssetRef.logicalWidth/Height` = returned CSS pixels |
| LaTeX, `options.math2dAsLatex == false` | `<assetDir>/math_<row+1>.png` | CSS pixels multiplied by `0.75` to convert 96 px/in to 72 pt/in |
| PDF fallback `math2d` graphic | `<temp>/math_<row>.png` | Returned CSS pixels; image tag capped at `kPdfMaxImageWidthPx = 560` |
| PDF LaTeX-cell fallback | `<temp>/latex_fallback_<row>.png` | Only when `stripMathDelimitersForFallback()` is `isLikelyBareMath`; CSS pixels |

Rendering failures are silent: the exporter continues without the graphic. The exporter
consumes rows by index, so asset-map keys and the `cells` vector must stay aligned. Full
rules are in [EXPORT.md](EXPORT.md).

The clipboard path (`WorkspaceManager::copyCellOutput`) instead calls `renderToImage` with
font size `18.0`, color `#232629`, scale `3.0`, a white background, and then resets
`devicePixelRatio` to `1.0` before putting the image on the clipboard.

### 3.4 Interactions with `GnuplotEngine`

`GnuplotEngine` never calls the renderer or parser; it only uses
`MaximaSymbolFormatter` ([GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md)):

| Call site | Formatter call | Gate |
| --- | --- | --- |
| `buildScript()` titles and labels | `formatInline()` | `GnuplotTheme::formatSymbols` |
| `buildScript()` `script` mode | `formatGnuplotScriptStrings()` over the raw script | same |
| `restyleMaximaPlotScript()` override labels | `formatInline()` | same |
| `restyleMaximaPlotScript()` final output | `formatGnuplotScriptStrings()` over the whole script | same |

`GnuplotTheme::formatSymbols` is overwritten by `NotebookDocument` from
`AppSettings::formatMaximaSymbols()` (default `true`, KConfig key `FormatMaximaSymbols` under
`Appearance`). When disabled, labels are emitted exactly as written.

`MaximaSession` uses `format2DText()` for `MaximaEvalResult::pretty2D` when
`MaximaSession::formatSymbols()` is true (default `true`); `NotebookDocument` propagates the
setting with `setFormatSymbols()`. The native 2D renderer path does **not** use
`MaximaSymbolFormatter`; it parses the raw LaTeX from `tex1()`.

### 3.5 Dependencies

| Component | Depends on | Notes |
| --- | --- | --- |
| `LatexParser` | `MathAst`, Qt Core (`QString`, `QRegularExpression`, `QTextBoundaryFinder`) | No Qt GUI, no QML. |
| `MathFormulaRenderer` | `MathAst`, `LatexParser`, Qt Gui (`QFont`, `QFontMetricsF`, `QPainter`, `QImage`) | Pure offscreen-capable; no widgets or QML. |
| `MathFormulaItem` | `MathFormulaRenderer`, Qt Quick (`QQuickPaintedItem`) | QML-facing wrapper only. |
| `MaximaSymbolFormatter` | Qt Core | Pure string transformation. |
| `MathCellCard.qml` / `LatexCellCard.qml` | `MathFormulaItem`, `Kirigami.Theme`, `AppSettings` | Supplies colors and sizes. |
| `NotebookExporter` | `MathFormulaRenderer` | Offscreen PNG generation. |
| `WorkspaceManager` | `MathFormulaRenderer` | Clipboard image and fallback text. |
| `MaximaSession` | `MaximaSymbolFormatter` | `output2D` formatting. |
| `GnuplotEngine` | `MaximaSymbolFormatter` | Labels and script strings. |

No file in `src/math/` includes QML or application headers; dependency direction is
`qml → app → engine/math`. All four units compile into `smaxplus_core`, so the tests link
them without the GUI executable.

---

## 4. Verified Usage Example

### 4.1 C++ — parse, lay out, paint, and export a PNG

**Adapted from existing tests** (`tests/tst_latexparser.cpp`: `testFractionOverAndFrac`,
`testPreparedLayoutCanBeRepainted`, and the `renderToPngFile` call pattern). It is an
illustration, not a test that exists in this exact form.

```cpp
#include "math/LatexParser.h"
#include "math/MathFormulaRenderer.h"

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QString>

// 1. Parse. \\frac{\\sqrt{b^2-4ac}}{2a} yields a Fraction whose numerator is a Sqrt.
const MathAst::ParseResult parsed =
    LatexParser::parse(QStringLiteral("\\frac{\\sqrt{b^2-4ac}}{2a}"));

// 2. Reject only the unrecoverable case (nesting limit: root == nullptr).
//    parsed.fallbackRecommended-equivalent checks are:
//        !parsed.ok || parsed.unknownCommandCount > 0
if (!parsed.root) {
    return;
}

// 3. Build a reusable layout at 18 px. The layout owns its paint data.
const MathFormulaRenderer::Layout layout =
    MathFormulaRenderer::prepareLayout(parsed, 18.0);

// 4. Paint into an image sized exactly to layout.size().
QImage canvas(layout.size().toSize(), QImage::Format_ARGB32_Premultiplied);
canvas.fill(Qt::transparent);
{
    QPainter painter(&canvas);
    MathFormulaRenderer::paint(&painter, layout,
                               QColor(QStringLiteral("#232629")));
}

// 5. High-DPI PNG export with a logical-size result (CSS pixels at 96 DPI).
QSizeF logicalSize;
const bool ok = MathFormulaRenderer::renderToPngFile(
    QStringLiteral("\\frac{\\sqrt{b^2-4ac}}{2a}"),
    QStringLiteral("/tmp/formula.png"),
    18.0,                              // fontSize
    QColor(QStringLiteral("#232629")), // textColor
    5.0,                               // scaleFactor (clamped to 1..6)
    &logicalSize);
```

Behavior verified by the tests this is adapted from:

- `testFractionOverAndFrac()` — the parsed root is `NodeKind::Fraction` with a `Sqrt`
  numerator after `LatexParser::parse()`.
- `testPreparedLayoutCanBeRepainted()` — `prepareLayout()` size equals
  `layoutSize()`, a larger font size produces a wider layout, and the layout can be painted
  repeatedly in different colors after the AST is released.
- `testNestingLimits()` — a depth of `kMaxNestingDepth` `\sqrt` calls yields
  `renderToImage(...).isNull() == true`.

### 4.2 QML — interactive formula with horizontal scrolling

**Adapted from `src/qml/MathCellCard.qml`** (the `2D Native Qt Math Renderer` block). It is
the same binding structure used in the application, with a literal expression instead of
`card.outputLatex`.

```qml
import QtQuick
import QtQuick.Controls as Controls
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Flickable {
    width: 420
    height: Math.min(Kirigami.Units.gridUnit * 18,
                     formula.implicitHeight + Kirigami.Units.smallSpacing)
    contentWidth: formula.implicitWidth
    contentHeight: formula.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    MathFormulaItem {
        id: formula
        latex: "\\frac{\\sqrt{b^2-4ac}}{2a}"
        textColor: Kirigami.Theme.textColor
        accentColor: Kirigami.Theme.highlightColor
        fontSize: 18
        width: implicitWidth
        height: implicitHeight
    }

    Controls.ScrollBar.horizontal: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }
    Controls.ScrollBar.vertical: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }
}
```

If `latex` contains a macro the parser does not know, `formula.fallbackRecommended` becomes
`true`; the formula still renders (the macro name is drawn literally), so the card can show
the 2D-text view alongside it.

---

## 5. Testing

The module is covered by two suites registered in
[`tests/CMakeLists.txt`](../../tests/CMakeLists.txt):

| Suite | Verifies |
| --- | --- |
| `tst_latexparser` | `\over`/`\frac`, `\sqrt`, `\binom`/`\choose`, Maxima conditional `\ifx\endpmatrix` matrices, `\int` limits and stretching delimiters, Greek/blackboard/accent handling, primes, bold groups, display blocks and comments, nesting limits, layout repainting, and `MathFormulaItem` relayout status |
| `tst_maximasymbolformatter` | Constants and Greek replacement, identifier boundaries and function calls, multi-line 2D column alignment, combining marks, and Gnuplot label/script formatting |

Run only these (no Maxima or Gnuplot required):

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure -R 'tst_(latexparser|maximasymbolformatter)'
```

The QML item is additionally exercised by the offscreen startup smoke test in
[BUILDING.md](BUILDING.md).

---

## 6. Source Map

| File | Symbols relevant to this document |
| --- | --- |
| [`src/math/MathAst.h`](../../src/math/MathAst.h) | `MathAst::kMaxNestingDepth`, `NodeKind`, `MatrixAlignment`, `Node`, `NodePtr`, `ParseResult`, `makeRow`, `makeText`, `makeOperator`, `makeSpace` |
| [`src/math/LatexParser.h`](../../src/math/LatexParser.h) / [`.cpp`](../../src/math/LatexParser.cpp) | `LatexParser::parse`, `LatexParser::preprocessMaximaLatex`, `stripComments`, `unwrapDisplayBlocks`, `ParserState`, `delimiterMap`, `symbolMap`, `italicGreekSymbols`, `operatorMap`, `knownFunctions`, `toBlackboardBold`, `applyCombiningAccent`, `makeBinomial`, `parseMatrixBody` |
| [`src/math/MathFormulaRenderer.h`](../../src/math/MathFormulaRenderer.h) / [`.cpp`](../../src/math/MathFormulaRenderer.cpp) | `BoxMetrics`, `Layout`, `kPaddingX`, `kPaddingY`, `makeFont`, `makePiFont`, `measure`, `layoutSize`, `prepareLayout`, `paint`, `renderToImage`, `renderToPngFile`, `LayoutBuilder`, `recordDelimiter`, `radicalLayout`, `bigOperatorLayout`, `matrixLayout`, `matrixCellOffset` |
| [`src/math/MathFormulaItem.h`](../../src/math/MathFormulaItem.h) / [`.cpp`](../../src/math/MathFormulaItem.cpp) | `MathFormulaItem` properties `latex`, `textColor`, `accentColor`, `fontSize`, `fallbackRecommended`; `relayout`, `paint` |
| [`src/math/MaximaSymbolFormatter.h`](../../src/math/MaximaSymbolFormatter.h) / [`.cpp`](../../src/math/MaximaSymbolFormatter.cpp) | `formatInline`, `format2DText`, `formatGnuplotScriptStrings`, `formatGnuplotLineStrings`, `maximaSymbolMap`, `formatTextImpl` |
| [`src/qml/MathCellCard.qml`](../../src/qml/MathCellCard.qml) | `formulaItem`, `outputViewMode` buttons, fallback banner, 2D-text `TextArea` |
| [`src/qml/LatexCellCard.qml`](../../src/qml/LatexCellCard.qml) | `fallbackFormula` (`MathFormulaItem` in the LaTeX fallback preview) |
| [`src/main.cpp`](../../src/main.cpp) | `qmlRegisterType<MathFormulaItem>(...)` |
| [`src/app/NotebookExporter.cpp`](../../src/app/NotebookExporter.cpp) | `kMathExportFontSize`, `kMathExportScale`, `renderToPngFile` call sites for Markdown, LaTeX, and PDF |
| [`src/app/WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp) | `copyCellOutput` → `renderToImage(...)` |
| [`src/engine/MaximaSession.cpp`](../../src/engine/MaximaSession.cpp) | `pretty2D = MaximaSymbolFormatter::format2DText(...)` |
| [`src/engine/GnuplotEngine.cpp`](../../src/engine/GnuplotEngine.cpp) | `formatInline` / `formatGnuplotScriptStrings` call sites gated by `formatSymbols` |
| [`tests/tst_latexparser.cpp`](../../tests/tst_latexparser.cpp) | Parser, layout, painting, and item tests |
| [`tests/tst_maximasymbolformatter.cpp`](../../tests/tst_maximasymbolformatter.cpp) | Formatter tests |

Related documents:

- [ARCHITECTURE.md](ARCHITECTURE.md) — subsystem diagram and §4.6 native 2D math renderer.
- [BUILDING.md](BUILDING.md) — dependencies, build, and headless test commands.
- [DATA_MODEL.md](DATA_MODEL.md) — `NotebookCell` fields (`outputLatex`, `output2D`,
  `outputViewMode`) and `CellModel`.
- [EXPORT.md](EXPORT.md) — how rendered math becomes Markdown/LaTeX/PDF graphics.
- [GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md) — Gnuplot label formatting and plot rendering.
- [LATEX_ENGINE.md](LATEX_ENGINE.md) — the `pdflatex` + `dvisvgm` path that this renderer
  backstops.
- [MAXIMA_ENGINE.md](MAXIMA_ENGINE.md) — how `tex1()` output and 2D pretty-print are
  produced.
- [../GLOSSARY.md](../GLOSSARY.md) — canonical vocabulary (`math2d`, 2D text, fallback).
