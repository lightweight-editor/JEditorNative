'use strict';

const { spawn } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');
const { fileURLToPath, pathToFileURL } = require('node:url');

const timeoutMs = 10000;
const maxMessage = 4 * 1024 * 1024;
const maxDisplay = 4096;
const pageSize = 200;
const threadId = 1;
const group = 'jeditor';
const scripts = new Map();
const breakpoints = new Map();
const pending = new Map();
let sequence = 0;
let callId = 0;
let nextHandle = 0;
let socket;
let child;
let root;
// 編輯器給的專案路徑（未解析連結），用來辨認它寄來的路徑 / The project path as the editor gave it, links unresolved,
// to recognise the paths it sends.
let givenRoot;
let webOrigin;
let paused;
let closing = false;
let configured = false;
let earlyPause;
let entry = false;

// Node 自己的除錯訊息，其中的位址能連上偵錯器；結束時偶爾會再印一次 / Node's own debugger messages. Their address gives
// access to the inspector, and Node sometimes prints it once more as it ends.
const nodeMessages = new RegExp('^(?:' + [
    'Debugger (?:listening|ending) on ws://127\\.0\\.0\\.1:\\S+', 'For help, see: https://nodejs\\.org/\\S+',
    'Debugger attached\\.', 'Waiting for the debugger to disconnect\\.\\.\\.'
].join('|') + ')(?:\\r?\\n|$)', 'gm');

class DebugError extends Error {}

function send(packet) {
    const body = Buffer.from(JSON.stringify({ seq: ++sequence, ...packet }));
    process.stdout.write('Content-Length: ' + body.length + '\r\n\r\n');
    return process.stdout.write(body);
}

function event(name, body = {}) {
    return send({ type: 'event', event: name, body });
}

function output(text, category, stream) {
    if (text && !event('output', { category, output: text }) && stream) {
        stream.pause();
        process.stdout.once('drain', () => stream.resume());
    }
}

function call(method, params = {}) {
    return new Promise((resolve, reject) => {
        if (!socket || socket.readyState !== WebSocket.OPEN) {
            reject(new DebugError('closed'));
            return;
        }
        const id = ++callId;
        const timer = setTimeout(() => {
            pending.delete(id);
            reject(new DebugError('timeout'));
        }, timeoutMs);
        pending.set(id, packet => {
            clearTimeout(timer);
            if (packet.error) {
                reject(new DebugError('request'));
            } else {
                resolve(packet.result);
            }
        });
        socket.send(JSON.stringify({ id, method, params }));
    });
}

function connect(endpoint) {
    return new Promise((resolve, reject) => {
        const ws = socket = new WebSocket(endpoint);
        const fail = () => reject(new DebugError('connect'));
        const timer = setTimeout(() => {
            fail();
            ws.close();
        }, timeoutMs);
        ws.onopen = () => {
            clearTimeout(timer);
            resolve();
        };
        ws.onerror = fail;
        ws.onclose = () => {
            clearTimeout(timer);
            fail();
            for (const answer of pending.values()) {
                answer({ error: true });
            }
            pending.clear();
            if (!closing && !child) {
                event('terminated');
            }
        };
        ws.onmessage = ({ data }) => {
            try {
                const packet = JSON.parse(data);
                if (packet.id) {
                    pending.get(packet.id)?.(packet);
                    pending.delete(packet.id);
                } else if (!closing) {
                    notification(packet.method, packet.params || {}).catch(shutdown);
                }
            } catch {
                shutdown();
            }
        };
    });
}

function localFile(name) {
    if (!path.isAbsolute(name) || /^[\\/]{2}/.test(name)) {
        return '';
    }
    const inside = (file, base = root) => {
        const relative = path.relative(base, file);
        return relative && !path.isAbsolute(relative) && !relative.startsWith('..' + path.sep) && relative !== '..';
    };
    // 專案上層可能是連結（macOS 的 /var 指向 /private/var）：編輯器寄來的是未解析的路徑，解析後仍須在真正的根目錄內。
    // A folder above the project may be a link (/var points to /private/var on macOS): the editor sends unresolved
    // paths, and the resolved file must still sit inside the real root.
    if (inside(name) || inside(name, givenRoot)) {
        try {
            const file = fs.realpathSync(name);
            if (inside(file) && fs.statSync(file).isFile()) {
                return file;
            }
        } catch {
            // 指令碼可以只存在於記憶體。/ Some scripts have no file on disk.
        }
    }
    return '';
}

function sourcePath(raw) {
    try {
        const url = new URL(raw);
        if (url.username || url.password) {
            return '';
        }
        if (!webOrigin && url.protocol === 'file:' && !url.host) {
            return localFile(fileURLToPath(url));
        }
        if (webOrigin && url.origin === webOrigin) {
            const name = decodeURIComponent(url.pathname.slice(1));
            if (!name.includes('\\') && !name.includes(':') && !name.startsWith('/')) {
                return localFile(path.resolve(root, name));
            }
        }
    } catch {
        return '';
    }
    return '';
}

function sourceURL(file) {
    if (webOrigin) {
        const relative = path.relative(root, file).split(path.sep).map(encodeURIComponent).join('/');
        return webOrigin + '/' + relative;
    }
    return pathToFileURL(file).href;
}

function pageAllowed(raw) {
    const url = new URL(raw);
    if (url.username || url.password) {
        return false;
    }
    if (url.protocol === 'file:') {
        if (webOrigin === undefined) {
            webOrigin = null;
        }
        return webOrigin === null && !!sourcePath(raw);
    }
    if (!['http:', 'https:'].includes(url.protocol) || !['127.0.0.1', 'localhost', '[::1]'].includes(url.hostname)) {
        return false;
    }
    if (webOrigin === undefined) {
        webOrigin = url.origin;
    }
    return webOrigin === url.origin;
}

function launchNode(args) {
    const program = localFile(args.program);
    if (!/\.(?:mjs|cjs|js)$/i.test(program)) {
        throw new DebugError('script');
    }
    entry = true;
    return new Promise((resolve, reject) => {
        const fail = () => reject(new DebugError('launch'));
        const timer = setTimeout(fail, timeoutMs);
        child = spawn(process.execPath, ['--inspect-brk=127.0.0.1:0', '--', program, ...args.args], {
            cwd: root, windowsHide: true, stdio: ['ignore', 'pipe', 'pipe']
        });
        child.on('error', fail);
        child.on('close', code => {
            clearTimeout(timer);
            fail();
            if (!closing) {
                event('exited', { exitCode: code ?? 1 });
                event('terminated');
            }
        });
        child.stdout.setEncoding('utf8').on('data', text => output(text, 'stdout', child.stdout));
        let banner = '';
        child.stderr.setEncoding('utf8').on('data', text => {
            if (banner !== null) {
                banner += text;
                const match = /^Debugger listening on (ws:\/\/127\.0\.0\.1:\d+\/[a-f0-9-]+)\r?\n/m.exec(banner);
                if (match) {
                    clearTimeout(timer);
                    banner = null;
                    resolve(match[1]);
                } else if (banner.length > maxDisplay) {
                    fail();
                }
                return;
            }
            // Node 會等偵錯器斷線才退出。/ Node waits for the inspector to detach before exiting.
            if (text.includes('Waiting for the debugger to disconnect...')) {
                socket?.close();
            }
            output(text.replace(nodeMessages, ''), 'stderr', child.stderr);
        });
    });
}

async function start(command, args) {
    if (!path.isAbsolute(args.cwd) || /^[\\/]{2}/.test(args.cwd)) {
        throw new DebugError('script');
    }
    givenRoot = path.resolve(args.cwd);
    root = fs.realpathSync(args.cwd);
    if (command === 'launch') {
        await connect(await launchNode(args));
    } else {
        const endpoint = /^ws:\/\/127\.0\.0\.1:([1-9]\d{0,4})\/devtools\/page\/[A-Za-z0-9_-]{1,128}$/.exec(args.endpoint);
        if (!endpoint || Number(endpoint[1]) > 65535) {
            throw new DebugError('endpoint');
        }
        await connect(endpoint[0]);
        const { frameTree } = await call('Page.getFrameTree');
        if (!pageAllowed(frameTree.frame.url)) {
            throw new DebugError('page');
        }
        await call('Page.enable');
    }
    await call('Runtime.enable');
    await call('Debugger.enable');
    event('initialized');
}

function killChild() {
    if (child && child.exitCode === null && !child.killed) {
        child.kill();
    }
}

function shutdown() {
    if (closing) {
        return;
    }
    closing = true;
    killChild();
    socket?.close();
    process.stdin.pause();
    process.stdin.unref();
    setTimeout(() => process.exit(0), 500).unref();
}

process.on('exit', killChild);
process.stdout.on('error', shutdown);
process.stdin.on('end', shutdown).on('error', shutdown);

function display(value) {
    if (!value) {
        return '[Getter]';
    }
    let text = value.unserializableValue ?? value.description ?? String(value.value ?? value.type);
    if (value.type === 'string') {
        text = JSON.stringify(value.value);
    }
    if (text.length <= maxDisplay) {
        return text;
    }
    return text.slice(0, maxDisplay).replace(/[\ud800-\udbff]$/, '') + '…';
}

function putReference(data) {
    const id = ++nextHandle;
    paused.references.set(id, data);
    return id;
}

function describe(value, frame, expression) {
    const array = ['array', 'typedarray'].includes(value?.subtype);
    const length = array ? Number(/\((\d+)\)$/.exec(value.description)?.[1]) : 0;
    return {
        value: display(value),
        type: value?.className ?? value?.subtype ?? value?.type ?? '',
        variablesReference: value?.objectId ? putReference({ objectId: value.objectId, frame, expression, length }) : 0
    };
}

function scopes(frame) {
    return frame.scopeChain.map((scope, scopeNumber) => ({
        name: scope.name ? scope.type + ' (' + scope.name + ')' : scope.type,
        expensive: scope.type === 'global',
        variablesReference: putReference({ objectId: scope.object.objectId, frame, scopeNumber })
    }));
}

function variable(parent, property) {
    const name = property.name;
    const value = paused.changes.get(parent.objectId)?.get(name) ?? property.value;
    const expression = parent.expression ? parent.expression + '[' + JSON.stringify(name) + ']' : name;
    const item = { name, evaluateName: expression, ...describe(value, parent.frame, expression) };
    if (!property.writable || !value || property.symbol) {
        item.presentationHint = { attributes: ['readOnly'] };
    } else {
        parent.writable.add(name);
    }
    return item;
}

// 在偵錯目標複製這一頁的屬性描述，不讀取 getter 或傳回整個陣列。
// Copy this page of descriptors in the target without invoking getters or transferring the entire array.
function indexedPage(start, end) {
    const page = Object.create(null);
    for (let index = start; index < end; ++index) {
        const descriptor = Object.getOwnPropertyDescriptor(this, index);
        if (descriptor) {
            Object.defineProperty(page, index, descriptor);
        }
    }
    return page;
}

async function variables(parent) {
    const { objectId, offset = 0, length } = parent;
    const next = offset + pageSize;
    let properties;
    let total;
    if (length > pageSize) {
        const reply = await call('Runtime.callFunctionOn', {
            objectId, functionDeclaration: indexedPage.toString(), silent: true, objectGroup: group,
            arguments: [{ value: offset }, { value: Math.min(length, next) }]
        });
        if (reply.exceptionDetails) {
            throw new DebugError('request');
        }
        const temporary = reply.result.objectId;
        properties = (await call('Runtime.getProperties', { objectId: temporary, ownProperties: true })).result;
        await call('Runtime.releaseObject', { objectId: temporary });
        total = length;
    } else {
        const { result } = await call('Runtime.getProperties', { objectId, ownProperties: true });
        properties = result.slice(offset, next);
        total = result.length;
    }
    parent.writable = new Set();
    const page = properties.map(property => variable(parent, property));
    if (length > pageSize && !offset) {
        page.push({
            name: 'length', value: String(length), type: 'number', variablesReference: 0,
            presentationHint: { attributes: ['readOnly'] }
        });
    }
    if (total > next) {
        page.push({
            name: '[' + next + ' … ' + (total - 1) + ']',
            value: '', presentationHint: { kind: 'virtual', attributes: ['readOnly'] },
            variablesReference: putReference({ ...parent, offset: next })
        });
    }
    return { variables: page };
}

async function typeSource(parent) {
    const properties = objectId => call('Runtime.getProperties', {
        objectId, ownProperties: true, nonIndexedPropertiesOnly: true
    });
    const internals = (value, name) => value.internalProperties?.find(item => item.name === name)?.value;
    const object = await properties(parent.objectId);
    let location = internals(object, '[[FunctionLocation]]');
    const prototype = internals(object, '[[Prototype]]');
    if (!location && prototype?.objectId) {
        const descriptors = await properties(prototype.objectId);
        const constructor = descriptors.result.find(item => item.name === 'constructor')?.value;
        if (constructor?.objectId) {
            location = internals(await properties(constructor.objectId), '[[FunctionLocation]]');
        }
    }
    const file = scripts.get(location?.value?.scriptId);
    if (!file) {
        return {};
    }
    return {
        source: { path: file }, line: location.value.lineNumber + 1, column: location.value.columnNumber + 1
    };
}

async function evaluate(frame, expression) {
    const params = { expression, objectGroup: group, silent: true };
    const answer = frame
        ? await call('Debugger.evaluateOnCallFrame', { ...params, callFrameId: frame.callFrameId })
        : await call('Runtime.evaluate', params);
    if (answer.exceptionDetails) {
        throw new DebugError('expression');
    }
    return answer.result;
}

function argument(value) {
    if (value.objectId) {
        return { objectId: value.objectId };
    }
    if (value.unserializableValue !== undefined) {
        return { unserializableValue: value.unserializableValue };
    }
    return { value: value.value };
}

async function assign(parent, name, expression) {
    if (!parent.writable?.has(name)) {
        throw new DebugError('readonly');
    }
    const value = await evaluate(parent.frame, expression);
    const { objectId, frame, scopeNumber } = parent;
    if (scopeNumber !== undefined && frame.scopeChain[scopeNumber].type !== 'global') {
        await call('Debugger.setVariableValue', {
            scopeNumber, variableName: name, newValue: argument(value), callFrameId: frame.callFrameId
        });
        // V8 的範圍物件可能仍是暫停時的快照。/ A V8 scope object may still show the snapshot taken on pause.
        if (!paused.changes.has(objectId)) {
            paused.changes.set(objectId, new Map());
        }
        paused.changes.get(objectId).set(name, value);
    } else {
        const reply = await call('Runtime.callFunctionOn', {
            objectId, arguments: [{ value: name }, argument(value)],
            functionDeclaration: 'function (key, value) { "use strict"; this[key] = value; }'
        });
        if (reply.exceptionDetails) {
            throw new DebugError('readonly');
        }
    }
    return describe(value, frame, name);
}

async function setBreakpoints(args) {
    const file = localFile(args.source.path);
    if (!file) {
        return { breakpoints: args.breakpoints.map(() => ({ verified: false })) };
    }
    for (const [id, previous] of breakpoints) {
        if (previous.file === file) {
            await call('Debugger.removeBreakpoint', { breakpointId: id });
            breakpoints.delete(id);
        }
    }
    const urlRegex = '^' + sourceURL(file).replace(/[.*+?^{}$()|[\]\\]/g, '\\$&') + '(?:[?#].*)?$';
    const results = [];
    for (const point of args.breakpoints) {
        const { breakpointId } = await call('Debugger.setBreakpointByUrl', {
            urlRegex, lineNumber: point.line - 1, condition: point.condition || ''
        });
        breakpoints.set(breakpointId, { ...point, file, hits: 0 });
        results.push({ verified: true, line: point.line });
    }
    return { breakpoints: results };
}

function matchesHit(point) {
    const test = /^\s*(>=|>|<=|<|==|=|%)?\s*(\d+)\s*$/.exec(point.hitCondition);
    if (!test) {
        return true;
    }
    const expected = Number(test[2]);
    const hits = ++point.hits;
    switch (test[1]) {
    case '>': return hits > expected;
    case '>=': return hits >= expected;
    case '<': return hits < expected;
    case '<=': return hits <= expected;
    case '%': return hits % expected === 0;
    default: return hits === expected;
    }
}

async function shouldPause(ids, frame) {
    for (const id of ids) {
        const point = breakpoints.get(id);
        if (!point) {
            return true;
        }
        if (!matchesHit(point)) {
            continue;
        }
        if (!point.logMessage) {
            return true;
        }
        let message = point.logMessage;
        for (const [pattern, expression] of message.matchAll(/\{([^{}]+)\}/g)) {
            const value = await evaluate(frame, expression).then(display, () => '?');
            message = message.replace(pattern, () => value);
        }
        output(message + '\n', 'console');
    }
    return false;
}

async function stopAt(params) {
    const frames = new Map();
    for (const frame of params.callFrames) {
        const file = scripts.get(frame.location.scriptId) || sourcePath(frame.url);
        if (file) {
            frames.set(++nextHandle, { ...frame, file });
        }
    }
    const top = frames.values().next().value;
    const hits = params.hitBreakpoints || [];
    const skipEntry = entry && !hits.length && params.reason === 'Break on start';
    entry = false;
    if (!top || skipEntry || (hits.length && !await shouldPause(hits, top))) {
        await call('Debugger.resume');
        return;
    }
    paused = { frames, references: new Map(), changes: new Map() };
    const reason = hits.length ? 'breakpoint' : params.reason === 'exception' ? 'exception' : 'step';
    event('stopped', { reason, threadId, allThreadsStopped: true });
}

async function notification(method, params) {
    switch (method) {
    case 'Debugger.scriptParsed': {
        const file = sourcePath(params.url);
        if (file) {
            scripts.set(params.scriptId, file);
        }
        break;
    }
    case 'Debugger.paused':
        if (configured) {
            await stopAt(params);
        } else {
            earlyPause = params;
        }
        break;
    case 'Debugger.resumed':
        if (paused) {
            paused = undefined;
            event('continued', { threadId, allThreadsContinued: true });
            await call('Runtime.releaseObjectGroup', { objectGroup: group });
        }
        break;
    case 'Runtime.consoleAPICalled':
        if (!child) {
            const data = params.args.map(arg => arg.type === 'string' ? arg.value : display(arg));
            output(data.join(' ') + '\n', params.type === 'error' ? 'stderr' : 'stdout');
        }
        break;
    case 'Page.frameNavigated':
        if (!params.frame.parentId && !pageAllowed(params.frame.url)) {
            event('terminated');
            shutdown();
        }
        break;
    }
}

function stackTrace(args) {
    const stackFrames = [];
    for (const [id, frame] of paused.frames) {
        stackFrames.push({
            id, name: frame.functionName || '(anonymous)', source: { path: frame.file },
            line: frame.location.lineNumber + 1, column: frame.location.columnNumber + 1
        });
    }
    const first = args.startFrame ?? 0;
    return { stackFrames: stackFrames.slice(first, first + (args.levels || stackFrames.length)) };
}

async function configure() {
    configured = true;
    if (earlyPause) {
        const params = earlyPause;
        earlyPause = undefined;
        await stopAt(params);
    } else if (child) {
        await call('Runtime.runIfWaitingForDebugger');
    }
}

const actions = {
    next: 'Debugger.stepOver',
    stepIn: 'Debugger.stepInto',
    stepOut: 'Debugger.stepOut',
    continue: 'Debugger.resume',
    pause: 'Debugger.pause'
};

async function handle(command, args) {
    if (Object.hasOwn(actions, command)) {
        return call(actions[command]);
    }
    const frame = paused?.frames.get(args.frameId);
    const parent = paused?.references.get(args.variablesReference);
    switch (command) {
    case 'initialize':
        if (typeof WebSocket !== 'function') {
            throw new DebugError('runtime');
        }
        return {
            supportsConfigurationDoneRequest: true, supportsSetVariable: true,
            supportsConditionalBreakpoints: true, supportsHitConditionalBreakpoints: true,
            supportsLogPoints: true
        };
    case 'launch':
    case 'attach':
        return start(command, args);
    case 'configurationDone':
        return configure();
    case 'setBreakpoints':
        return setBreakpoints(args);
    case 'setExceptionBreakpoints': {
        const filters = args.filters;
        const state = filters.includes('raised') ? 'all' : filters.includes('uncaught') ? 'uncaught' : 'none';
        return call('Debugger.setPauseOnExceptions', { state });
    }
    case 'threads':
        return { threads: [{ id: threadId, name: child ? 'Node.js' : 'Chrome' }] };
    case 'stackTrace':
        return stackTrace(args);
    case 'scopes':
        return { scopes: scopes(frame) };
    case 'variables':
        return variables(parent);
    case 'jeditor/typeSource':
        return typeSource(parent);
    case 'setVariable':
        return assign(parent, args.name, args.value);
    case 'evaluate': {
        if (args.frameId !== undefined && !frame) {
            throw new DebugError('closed');
        }
        const remote = await evaluate(frame, args.expression);
        const result = paused ? describe(remote, frame, args.expression) : { value: display(remote) };
        return { ...result, result: result.value };
    }
    case 'stepInTargets':
        return { targets: [] };
    default:
        throw new DebugError('request');
    }
}

async function request({ seq, command, arguments: args = {} }) {
    const reply = { type: 'response', request_seq: seq, command };
    if (command === 'disconnect') {
        if (configured && !child && socket?.readyState === WebSocket.OPEN) {
            if (paused) {
                await call('Debugger.resume').catch(() => {});
            }
            await call('Debugger.disable').catch(() => {});
        }
        send({ ...reply, success: true });
        shutdown();
        return;
    }
    if (closing) {
        return;
    }
    try {
        const body = await handle(command, args);
        send({ ...reply, success: true, body });
    } catch (error) {
        if (!closing) {
            send({ ...reply, success: false, message: error instanceof DebugError ? error.message : 'request' });
        }
    }
}

let buffer = Buffer.alloc(0);
let queue = Promise.resolve();
process.stdin.on('data', chunk => {
    buffer = Buffer.concat([buffer, chunk]);
    while (buffer.length) {
        const boundary = buffer.indexOf('\r\n\r\n');
        if (boundary < 0) {
            if (buffer.length > maxDisplay) {
                shutdown();
            }
            return;
        }
        const header = /^Content-Length:\s*(\d+)$/i.exec(buffer.toString('ascii', 0, boundary));
        if (!header || Number(header[1]) > maxMessage) {
            shutdown();
            return;
        }
        const end = boundary + 4 + Number(header[1]);
        if (buffer.length < end) {
            return;
        }
        try {
            const packet = JSON.parse(buffer.toString('utf8', boundary + 4, end));
            buffer = buffer.subarray(end);
            // 停止不用等使用者運算式或連線逾時。/ Stop must not wait for a pending expression or connection.
            if (packet.command === 'disconnect') {
                request(packet).catch(shutdown);
            } else {
                queue = queue.then(() => request(packet)).catch(shutdown);
            }
        } catch {
            shutdown();
            return;
        }
    }
});
