.pragma library

// Keep ordinary Tab for editing unless the caller wants dialog-style navigation.
function move(editor, event, navigateOnTab) {
    if (event.key !== Qt.Key_Tab && event.key !== Qt.Key_Backtab) {
        return false
    }

    const modifiers = event.modifiers
    if (modifiers & (Qt.AltModifier | Qt.MetaModifier)) {
        return false
    }
    const backwards = event.key === Qt.Key_Backtab || Boolean(modifiers & Qt.ShiftModifier)
    if (!backwards && !navigateOnTab && !(modifiers & Qt.ControlModifier)) {
        return false
    }

    const next = editor.nextItemInFocusChain(!backwards)
    if (next && next !== editor) {
        next.forceActiveFocus(backwards ? Qt.BacktabFocusReason : Qt.TabFocusReason)
    }
    event.accepted = true
    return true
}

function syncTextPreservingCursor(editor, value) {
    if (editor && editor.text !== value) {
        const pos = Math.min(editor.cursorPosition, value.length)
        editor.text = value
        editor.cursorPosition = pos
    }
}
