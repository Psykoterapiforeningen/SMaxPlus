import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Controls.ScrollView {
    id: root

    signal insertSnippet(string snippet)

    clip: true
    contentWidth: -1
    Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff

    ColumnLayout {
        width: root.availableWidth
        spacing: Kirigami.Units.mediumSpacing

        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.mediumSpacing

            // Greek & Constants
            Kirigami.Heading {
                level: 5
                text: i18n("Constants & Greek")
                Layout.fillWidth: true
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 4
                columnSpacing: Kirigami.Units.smallSpacing
                rowSpacing: Kirigami.Units.smallSpacing

                Repeater {
                    model: [
                        { label: "π", insert: "%pi" },
                        { label: "e", insert: "%e" },
                        { label: "i", insert: "%i" },
                        { label: "∞", insert: "inf" },
                        { label: "α", insert: "alpha" },
                        { label: "β", insert: "beta" },
                        { label: "γ", insert: "gamma" },
                        { label: "δ", insert: "delta" },
                        { label: "θ", insert: "theta" },
                        { label: "λ", insert: "lambda" },
                        { label: "σ", insert: "sigma" },
                        { label: "ω", insert: "omega" }
                    ]
                    delegate: Controls.Button {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.label
                        Controls.ToolTip.visible: hovered
                        Controls.ToolTip.text: i18n("Insert %1", modelData.insert)
                        onClicked: root.insertSnippet(modelData.insert)
                    }
                }
            }

            // Calculus templates
            Kirigami.Heading {
                level: 5
                text: i18n("Calculus")
                Layout.fillWidth: true
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Repeater {
                    model: [
                        { label: "d/dx  diff(f, x)", insert: "diff(sin(x), x)" },
                        { label: "∫  integrate(f, x)", insert: "integrate(x^2, x)" },
                        { label: i18n("∫ₐᵇ  Definite integral"), insert: "integrate(sin(x), x, 0, %pi)" },
                        { label: "lim  limit(f, x, 0)", insert: "limit(sin(x)/x, x, 0)" },
                        { label: "∑  sum(expr, k, 1, n)", insert: "sum(1/k^2, k, 1, inf), simpsum" },
                        { label: i18n("Taylor series"), insert: "taylor(exp(x), x, 0, 5)" }
                    ]
                    delegate: Controls.ItemDelegate {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.label
                        font: Kirigami.Theme.smallFont
                        onClicked: root.insertSnippet(modelData.insert)
                    }
                }
            }

            // Algebra & Linear Algebra
            Kirigami.Heading {
                level: 5
                text: i18n("Algebra & Matrices")
                Layout.fillWidth: true
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Repeater {
                    model: [
                        { label: "solve(eq, x)", insert: "solve(x^2 - 5*x + 6 = 0, x)" },
                        { label: "factor(expr)", insert: "factor(x^3 - 1)" },
                        { label: "expand(expr)", insert: "expand((x + y)^4)" },
                        { label: "ratsimp(expr)", insert: "ratsimp((x^2 - 1)/(x - 1))" },
                        { label: "matrix([a,b],[c,d])", insert: "matrix([1, 2], [3, 4])" },
                        { label: "determinant(M)", insert: "determinant(matrix([1, 2], [3, 4]))" },
                        { label: "invert(M)", insert: "invert(matrix([2, -1], [-1, 2]))" },
                        { label: i18n("plot2d (inline)"), insert: "plot2d(sin(x), [x, -%pi, %pi])" }
                    ]
                    delegate: Controls.ItemDelegate {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.label
                        font: Kirigami.Theme.smallFont
                        onClicked: root.insertSnippet(modelData.insert)
                    }
                }
            }
        }
    }
}
