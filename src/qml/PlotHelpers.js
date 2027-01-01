.pragma library

function effectiveStyle(plotStyle, defaultPlotStyle) {
    return (plotStyle === "auto" || !plotStyle || plotStyle.length === 0)
           ? defaultPlotStyle
           : plotStyle
}

function canvasColor(effectivePlotStyle, themeBg) {
    if (effectivePlotStyle === "breeze_light") return "#fcfcfc"
    if (effectivePlotStyle === "breeze_dark") return "#232629"
    if (effectivePlotStyle === "breeze") return themeBg
    return "#ffffff"
}
