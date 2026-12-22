const vscode = require('vscode');
const path = require('path');
const fs = require('fs');
const { execFile, execFileSync } = require('child_process');
const config = require('./config');

let cachedCompiler = null;
let cachedKey = '';

function isWindows() {
    return process.platform === 'win32';
}

function workspaceRoot() {
    const folders = vscode.workspace.workspaceFolders;
    return folders && folders.length ? folders[0].uri.fsPath : undefined;
}

function compilerNames() {
    return isWindows() ? ['spsc.exe', 'spsc'] : ['spsc', 'spsc.exe'];
}

// Candidate locations, in priority order. A freshly built CMake binary in
// build/bin is preferred over the shipped bin/ copy.
function candidatesIn(dir) {
    const result = [];
    for (const name of compilerNames()) {
        result.push(path.join(dir, 'build', 'bin', name));
        result.push(path.join(dir, 'bin', name));
        result.push(path.join(dir, 'out', 'sdk', 'bin', name));
        result.push(path.join(dir, name));
    }
    return result;
}

// Walk upwards from startDir looking for a compiler installation.
function findUpwards(startDir, maxLevels) {
    let dir = startDir;
    for (let level = 0; dir && level < maxLevels; level++) {
        for (const candidate of candidatesIn(dir)) {
            try {
                if (fs.statSync(candidate).isFile()) return candidate;
            } catch (_) {
                // not present
            }
        }
        const parent = path.dirname(dir);
        if (parent === dir) break;
        dir = parent;
    }
    return null;
}

// Last resort: ask the OS where spsc lives.
function findOnPath() {
    const tool = isWindows() ? 'where.exe' : 'which';
    for (const name of compilerNames()) {
        try {
            const out = execFileSync(tool, [name], {
                encoding: 'utf8',
                timeout: 3000,
                windowsHide: true,
                stdio: ['ignore', 'pipe', 'ignore']
            });
            for (const line of out.split(/\r?\n/)) {
                const candidate = line.trim();
                if (candidate && fs.existsSync(candidate)) return candidate;
            }
        } catch (_) {
            // not on PATH
        }
    }
    return null;
}

function clearCache() {
    cachedCompiler = null;
    cachedKey = '';
}

// Returns an absolute path when the compiler was found, otherwise a bare name
// (backwards compatibility). Pass the directory of the active file so a
// project outside the compiler repository still finds it.
function resolveCompiler(startDir) {
    const configured = config.getCompilerPath();
    if (configured) {
        const base = startDir || workspaceRoot() || process.cwd();
        return path.isAbsolute(configured) ? configured : path.resolve(base, configured);
    }

    const key = [startDir || '', workspaceRoot() || '', process.env.PATH || ''].join('|');
    if (cachedCompiler && key === cachedKey) return cachedCompiler;

    const roots = [];
    if (startDir) roots.push(startDir);
    const root = workspaceRoot();
    if (root) roots.push(root);
    for (const folder of (vscode.workspace.workspaceFolders || [])) {
        roots.push(folder.uri.fsPath);
    }

    for (const candidateRoot of roots) {
        const found = findUpwards(candidateRoot, 8);
        if (found) {
            cachedCompiler = found;
            cachedKey = key;
            return found;
        }
    }

    const envPath = process.env.SPSC_PATH || process.env.SPS_COMPILER;
    if (envPath && fs.existsSync(envPath)) {
        cachedCompiler = envPath;
        cachedKey = key;
        return envPath;
    }

    const onPath = findOnPath();
    if (onPath) {
        cachedCompiler = onPath;
        cachedKey = key;
        return onPath;
    }

    return isWindows() ? 'spsc.exe' : 'spsc';
}

function isResolved(compilerPath) {
    return !!compilerPath && path.isAbsolute(compilerPath) && fs.existsSync(compilerPath);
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

function buildCommand(compilerPath, args) {
    const parts = [quote(compilerPath)].concat(args.map(quote)).join(' ');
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

function runCompiler(compilerPath, args, cwd) {
    return new Promise((resolve) => {
        execFile(compilerPath, args, {
            cwd: cwd || workspaceRoot() || process.cwd(),
            windowsHide: true
        }, (error, stdout, stderr) => {
            const output = (stdout || '') + (stderr || '');
            resolve({ code: error ? (error.code || 1) : 0, output });
        });
    });
}

// The compiler prints "file:line: error: ..." or "file:line:col: error: ...".
const DIAG_PATTERN = /^(.*?):(\d+)(?::(\d+))?:\s*(error|warning):\s*(.*)$/;

function parseDiagnostics(output) {
    const found = [];
    for (const line of output.split(/\r?\n/)) {
        const match = DIAG_PATTERN.exec(line.trim());
        if (!match) continue;
        const row = Math.max(0, Number(match[2]) - 1);
        const column = Math.max(0, Number(match[3] || 1) - 1);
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
    clearCache,
    isResolved,
    quote,
    shellKind,
    buildCommand,
    exitCodeCommand,
    runCompiler,
    parseDiagnostics,
    workspaceRoot,
    isWindows
};
