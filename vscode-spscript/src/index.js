const vscode = require('vscode');
const diagnostics = require('./diagnostics');
const commands = require('./commands');

function activate(context) {
    diagnostics.clear();
    commands.registerCommands(context);
}

function deactivate() {
    diagnostics.clear();
}

module.exports = { activate, deactivate };
