const vscode = require('vscode');
const path = require('path');
const fs = require('fs');
const { execFile } = require('child_process');
const config = require('./config');

function isWindows() {
    return process.platform === 'win32';
}

function workspaceRoot() {
    const folders = vscode.workspace.workspaceFolders;
    return folders && folders.length ? folders[0].uri.fsPath : undefined;
}

function resolveCompiler() {
    const configured = config.getCompilerPath();
    if (configured) {
        return configured;
    }

    const folders = vscode.workspace.workspaceFolders || [];
    for (const folder of folders) {
        const root = folder.uri.fsPath;
        const candidates = isWindows()
            ? [path.join(root, 'bin', 'spsc.exe'), path.join(root, 'spsc.exe')]
            : [path.join(root, 'bin', 'spsc'), path.join(root, 'spsc')];
        for (const candidate of candidates) {
            if (fs.existsSync(candidate)) {
                return candidate;
            }
        }
    }
    return isWindows() ? 'spsc.exe' : 'spsc';
}

function quote(value) {
    if (isWindows()) {
        return '"' + value + '"';
    }
    return "'" + value.replace(/'/g, "'\\''") + "'";
}

function shellKind() {
    const shell = ((vscode.env && vscode.env.shell) || '').toLowerCase();
    if (shell.indexOf('pwsh') !== -1 || shell.indexOf('powershell') !== -1) {
        return 'powershell';
    }
    if (shell.indexOf('cmd') !== -1) {
        return 'cmd';
    }
    return isWindows() ? 'powershell' : 'posix';
}

function buildCommand(compiler, args) {
    const parts = [quote(compiler)].concat(args.map(quote)).join(' ');
    return shellKind() === 'powershell' ? '& ' + parts : parts;
}

function exitCodeCommand() {
    switch (shellKind()) {
        case 'cmd':
            return 'echo exit code: %errorlevel%';
        case 'powershell':
            return 'echo "exit code: $LASTEXITCODE"';
        default:
            return 'echo "exit code: $?"';
    }
}

function runCompiler(compiler, args) {
    return new Promise((resolve) => {
        execFile(compiler, args, { cwd: workspaceRoot() }, (error, stdout, stderr) => {
            const output = (stdout || '') + (stderr || '');
            resolve({ code: error ? (error.code || 1) : 0, output });
        });
    });
}

const DIAG_PATTERN = /^(.*?):(\d+):(\d+):\s*(error|warning):\s*(.*)$/;

function parseDiagnostics(output) {
    const found = [];
    for (const line of output.split(/\r?\n/)) {
        const match = DIAG_PATTERN.exec(line.trim());
        if (!match) continue;
        const row = Math.max(0, Number(match[2]) - 1);
        const column = Math.max(0, Number(match[3]) - 1);
        const severity = match[4] === 'warning'
            ? vscode.DiagnosticSeverity.Warning
            : vscode.DiagnosticSeverity.Error;
        const range = new vscode.Range(row, column, row, column + 1);
        found.push(new vscode.Diagnostic(range, match[5], severity));
    }
    return found;
}

module.exports = {
    resolveCompiler,
    quote,
    shellKind,
    buildCommand,
    exitCodeCommand,
    runCompiler,
    parseDiagnostics,
    workspaceRoot,
    isWindows
};
