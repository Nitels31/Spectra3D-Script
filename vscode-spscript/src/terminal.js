const vscode = require('vscode');

const TERMINAL_NAME = 'SPScript';

function getTerminal(cwd) {
    const existing = vscode.window.terminals.find((t) => t.name === TERMINAL_NAME);
    if (existing) {
        existing.show(true);
        return existing;
    }
    return vscode.window.createTerminal({ name: TERMINAL_NAME, cwd });
}

module.exports = {
    getTerminal,
    TERMINAL_NAME
};
