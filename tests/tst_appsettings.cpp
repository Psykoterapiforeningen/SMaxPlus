#include "app/AppSettings.h"
#include "app/ToolPackageInstaller.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QFile>
#include <QFileInfo>
#include <QPalette>
#include <QUrl>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class TestAppSettings : public QObject
{
    Q_OBJECT

    QTemporaryDir m_tools;

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(m_tools.isValid());
    }

    void init()
    {
        AppSettings settings;
        settings.resetToDefaults();
        settings.resetPanelLayout();
    }

    void testDefaultsAndResetToDefaults()
    {
        AppSettings settings;
        settings.resetToDefaults();
        QCOMPARE(settings.maximaPath(), QString());
        QCOMPARE(settings.gnuplotPath(), QString());
        QCOMPARE(settings.pdflatexPath(), QString());
        QCOMPARE(settings.dvisvgmPath(), QString());
        QVERIFY(settings.usePdflatex());
        QCOMPARE(settings.numericPrecision(), 16);
        QVERIFY(!settings.preferFloatOutput());
        QCOMPARE(settings.editorFontSize(), 11);
        QCOMPARE(settings.uiStyle(), QStringLiteral("breeze"));
        QCOMPARE(settings.colorScheme(), QStringLiteral("system"));
        QCOMPARE(settings.plotWidth(), 760);
        QCOMPARE(settings.plotHeight(), 440);
        QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("breeze"));
        QCOMPARE(settings.defaultExportPlotStyle(), QStringLiteral("gnuplot"));
        QVERIFY(settings.plotConfigAutoUpdate());
        QCOMPARE(settings.defaultOutputView(), QStringLiteral("math2d"));
        QVERIFY(settings.formatMaximaSymbols());
        QVERIFY(settings.inlineCompletionEnabled());
        QVERIFY(settings.parameterHintsEnabled());
        QCOMPARE(settings.completionMinPrefixLength(), 2);
        QCOMPARE(settings.completionInsertMode(), QStringLiteral("parens"));
        QVERIFY(!settings.mcpEnabled());
        QVERIFY(!settings.mcpAllowSettingsChanges());

        QSignalSpy precisionSpy(&settings, &AppSettings::numericPrecisionChanged);
        QSignalSpy floatSpy(&settings, &AppSettings::preferFloatOutputChanged);
        QSignalSpy fontSpy(&settings, &AppSettings::editorFontSizeChanged);
        QSignalSpy styleSpy(&settings, &AppSettings::uiStyleChanged);
        QSignalSpy schemeSpy(&settings, &AppSettings::colorSchemeChanged);
        QSignalSpy plotWidthSpy(&settings, &AppSettings::plotWidthChanged);
        QSignalSpy plotHeightSpy(&settings, &AppSettings::plotHeightChanged);
        QSignalSpy plotStyleSpy(&settings, &AppSettings::defaultPlotStyleChanged);
        QSignalSpy exportStyleSpy(&settings, &AppSettings::defaultExportPlotStyleChanged);
        QSignalSpy outputViewSpy(&settings, &AppSettings::defaultOutputViewChanged);
        QSignalSpy assistanceSpy(&settings, &AppSettings::editorAssistanceChanged);
        QSignalSpy mcpSpy(&settings, &AppSettings::mcpSettingsChanged);
        QSignalSpy pdflatexSpy(&settings, &AppSettings::usePdflatexChanged);

        settings.setNumericPrecision(20);
        settings.setPreferFloatOutput(true);
        settings.setEditorFontSize(18);
        settings.setUiStyle(QStringLiteral("fusion"));
        settings.setColorScheme(QStringLiteral("dark"));
        settings.setPlotWidth(900);
        settings.setPlotHeight(600);
        settings.setDefaultPlotStyle(QStringLiteral("gnuplot"));
        settings.setDefaultExportPlotStyle(QStringLiteral("breeze_dark"));
        settings.setDefaultOutputView(QStringLiteral("linear"));
        settings.setFormatMaximaSymbols(false);
        settings.setInlineCompletionEnabled(false);
        settings.setParameterHintsEnabled(false);
        settings.setCompletionMinPrefixLength(3);
        settings.setCompletionInsertMode(QStringLiteral("params"));
        settings.setMcpEnabled(true);
        settings.setMcpAllowSettingsChanges(true);
        settings.setUsePdflatex(false);

        QVERIFY(precisionSpy.size() > 0);
        QVERIFY(floatSpy.size() > 0);
        QVERIFY(fontSpy.size() > 0);
        QVERIFY(styleSpy.size() > 0);
        QVERIFY(schemeSpy.size() > 0);
        QVERIFY(plotWidthSpy.size() > 0);
        QVERIFY(plotHeightSpy.size() > 0);
        QVERIFY(plotStyleSpy.size() > 0);
        QVERIFY(exportStyleSpy.size() > 0);
        QVERIFY(outputViewSpy.size() > 0);
        QVERIFY(assistanceSpy.size() > 0);
        QVERIFY(mcpSpy.size() > 0);
        QVERIFY(pdflatexSpy.size() > 0);

        settings.resetToDefaults();
        QCOMPARE(settings.numericPrecision(), 16);
        QVERIFY(!settings.preferFloatOutput());
        QCOMPARE(settings.editorFontSize(), 11);
        QCOMPARE(settings.uiStyle(), QStringLiteral("breeze"));
        QCOMPARE(settings.colorScheme(), QStringLiteral("system"));
        QCOMPARE(settings.plotWidth(), 760);
        QCOMPARE(settings.plotHeight(), 440);
        QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("breeze"));
        QCOMPARE(settings.defaultExportPlotStyle(), QStringLiteral("gnuplot"));
        QCOMPARE(settings.defaultOutputView(), QStringLiteral("math2d"));
        QVERIFY(settings.formatMaximaSymbols());
        QVERIFY(settings.inlineCompletionEnabled());
        QVERIFY(settings.parameterHintsEnabled());
        QCOMPARE(settings.completionMinPrefixLength(), 2);
        QCOMPARE(settings.completionInsertMode(), QStringLiteral("parens"));
        QVERIFY(!settings.mcpEnabled());
        QVERIFY(!settings.mcpAllowSettingsChanges());
        QVERIFY(settings.usePdflatex());
        QVERIFY(settings.leftPanelViews().contains(QStringLiteral("pages")));
        QVERIFY(settings.isViewShown(QStringLiteral("pages")));
        QCOMPARE(settings.panelForView(QStringLiteral("pages")), QStringLiteral("left"));
    }

    void testCellFilesDefaultsAndReset()
    {
        AppSettings settings;
        settings.resetToDefaults();
        QCOMPARE(settings.luaCellFilesDirectory(), QString());
        QCOMPARE(settings.luaCellExternalEditorCommand(), QString());
        // An unset directory resolves to the platform default.
        QCOMPARE(settings.resolvedLuaCellFilesDirectory(),
                 QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
                     .filePath(QStringLiteral("lua-cells")));

        // File dialog URLs round-trip spaces and percent signs on every platform.
        const QString folder = m_tools.filePath(QStringLiteral("My Lua Cells/100% complete"));
        const QString url = settings.localFileUrl(folder);
        QVERIFY2(url.startsWith(QStringLiteral("file://")), qPrintable(url));
        QVERIFY2(!url.contains(QLatin1Char(' ')), qPrintable(url));
        QCOMPARE(settings.localFilePath(QUrl(url)), QDir::cleanPath(folder));
        QVERIFY(settings.localFilePath(QUrl(QStringLiteral("https://example.invalid/x"))).isEmpty());

        QSignalSpy spy(&settings, &AppSettings::cellFilesChanged);
        settings.setLuaCellFilesDirectory(QStringLiteral("  /tmp/cells  "));
        QCOMPARE(settings.luaCellFilesDirectory(), QStringLiteral("/tmp/cells"));
        QCOMPARE(settings.resolvedLuaCellFilesDirectory(), QStringLiteral("/tmp/cells"));
        QCOMPARE(spy.size(), 1);

        // Identical values do not re-notify, so bindings stay quiet.
        settings.setLuaCellFilesDirectory(QStringLiteral("/tmp/cells"));
        QCOMPARE(spy.size(), 1);

        settings.setLuaCellExternalEditorCommand(QStringLiteral("  code %f  "));
        QCOMPARE(settings.luaCellExternalEditorCommand(), QStringLiteral("code %f"));
        QCOMPARE(spy.size(), 2);

        // The pair round-trips through KConfig.
        {
            AppSettings reloaded;
            QCOMPARE(reloaded.luaCellFilesDirectory(), QStringLiteral("/tmp/cells"));
            QCOMPARE(reloaded.luaCellExternalEditorCommand(), QStringLiteral("code %f"));
        }

        settings.resetToDefaults();
        QCOMPARE(settings.luaCellFilesDirectory(), QString());
        QCOMPARE(settings.luaCellExternalEditorCommand(), QString());
        QVERIFY(spy.size() > 2);

        // The CellFiles group is written, not just held in memory.
        const KConfigGroup group = KSharedConfig::openConfig()->group(QStringLiteral("CellFiles"));
        QCOMPARE(group.readEntry(QStringLiteral("LuaCellFilesDirectory"), QStringLiteral("x")),
                 QString());
    }

    void testLuaToolPathsAndToggles()
    {
        AppSettings settings;
        settings.resetToDefaults();
        QCOMPARE(settings.luacheckPath(), QString());
        QCOMPARE(settings.luaLanguageServerPath(), QString());
        QVERIFY(settings.luaLintEnabled());
        QVERIFY(!settings.luaLanguageServerEnabled());
        QVERIFY(settings.luaHideFormattingWarnings());
        // A configured path that does not exist must never resolve, whatever the
        // machine happens to have on PATH (CI has no luacheck, a developer box may).
        settings.setLuacheckPath(QStringLiteral("/nonexistent/luacheck"));
        QVERIFY(!settings.luacheckAvailable());
        settings.setLuacheckPath(QString());

        QSignalSpy pathSpy(&settings, &AppSettings::luaToolPathsChanged);
        QSignalSpy toggleSpy(&settings, &AppSettings::luaToolSettingsChanged);
        settings.setLuacheckPath(QStringLiteral("/opt/bin/luacheck"));
        settings.setLuaLanguageServerPath(QStringLiteral("/opt/bin/lua-language-server"));
        QCOMPARE(pathSpy.size(), 2);
        QCOMPARE(settings.luacheckPath(), QStringLiteral("/opt/bin/luacheck"));

        settings.setLuaLintEnabled(false);
        settings.setLuaLanguageServerEnabled(true);
        QCOMPARE(toggleSpy.size(), 2);
        QVERIFY(!settings.luaLintEnabled());
        QVERIFY(settings.luaLanguageServerEnabled());

        // Formatting warnings are hidden by default and remain an explicit toggle.
        settings.setLuaHideFormattingWarnings(false);
        QCOMPARE(toggleSpy.size(), 3);
        QVERIFY(!settings.luaHideFormattingWarnings());

        // Duplicate assignments stay silent.
        settings.setLuaLintEnabled(false);
        QCOMPARE(toggleSpy.size(), 3);

        {
            AppSettings reloaded;
            QCOMPARE(reloaded.luacheckPath(), QStringLiteral("/opt/bin/luacheck"));
            QCOMPARE(reloaded.luaLanguageServerPath(), QStringLiteral("/opt/bin/lua-language-server"));
            QVERIFY(!reloaded.luaLintEnabled());
            QVERIFY(reloaded.luaLanguageServerEnabled());
            QVERIFY(!reloaded.luaHideFormattingWarnings());
        }

        settings.resetToDefaults();
        QCOMPARE(settings.luacheckPath(), QString());
        QVERIFY(settings.luaLintEnabled());
        QVERIFY(!settings.luaLanguageServerEnabled());
        QVERIFY(settings.luaHideFormattingWarnings());
    }

    void testManagedToolResolution()
    {
        AppSettings settings;
        settings.resetToDefaults();
        // The managed folder lives in the test-mode data directory, so a real
        // install on this machine can never satisfy these assertions.
        const QString root = ToolPackageInstaller::managedRoot();
        QVERIFY(!root.isEmpty());
        QString executableName = QStringLiteral("luacheck");
#ifdef Q_OS_WIN
        executableName += QStringLiteral(".exe");
#endif
        const QString managed = QDir(QDir(root).filePath(QStringLiteral("luacheck")))
                                    .filePath(QStringLiteral("bin/") + executableName);
        QDir(QDir(root).filePath(QStringLiteral("luacheck"))).removeRecursively();
        QVERIFY(!settings.luacheckAvailable() || settings.resolvedLuacheckPath() != managed);

        // Nothing configured: a tool downloaded into the share directory is
        // found without touching PATH.
        QFile file(managed);
        QVERIFY(QDir().mkpath(QFileInfo(managed).absolutePath()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
#ifndef Q_OS_WIN
        QVERIFY(file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
#endif
        QSignalSpy spy(&settings, &AppSettings::toolStatusChanged);
        settings.refreshToolStatus();
        QVERIFY(settings.luacheckAvailable());
        QCOMPARE(settings.resolvedLuacheckPath(), managed);
        QVERIFY(spy.size() >= 1);

        // A path typed into Settings still wins over the managed copy.
        const QString typed = QDir(m_tools.filePath(QStringLiteral("typed"))).filePath(executableName);
        QVERIFY(QDir().mkpath(QFileInfo(typed).absolutePath()));
        QFile other(typed);
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.close();
#ifndef Q_OS_WIN
        QVERIFY(other.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
#endif
        settings.setLuacheckPath(typed);
        QCOMPARE(settings.resolvedLuacheckPath(), typed);

        // A configured path that no longer resolves falls back to the managed
        // copy, so a freshly downloaded tool is not shadowed by a stale path.
        settings.setLuacheckPath(QStringLiteral("/nonexistent/luacheck"));
        QVERIFY(settings.luacheckAvailable());
        QCOMPARE(settings.resolvedLuacheckPath(), managed);

        // Without the managed copy either, the broken explicit path stays broken
        // rather than silently running a different PATH copy.
        QVERIFY(QFile::remove(managed));
        settings.refreshToolStatus();
        QVERIFY(!settings.luacheckAvailable());
        QVERIFY(settings.resolvedLuacheckPath().isEmpty());
        QDir(QDir(root).filePath(QStringLiteral("luacheck"))).removeRecursively();

        // Without the managed copy and without a configured path only PATH is left.
        settings.setLuacheckPath(QString());
        settings.refreshToolStatus();
        QVERIFY(settings.resolvedLuacheckPath() != managed);
        QDir(QDir(root).filePath(QStringLiteral("luacheck"))).removeRecursively();
    }

    void testPagesViewDefaultsAndMigration()
    {
        AppSettings settings;
        settings.resetPanelLayout();
        QCOMPARE(settings.visibleLeftPanelViews(),
                 QStringList({QStringLiteral("palette"), QStringLiteral("outline"), QStringLiteral("pages")}));
        QVERIFY(settings.isViewShown(QStringLiteral("pages")));
        QCOMPARE(settings.panelForView(QStringLiteral("pages")), QStringLiteral("left"));

        // Hiding and re-showing the Pages view works like any other dock view.
        settings.toggleView(QStringLiteral("pages"));
        QVERIFY(!settings.isViewShown(QStringLiteral("pages")));
        settings.showAndFocusView(QStringLiteral("pages"));
        QVERIFY(settings.isViewShown(QStringLiteral("pages")));
        QCOMPARE(settings.activeLeftView(), QStringLiteral("pages"));

        // Existing configs that predate the Pages view gain it as a visible left-panel tab.
        {
            auto cfg = KSharedConfig::openConfig();
            KConfigGroup layout = cfg->group(QStringLiteral("PanelLayout"));
            layout.writeEntry(QStringLiteral("LeftPanelViews"),
                              QStringList{QStringLiteral("palette"), QStringLiteral("outline")});
            layout.writeEntry(QStringLiteral("RightPanelViews"),
                              QStringList{QStringLiteral("inspector"), QStringLiteral("symbols"), QStringLiteral("reference")});
            layout.writeEntry(QStringLiteral("HiddenViews"), QStringList{QStringLiteral("reference")});
            layout.writeEntry(QStringLiteral("ActiveLeftView"), QStringLiteral("palette"));
            cfg->sync();
        }
        AppSettings migrated;
        QCOMPARE(migrated.visibleLeftPanelViews(),
                 QStringList({QStringLiteral("palette"), QStringLiteral("outline"), QStringLiteral("pages")}));
        QVERIFY(migrated.isViewShown(QStringLiteral("pages")));
        QCOMPARE(migrated.panelForView(QStringLiteral("pages")), QStringLiteral("left"));

        migrated.resetToDefaults();
        migrated.resetPanelLayout();
    }

    void testClampingAndValidation()
    {
        AppSettings settings;

        settings.setNumericPrecision(1);
        QCOMPARE(settings.numericPrecision(), 4);
        settings.setNumericPrecision(999);
        QCOMPARE(settings.numericPrecision(), 64);

        settings.setEditorFontSize(2);
        QCOMPARE(settings.editorFontSize(), 8);
        settings.setEditorFontSize(100);
        QCOMPARE(settings.editorFontSize(), 28);

        settings.setPlotWidth(10);
        QCOMPARE(settings.plotWidth(), 320);
        settings.setPlotWidth(99999);
        QCOMPARE(settings.plotWidth(), 2400);
        settings.setPlotHeight(10);
        QCOMPARE(settings.plotHeight(), 200);
        settings.setPlotHeight(99999);
        QCOMPARE(settings.plotHeight(), 1600);

        settings.setCompletionMinPrefixLength(0);
        QCOMPARE(settings.completionMinPrefixLength(), 1);
        settings.setCompletionMinPrefixLength(99);
        QCOMPARE(settings.completionMinPrefixLength(), 4);

        settings.setLeftPanelWidth(10);
        QCOMPARE(settings.leftPanelWidth(), 180);
        settings.setLeftPanelWidth(99999);
        QCOMPARE(settings.leftPanelWidth(), 720);
        settings.setRightPanelWidth(10);
        QCOMPARE(settings.rightPanelWidth(), 200);
        settings.setRightPanelWidth(99999);
        QCOMPARE(settings.rightPanelWidth(), 800);

        // Invalid enum values normalize to safe defaults
        settings.setUiStyle(QStringLiteral("invalid"));
        QCOMPARE(settings.uiStyle(), QStringLiteral("breeze"));
        settings.setColorScheme(QStringLiteral("neon"));
        QCOMPARE(settings.colorScheme(), QStringLiteral("system"));
        settings.setDefaultOutputView(QStringLiteral("xml"));
        QCOMPARE(settings.defaultOutputView(), QStringLiteral("math2d"));
        settings.setDefaultPlotStyle(QStringLiteral("bogus"));
        QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("breeze"));
        settings.setDefaultExportPlotStyle(QStringLiteral("bogus"));
        QCOMPARE(settings.defaultExportPlotStyle(), QStringLiteral("gnuplot"));
        settings.setCompletionInsertMode(QStringLiteral("bogus"));
        QCOMPARE(settings.completionInsertMode(), QStringLiteral("parens"));

        // Setting the identical value does not emit a change signal
        QSignalSpy spy(&settings, &AppSettings::numericPrecisionChanged);
        settings.setNumericPrecision(settings.numericPrecision());
        QCOMPARE(spy.size(), 0);
        QSignalSpy schemeSpy(&settings, &AppSettings::colorSchemeChanged);
        settings.setColorScheme(QStringLiteral("system"));
        QCOMPARE(schemeSpy.size(), 0);
    }

    void testKConfigPersistenceRoundTrip()
    {
        {
            AppSettings settings;
            settings.setMaximaPath(QStringLiteral("/opt/maxima"));
            settings.setGnuplotPath(QStringLiteral("/opt/gnuplot"));
            settings.setPdflatexPath(QStringLiteral("/opt/pdflatex"));
            settings.setDvisvgmPath(QStringLiteral("/opt/dvisvgm"));
            settings.setUsePdflatex(false);
            settings.setNumericPrecision(22);
            settings.setPreferFloatOutput(true);
            settings.setEditorFontSize(15);
            settings.setUiStyle(QStringLiteral("fusion"));
            settings.setColorScheme(QStringLiteral("dark"));
            settings.setPlotWidth(880);
            settings.setPlotHeight(520);
            settings.setDefaultPlotStyle(QStringLiteral("breeze_dark"));
            settings.setDefaultExportPlotStyle(QStringLiteral("breeze_light"));
            settings.setPlotConfigAutoUpdate(false);
            settings.setDefaultOutputView(QStringLiteral("unicode2d"));
            settings.setFormatMaximaSymbols(false);
            settings.setInlineCompletionEnabled(false);
            settings.setParameterHintsEnabled(false);
            settings.setCompletionMinPrefixLength(4);
            settings.setCompletionInsertMode(QStringLiteral("params"));
            settings.setMcpEnabled(true);
            settings.setMcpAllowSettingsChanges(true);
            settings.setLeftPanelWidth(333);
            settings.setRightPanelWidth(411);
            settings.setLeftPanelVisible(false);
            settings.setRightPanelVisible(false);
        }

        AppSettings loaded;
        QCOMPARE(loaded.maximaPath(), QStringLiteral("/opt/maxima"));
        QCOMPARE(loaded.gnuplotPath(), QStringLiteral("/opt/gnuplot"));
        QCOMPARE(loaded.pdflatexPath(), QStringLiteral("/opt/pdflatex"));
        QCOMPARE(loaded.dvisvgmPath(), QStringLiteral("/opt/dvisvgm"));
        QVERIFY(!loaded.usePdflatex());
        QCOMPARE(loaded.numericPrecision(), 22);
        QVERIFY(loaded.preferFloatOutput());
        QCOMPARE(loaded.editorFontSize(), 15);
        QCOMPARE(loaded.uiStyle(), QStringLiteral("fusion"));
        QCOMPARE(loaded.colorScheme(), QStringLiteral("dark"));
        QCOMPARE(loaded.plotWidth(), 880);
        QCOMPARE(loaded.plotHeight(), 520);
        QCOMPARE(loaded.defaultPlotStyle(), QStringLiteral("breeze_dark"));
        QCOMPARE(loaded.defaultExportPlotStyle(), QStringLiteral("breeze_light"));
        QVERIFY(!loaded.plotConfigAutoUpdate());
        QCOMPARE(loaded.defaultOutputView(), QStringLiteral("unicode2d"));
        QVERIFY(!loaded.formatMaximaSymbols());
        QVERIFY(!loaded.inlineCompletionEnabled());
        QVERIFY(!loaded.parameterHintsEnabled());
        QCOMPARE(loaded.completionMinPrefixLength(), 4);
        QCOMPARE(loaded.completionInsertMode(), QStringLiteral("params"));
        QVERIFY(loaded.mcpEnabled());
        QVERIFY(loaded.mcpAllowSettingsChanges());
        QCOMPARE(loaded.leftPanelWidth(), 333);
        QCOMPARE(loaded.rightPanelWidth(), 411);
        QVERIFY(!loaded.leftPanelVisible());
        QVERIFY(!loaded.rightPanelVisible());

        loaded.resetToDefaults();
        loaded.resetPanelLayout();
    }

    void testToolResolutionAndLatexFlags()
    {
        AppSettings settings;
        settings.setMaximaPath(QStringLiteral("/nonexistent/definitely-not-maxima-xyz"));
        settings.setGnuplotPath(QStringLiteral("/nonexistent/definitely-not-gnuplot-xyz"));
        settings.setPdflatexPath(QStringLiteral("/nonexistent/definitely-not-pdflatex-xyz"));
        settings.setDvisvgmPath(QStringLiteral("/nonexistent/definitely-not-dvisvgm-xyz"));
        QVERIFY(settings.resolvedMaximaPath().isEmpty());
        QVERIFY(settings.resolvedGnuplotPath().isEmpty());
        QVERIFY(settings.resolvedPdflatexPath().isEmpty());
        QVERIFY(settings.resolvedDvisvgmPath().isEmpty());
        QVERIFY(!settings.maximaAvailable());
        QVERIFY(!settings.gnuplotAvailable());
        QVERIFY(!settings.pdflatexAvailable());
        QVERIFY(!settings.dvisvgmAvailable());
        QVERIFY(!settings.latexAvailable());
        QVERIFY(!settings.latexPdflatexActive());

        QSignalSpy useSpy(&settings, &AppSettings::usePdflatexChanged);
        QSignalSpy rendererSpy(&settings, &AppSettings::latexRendererChanged);
        settings.setUsePdflatex(false);
        if (!settings.usePdflatex()) {
            // Already false from the reset; force the transition the other way.
            settings.setUsePdflatex(true);
            settings.setUsePdflatex(false);
        }
        QVERIFY(useSpy.size() > 0);
        QVERIFY(rendererSpy.size() > 0);
        settings.setUsePdflatex(true);
        QCOMPARE(settings.latexPdflatexActive(), settings.usePdflatex() && settings.latexAvailable());
        QVERIFY(!settings.latexPdflatexActive());

        QTemporaryDir toolDir;
        QVERIFY(toolDir.isValid());
        QString fakeMaxima = toolDir.filePath(QStringLiteral("fake_maxima"));
#ifdef Q_OS_WIN
        fakeMaxima += QStringLiteral(".exe");
#endif
        settings.setMaximaPath(fakeMaxima);
        QVERIFY(!settings.maximaAvailable());
        QVERIFY(settings.resolvedMaximaPath().isEmpty());

        QFile fakeBinary(fakeMaxima);
        QVERIFY(fakeBinary.open(QIODevice::WriteOnly));
        QVERIFY(fakeBinary.write("#!/bin/sh\nexit 0\n") > 0);
        fakeBinary.close();
        QVERIFY(fakeBinary.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));

        QSignalSpy statusSpy(&settings, &AppSettings::toolStatusChanged);
        settings.refreshToolStatus();
        QVERIFY(statusSpy.size() >= 1);
        QVERIFY(settings.maximaAvailable());
        QCOMPARE(settings.resolvedMaximaPath(), QFileInfo(fakeMaxima).absoluteFilePath());

        settings.setMaximaPath(QString());
        settings.setGnuplotPath(QString());
        settings.setPdflatexPath(QString());
        settings.setDvisvgmPath(QString());
        settings.setUsePdflatex(true);
    }

    void testLegacySyncPlotThemeMigration()
    {
        {
            auto cfg = KSharedConfig::openConfig();
            KConfigGroup plotting = cfg->group(QStringLiteral("Plotting"));
            plotting.deleteEntry(QStringLiteral("DefaultPlotStyle"));
            plotting.writeEntry(QStringLiteral("SyncPlotThemeWithBreeze"), false);
            plotting.sync();
        }
        {
            AppSettings settings;
            QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("gnuplot"));
        }

        {
            auto cfg = KSharedConfig::openConfig();
            KConfigGroup plotting = cfg->group(QStringLiteral("Plotting"));
            plotting.deleteEntry(QStringLiteral("DefaultPlotStyle"));
            plotting.writeEntry(QStringLiteral("SyncPlotThemeWithBreeze"), true);
            plotting.sync();
        }
        {
            AppSettings settings;
            QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("breeze"));
            settings.resetToDefaults();
        }
    }

    void testColorSchemePaletteAndFile()
    {
        const QPalette sysPal;
        const QPalette light = AppSettings::buildPaletteForColorScheme(QStringLiteral("light"), sysPal);
        QVERIFY(light.color(QPalette::Window).lightness() > light.color(QPalette::WindowText).lightness());

        const QPalette dark = AppSettings::buildPaletteForColorScheme(QStringLiteral("dark"), sysPal);
        QVERIFY(dark.color(QPalette::Window).lightness() < dark.color(QPalette::WindowText).lightness());

        const QPalette system = AppSettings::buildPaletteForColorScheme(QStringLiteral("system"), sysPal);
        QCOMPARE(system.color(QPalette::Window), sysPal.color(QPalette::Window));

        const QString lightFile = AppSettings::ensureColorSchemeFile(QStringLiteral("light"));
        QVERIFY(!lightFile.isEmpty());
        QVERIFY(QFileInfo::exists(lightFile));
        const QString darkFile = AppSettings::ensureColorSchemeFile(QStringLiteral("dark"));
        QVERIFY(!darkFile.isEmpty());
        QVERIFY(QFileInfo::exists(darkFile));
        QVERIFY(AppSettings::ensureColorSchemeFile(QStringLiteral("system")).isEmpty());
    }

    void testPanelLayoutEdgeCases()
    {
        AppSettings settings;
        settings.resetPanelLayout();

        QCOMPARE(settings.panelForView(QStringLiteral("unknown")), QString());
        QVERIFY(!settings.isViewShown(QStringLiteral("unknown")));
        settings.toggleView(QStringLiteral("unknown"));
        settings.showAndFocusView(QStringLiteral("unknown"));
        settings.moveViewToPanel(QStringLiteral("unknown"), QStringLiteral("left"));
        QVERIFY(!settings.isViewShown(QStringLiteral("unknown")));

        // Invalid target panel is a no-op
        const QStringList leftBefore = settings.leftPanelViews();
        settings.moveViewToPanel(QStringLiteral("palette"), QStringLiteral("top"));
        QCOMPARE(settings.leftPanelViews(), leftBefore);

        // Target index clamps cleanly
        settings.moveViewToPanel(QStringLiteral("outline"), QStringLiteral("right"), 0);
        QCOMPARE(settings.rightPanelViews().first(), QStringLiteral("outline"));
        settings.moveViewToPanel(QStringLiteral("outline"), QStringLiteral("left"), -1);
        QCOMPARE(settings.leftPanelViews().last(), QStringLiteral("outline"));
        settings.moveViewToPanel(QStringLiteral("palette"), QStringLiteral("left"), 999);
        QVERIFY(settings.leftPanelViews().contains(QStringLiteral("palette")));

        // Hidden or wrong-panel active view is rejected
        settings.setActiveLeftView(QStringLiteral("reference"));
        QVERIFY(settings.activeLeftView() != QStringLiteral("reference"));
        settings.setActiveRightView(QStringLiteral("palette"));
        QVERIFY(settings.activeRightView() != QStringLiteral("palette"));
        settings.setActiveLeftView(QStringLiteral("outline"));
        QCOMPARE(settings.activeLeftView(), QStringLiteral("outline"));

        // Signals fire only on change
        QSignalSpy breezeSpy(&settings, &AppSettings::breezeStyleAvailableChanged);
        settings.setBreezeStyleAvailable(false);
        QCOMPARE(breezeSpy.size(), 1);
        settings.setBreezeStyleAvailable(false);
        QCOMPARE(breezeSpy.size(), 1);
        settings.setBreezeStyleAvailable(true);

        QSignalSpy activeSpy(&settings, &AppSettings::activeUiStyleChanged);
        settings.setActiveUiStyle(QStringLiteral("fusion"));
        QCOMPARE(activeSpy.size(), 1);
        settings.setActiveUiStyle(QStringLiteral("fusion"));
        QCOMPARE(activeSpy.size(), 1);
        settings.setActiveUiStyle(QStringLiteral("breeze"));

        settings.resetPanelLayout();
    }

    void ensureColorSchemeFileWritesCompleteFile()
    {
        for (const QString &scheme : {QStringLiteral("light"), QStringLiteral("dark")}) {
            const QString path = AppSettings::ensureColorSchemeFile(scheme);
            QVERIFY2(!path.isEmpty(), qPrintable(scheme));
            QFile f(path);
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QByteArray bytes = f.readAll();
            QVERIFY(bytes.contains("[General]"));
            QVERIFY(bytes.contains("[Colors:Window]"));
        }
        QVERIFY(AppSettings::ensureColorSchemeFile(QStringLiteral("system")).isEmpty());
    }
};

QTEST_MAIN(TestAppSettings)
#include "tst_appsettings.moc"
