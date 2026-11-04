const vscode = require('vscode');

const KEYWORDS = [
    'let', 'var', 'def', 'class', 'struct', 'enum', 'namespace',
    'if', 'elif', 'else', 'while', 'for', 'in', 'break', 'continue',
    'return', 'try', 'catch', 'throw', 'import', 'from', 'as',
    'true', 'false', 'nil', 'null', 'undefined', 'and', 'or', 'not'
];

const TYPES = [
    'int', 'float', 'double', 'str', 'string', 'bool', 'list', 'dict',
    'vec3', 'color', 'void', 'any', 'Vec3', 'Color', 'Vector3',
    'Matrix4', 'Quaternion', 'Entity', 'Scene', 'Camera', 'Light',
    'Rigidbody', 'Collider', 'Trigger', 'AudioSource', 'AudioListener',
    'Label', 'Button', 'Panel', 'Image', 'Shader', 'Material'
];

const BUILTINS = [
    'print', 'len', 'str', 'int', 'float', 'double', 'bool', 'type', 'input',
    'range', 'abs', 'min', 'max', 'sum', 'ord', 'chr',
    'read_file', 'write_file', 'append_file', 'file_exists', 'delete_file',
    'file_size', 'list_dir', 'make_dir',
    'time', 'now', 'sleep',
    'json_parse', 'json_stringify', 'json_pretty',
    'spl_parse', 'spl_stringify', 'spl_pretty', 'spl_load', 'spl_save',
    'sqrt', 'sin', 'cos', 'tan', 'atan2', 'pow', 'floor', 'ceil', 'round',
    'random', 'random_range',
    'map', 'filter', 'reduce',
    'lerp', 'moveTowards', 'wrap', 'sign', 'repeat', 'shuffle', 'randomPoint',
    'showMessage', 'log', 'logWarning', 'logError', 'quit',
    'resultOk', 'resultError', 'isOk', 'isError', 'unwrap', 'unwrapOr',
    'callFunction'
];

const ENGINE_API = [
    'downKey', 'justPressed', 'justReleased', 'mouseX', 'mouseY', 'mouseDown',
    'gamepadDown', 'gamepadAxis', 'deltaTime', 'frame', 'wait',
    'playSound', 'stopSound', 'playMusic', 'stopMusic', 'soundPlaying', 'setVolume',
    'loadModel', 'loadTexture', 'loadMaterial', 'loadScene', 'loadFont',
    'vec3.add', 'vec3.sub', 'vec3.mul', 'vec3.dot', 'vec3.cross',
    'vec3.length', 'vec3.normalize', 'vec3.lerp', 'distance', 'clamp',
    'on', 'off', 'emit', 'after', 'every', 'cancelTimer',
    'raycast', 'applyImpulse', 'setGravity', 'getGravity',
    'createEntity', 'clone', 'setParent', 'findByTag', 'findAllByTag',
    'screenToWorld', 'worldToScreen', 'setCursorVisible',
    'playAnimation', 'stopAnimation', 'emitParticles', 'setTimeScale',
    'pauseGame', 'resumeGame', 'getFPS', 'platform',
    'quatFromEuler', 'quatMultiply', 'quatRotate', 'quatSlerp',
    'mat4Translation', 'mat4Scaling', 'mat4Rotation', 'mat4Perspective',
    'mat4Multiply', 'mat4Transform'
];

const ENGINE_CLASSES = [
    'Entity', 'Scene', 'Camera', 'Light', 'Rigidbody', 'Collider', 'Trigger',
    'AudioSource', 'AudioListener', 'Label', 'Button', 'Vector3', 'Color',
    'Shader', 'Material', 'Panel', 'Image', 'Quaternion', 'Matrix4'
];

const STRING_METHODS = [
    'upper', 'lower', 'strip', 'split', 'replace', 'find', 'startswith',
    'endswith', 'contains', 'count', 'isdigit', 'isalpha', 'isspace', 'join'
];

const LIST_METHODS = [
    'append', 'pop', 'insert', 'remove', 'index', 'reverse', 'sort', 'clear'
];

const DICT_METHODS = ['get', 'has', 'keys', 'values', 'items'];

function createCompletionItem(label, kind, detail) {
    const item = new vscode.CompletionItem(label, kind);
    if (detail) item.detail = detail;
    return item;
}

function provideCompletions(document, position) {
    const line = document.lineAt(position.line);
    const textBefore = line.text.substring(0, position.character);
    const items = [];

    const afterDot = /\.\s*$/.test(textBefore);
    const afterType = /\b(int|float|double|str|string|bool|list|dict|vec3|color|void|any)\s+$/.test(textBefore);

    if (afterDot) {
        for (const m of STRING_METHODS) {
            items.push(createCompletionItem(m, vscode.CompletionItemKind.Method));
        }
        for (const m of LIST_METHODS) {
            items.push(createCompletionItem(m, vscode.CompletionItemKind.Method));
        }
        for (const m of DICT_METHODS) {
            items.push(createCompletionItem(m, vscode.CompletionItemKind.Method));
        }
        for (const cls of ENGINE_CLASSES) {
            items.push(createCompletionItem(cls, vscode.CompletionItemKind.Class));
        }
        return items;
    }

    if (afterType) {
        for (const t of TYPES) {
            items.push(createCompletionItem(t, vscode.CompletionItemKind.Struct));
        }
        return items;
    }

    for (const kw of KEYWORDS) {
        items.push(createCompletionItem(kw, vscode.CompletionItemKind.Keyword));
    }
    for (const t of TYPES) {
        items.push(createCompletionItem(t, vscode.CompletionItemKind.Struct));
    }
    for (const b of BUILTINS) {
        items.push(createCompletionItem(b, vscode.CompletionItemKind.Function));
    }
    for (const e of ENGINE_API) {
        items.push(createCompletionItem(e, vscode.CompletionItemKind.Function));
    }
    for (const c of ENGINE_CLASSES) {
        items.push(createCompletionItem(c, vscode.CompletionItemKind.Class));
    }

    return items;
}

module.exports = {
    provideCompletions
};
