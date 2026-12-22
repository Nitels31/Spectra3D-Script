const path = require('path');
const vscode = require('vscode');
const compiler = require('./compiler');
const terminal = require('./terminal');
const completion = require('./completion');
const diagnostics = require('./diagnostics');
const config = require('./config');

async function saveIfNeeded(document) {
    if (document.isUntitled) {
        vscode.window.showErrorMessage('SPScript: save the file before running it');
        return false;
    }
    if (!document.isDirty) {
        return true;
    }
    return await document.save();
}

async function selectCompiler() {
    const picked = await vscode.window.showOpenDialog({
        canSelectFiles: true,
        canSelectFolders: false,
        canSelectMany: false,
        title: 'Select the Spectra3D Script compiler (spsc)'
    });
    if (!picked || !picked.length) return null;
    const target = picked[0].fsPath;
    const scope = vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders.length
        ? vscode.ConfigurationTarget.Workspace
        : vscode.ConfigurationTarget.Global;
    await config.getConfig().update('compilerPath', target, scope);
    compiler.clearCache();
    vscode.window.showInformationMessage('SPScript: compiler set to ' + target);
    return target;
}

// Resolves the compiler and asks the user when it cannot be found.
async function getCompiler(document) {
    const startDir = document ? path.dirname(document.uri.fsPath) : undefined;
    const resolved = compiler.resolveCompiler(startDir);
    if (compiler.isResolved(resolved)) return resolved;

    const action = await vscode.window.showErrorMessage(
        'SPScript: cannot find spsc. Select the compiler or set "spscript.compilerPath".',
        'Select compiler...'
    );
    if (action === 'Select compiler...') {
        await selectCompiler();
        compiler.clearCache();
        const retry = compiler.resolveCompiler(startDir);
        if (compiler.isResolved(retry)) return retry;
    }
    return null;
}

async function checkDocument(document) {
    if (!document || document.languageId !== 'spscript') return;
    if (!config.isDiagnosticsEnabled()) return;

    const c = await getCompiler(document);
    if (!c) return;

    const result = await compiler.runCompiler(c, ['--check', document.uri.fsPath],
        path.dirname(document.uri.fsPath));
    const found = compiler.parseDiagnostics(result.output);
    diagnostics.set(document.uri, found);
}

async function checkFile(editor) {
    if (!editor) return;
    await checkDocument(editor.document);
    const found = diagnostics.diagnostics.get(editor.document.uri) || [];
    if (found.length) {
        const first = found[0];
        const message = `SPScript: ${found.length} problem(s), first on line ${first.range.start.line + 1}`;
        vscode.window.showWarningMessage(message);
    }
}

async function runFile(editor, extraArgs) {
    if (!editor) return;
    const document = editor.document;
    if (!(await saveIfNeeded(document))) return;

    await checkDocument(document);

    const file = document.uri.fsPath;
    const c = await getCompiler(document);
    if (!c) return;
    const root = compiler.workspaceRoot();
    const cwd = root || path.dirname(file);
    const extra = config.getRunArguments();

    const args = [file].concat(extra ? extra.split(/\s+/) : []).concat(extraArgs || []);
    const t = terminal.getTerminal(cwd);
    t.sendText(compiler.buildCommand(c, args), true);
    t.sendText(compiler.exitCodeCommand(), true);
}

async function compileFile(editor) {
    if (!editor) return;
    const document = editor.document;
    if (!(await saveIfNeeded(document))) return;

    await checkDocument(document);

    const file = document.uri.fsPath;
    const c = await getCompiler(document);
    if (!c) return;
    const root = compiler.workspaceRoot();
    const cwd = root || path.dirname(file);

    const directory = config.getOutputDirectory();
    const target = path.join(directory, path.basename(file, path.extname(file)) + '.spc');
    const output = root ? path.join(root, target) : target;

    const t = terminal.getTerminal(cwd);
    t.sendText(compiler.buildCommand(c, [file, '-o', output]), true);
    t.sendText(compiler.exitCodeCommand(), true);
}

async function runWithArgs(editor) {
    if (!editor) return;
    const args = await vscode.window.showInputBox({
        title: 'SPScript: arguments',
        prompt: 'Command line arguments passed to the script',
        placeHolder: '--run'
    });
    if (args === undefined) return;
    await runFile(editor, args.trim() ? args.trim().split(/\s+/) : []);
}

function registerCommands(context) {
    context.subscriptions.push(
        vscode.commands.registerCommand('spscript.runFile', () =>
            runFile(vscode.window.activeTextEditor, [])
        ),
        vscode.commands.registerCommand('spscript.runWithArgs', () =>
            runWithArgs(vscode.window.activeTextEditor)
        ),
        vscode.commands.registerCommand('spscript.compileFile', () =>
            compileFile(vscode.window.activeTextEditor)
        ),
        vscode.commands.registerCommand('spscript.checkFile', () =>
            checkFile(vscode.window.activeTextEditor)
        ),
        vscode.commands.registerCommand('spscript.selectCompiler', () =>
            selectCompiler()
        ),
        vscode.languages.registerCompletionItemProvider('spscript', {
            provideCompletionItems(doc, pos) {
                return completion.provideCompletions(doc, pos);
            }
        }),
        vscode.workspace.onDidSaveTextDocument((document) => {
            if (document.fileName.endsWith('.sps') && config.isCheckOnSave()) {
                checkDocument(document);
            }
        }),
        vscode.workspace.onDidChangeConfiguration((event) => {
            if (event.affectsConfiguration('spscript.compilerPath')) {
                compiler.clearCache();
            }
        })
    );
}

module.exports = {
    registerCommands,
    checkDocument,
    checkFile,
    runFile,
    compileFile,
    runWithArgs,
    selectCompiler
};
