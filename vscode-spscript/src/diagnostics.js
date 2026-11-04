const vscode = require('vscode');
const config = require('./config');

const diagnostics = vscode.languages.createDiagnosticCollection('spscript');

function clear() {
    diagnostics.clear();
}

function set(uri, diagnosticsList) {
    if (!config.isDiagnosticsEnabled()) return;
    if (diagnosticsList.length) {
        diagnostics.set(uri, diagnosticsList);
    } else {
        diagnostics.delete(uri);
    }
}

function deleteFor(uri) {
    diagnostics.delete(uri);
}

module.exports = {
    diagnostics,
    clear,
    set,
    deleteFor
};
