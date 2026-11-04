const vscode = require('vscode');

function getConfig() {
    return vscode.workspace.getConfiguration('spscript');
}

function getCompilerPath() {
    return (getConfig().get('compilerPath') || '').trim();
}

function getOutputDirectory() {
    return (getConfig().get('outputDirectory') || 'out').trim();
}

function getRunArguments() {
    return (getConfig().get('runArguments') || '').trim();
}

function isDiagnosticsEnabled() {
    return getConfig().get('enableDiagnostics') !== false;
}

function isCheckOnSave() {
    return getConfig().get('checkOnSave') !== false;
}

module.exports = {
    getConfig,
    getCompilerPath,
    getOutputDirectory,
    getRunArguments,
    isDiagnosticsEnabled,
    isCheckOnSave
};
