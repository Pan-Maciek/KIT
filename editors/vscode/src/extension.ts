import { execFile } from "node:child_process";
import { homedir } from "node:os";
import { basename, dirname, isAbsolute, resolve, sep } from "node:path";
import { promisify } from "node:util";
import * as vscode from "vscode";
import { LanguageClient, State, TransportKind } from "vscode-languageclient/node";
import { registerTasks } from "./tasks";
import { directoryOfTarget, registerTestExplorer, resolveTargetForUri, runKit, runTestsForUri } from "./testExplorer";

const probe = promisify(execFile);
let current: LanguageClient | undefined;
let queued = Promise.resolve();
let deactivating = false;
const terminals = new Map<string, vscode.Terminal>();
let documentation: vscode.OutputChannel | undefined;
let statusItem: vscode.StatusBarItem | undefined;
/** `kit --version` of the server that is running, or last started. */
let kitVersion = "";

type ServerState = "starting" | "ready" | "stopped";

/** The status bar item shows the server's state and `kit --version`; clicking it restarts the server. */
function setStatus(state: ServerState): void {
    if (!statusItem) {
        return;
    }
    const version = kitVersion.replace(/^kit\s+/i, "");
    const label = version ? `Kit ${version}` : "Kit";
    switch (state) {
        case "starting":
            statusItem.text = `$(sync~spin) ${label}`;
            statusItem.tooltip = "Kit language server: starting. Click to restart.";
            break;
        case "ready":
            statusItem.text = `$(check) ${label}`;
            statusItem.tooltip = `Kit language server: ready (${kitVersion || "unknown version"}). Click to restart.`;
            break;
        case "stopped":
            statusItem.text = `$(error) ${label}`;
            statusItem.tooltip = "Kit language server: stopped. Click to restart.";
            break;
    }
}

function kitCommand(): string {
    const configured = vscode.workspace.getConfiguration("kit").get<string>("path", "kit");
    if (configured === "~" || /^~[/\\]/.test(configured)) {
        return resolve(homedir(), configured.slice(2));
    }
    if (isAbsolute(configured) || !/[/\\]/.test(configured)) {
        return configured;
    }
    const root = vscode.workspace.workspaceFolders?.[0];
    if (!root) {
        throw new Error("Open a workspace folder to use a relative kit.path.");
    }
    return resolve(root.uri.fsPath, configured);
}

async function isValidCommand(command: string): Promise<boolean> {
    try {
        await probe(command, ["--version"], { timeout: 5000, windowsHide: true });
        return true;
    } catch {
        return false;
    }
}

async function stopClient(): Promise<void> {
    const previous = current;
    current = undefined;
    if (previous) {
        await previous.dispose();
    }
}

async function restartClient(): Promise<void> {
    await stopClient();
    if (deactivating) {
        return;
    }

    setStatus("starting");
    try {
        const command = kitCommand();
        const probed = await probe(command, ["--version"], { timeout: 5000, windowsHide: true });
        kitVersion = String(probed.stdout).trim().split(/\r?\n/)[0] ?? "";
        setStatus("starting");
        if (deactivating) {
            return;
        }

        // The server registers the `.kit` and `kit.toml` file watchers it needs itself.
        const client = new LanguageClient(
            "kit",
            "Kit Language Server",
            { command, args: ["lsp"], transport: TransportKind.stdio },
            {
                documentSelector: [
                    { scheme: "file", language: "kit" },
                    { scheme: "untitled", language: "kit" },
                ],
                initializationFailedHandler: () => false,
            },
        );
        current = client;
        client.onDidChangeState((event) => {
            // A client that was replaced or disposed no longer speaks for the server.
            if (current !== client) {
                return;
            }
            setStatus(event.newState === State.Running ? "ready" : event.newState === State.Starting ? "starting" : "stopped");
        });
        await client.start();
    } catch (error) {
        setStatus("stopped");
        await stopClient().catch(console.error);
        if (!deactivating) {
            const detail = error instanceof Error ? error.message : String(error);
            void vscode.window.showErrorMessage(
                `Could not start the Kit language server. Install Kit with LSP support and check kit.path. ${detail}`,
                "Open Settings",
            ).then((action) => {
                if (action === "Open Settings") {
                    return vscode.commands.executeCommand("workbench.action.openSettings", "kit.path");
                }
            });
        }
    }
}

function queueRestart(): Promise<void> {
    queued = queued.then(restartClient).catch(console.error);
    return queued;
}

/** The file a command is about: its argument (CodeLens passes a URI string) or the active editor. */
function commandUri(argument?: string | vscode.Uri): vscode.Uri | undefined {
    let uri: vscode.Uri | undefined;
    if (typeof argument === "string") {
        // Two characters at least, so that a Windows drive letter is not taken for a scheme.
        uri = /^[a-z][a-z0-9+.-]+:/i.test(argument) ? vscode.Uri.parse(argument) : vscode.Uri.file(argument);
    } else {
        uri = argument ?? vscode.window.activeTextEditor?.document.uri;
    }
    if (uri?.scheme !== "file" || !(uri.fsPath.endsWith(".kit") || basename(uri.fsPath) === "kit.toml")) {
        void vscode.window.showWarningMessage("Open a saved Kit source file first.");
        return undefined;
    }
    return uri;
}

/** kit reads from disk, so unsaved edits to the target's sources are written first. */
async function saveSources(target: string): Promise<void> {
    for (const document of vscode.workspace.textDocuments) {
        const path = document.uri.fsPath;
        const inside = path === target || path.startsWith(target + sep);
        const source = path.endsWith(".kit") || basename(path) === "kit.toml";
        if (document.isDirty && document.uri.scheme === "file" && inside && source) {
            await document.save();
        }
    }
}

function quoteArgument(argument: string, shell: string): string {
    if (shell === "cmd") {
        return /^[\w.\\/:=-]+$/.test(argument) ? argument : `"${argument.replace(/"/g, '""')}"`;
    }
    if (shell === "pwsh" || shell === "powershell") {
        return /^[\w.\\/:=-]+$/.test(argument) ? argument : `'${argument.replace(/'/g, "''")}'`;
    }
    return /^[\w./:=@+-]+$/.test(argument) ? argument : `'${argument.replace(/'/g, "'\\''")}'`;
}

function runInTerminal(target: string, args: string[]): void {
    const command = [kitCommand(), ...args];
    // A newline in a file name would end the command line early.
    if (command.some((part) => /[\x00-\x1f\x7f]/.test(part))) {
        throw new Error("Cannot run a path containing control characters in the terminal.");
    }
    const shell = basename(vscode.env.shell.replace(/\\/g, "/")).toLowerCase().replace(/\.exe$/, "");
    let line = command.map((part) => quoteArgument(part, shell)).join(" ");
    if ((shell === "pwsh" || shell === "powershell") && line.startsWith("'")) {
        line = `& ${line}`;
    }

    const folder = vscode.workspace.getWorkspaceFolder(vscode.Uri.file(target));
    const cwd = folder?.uri.fsPath ?? directoryOfTarget(target);
    let terminal = terminals.get(cwd);
    if (!terminal || terminal.exitStatus !== undefined) {
        terminal = vscode.window.createTerminal({ name: "Kit", cwd });
        terminals.set(cwd, terminal);
    }
    terminal.show(true);
    terminal.sendText(line);
}

async function runFile(argument?: string | vscode.Uri, entryName?: string): Promise<void> {
    const uri = commandUri(argument);
    if (!uri) {
        return;
    }
    const target = resolveTargetForUri(uri);
    await saveSources(target);
    const entry = entryName && entryName !== "main" ? ["--entry", entryName] : [];
    runInTerminal(target, ["run", target, ...entry]);
}

async function runTest(argument?: string | vscode.Uri, testName?: string): Promise<void> {
    const uri = commandUri(argument);
    if (!uri) {
        return;
    }
    const target = resolveTargetForUri(uri);
    await saveSources(target);
    try {
        // Running through the Test Explorer marks the results in the editor.
        await runTestsForUri(uri, testName);
    } catch (error) {
        console.warn(error);
        const filter = testName ? ["--filter", testName] : [];
        runInTerminal(target, ["test", target, ...filter]);
    }
}

async function formatFix(): Promise<void> {
    const document = vscode.window.activeTextEditor?.document;
    if (!document || document.languageId !== "kit" || document.uri.scheme !== "file") {
        void vscode.window.showWarningMessage("Open a saved Kit source file first.");
        return;
    }
    if (document.isDirty && !(await document.save())) {
        return;
    }
    const file = document.uri.fsPath;
    const result = await runKit(kitCommand(), ["fmt", "--fix", file], dirname(file), undefined, 60_000);
    if (!result.ok) {
        void vscode.window.showErrorMessage(`kit fmt --fix failed. ${result.failure ?? result.stderr.trim()}`);
    }
}

async function showDoc(): Promise<void> {
    const editor = vscode.window.activeTextEditor;
    const document = editor?.document.languageId === "kit" ? editor.document : undefined;
    let query: string | undefined;
    if (editor && document) {
        const range = document.getWordRangeAtPosition(editor.selection.active);
        query = range && document.getText(range);
    }
    query ||= (await vscode.window.showInputBox({ prompt: "Kit symbol to document", placeHolder: "std.List.map" }))?.trim();
    if (!query) {
        return;
    }

    const uri = document?.uri.scheme === "file" ? document.uri : vscode.workspace.workspaceFolders?.[0]?.uri;
    const target = uri && resolveTargetForUri(uri);
    const cwd = target ? directoryOfTarget(target) : homedir();
    const command = kitCommand();
    let result = await runKit(command, ["doc", ...(target ? ["--path", target] : []), query], cwd, undefined, 60_000);
    if (!result.ok && target) {
        result = await runKit(command, ["doc", query], cwd, undefined, 60_000);
    }

    documentation ??= vscode.window.createOutputChannel("Kit Documentation");
    documentation.clear();
    documentation.appendLine(`kit doc ${query}`);
    documentation.appendLine("");
    documentation.append(result.ok ? result.stdout : (result.failure ?? (result.stderr || result.stdout)));
    documentation.show(true);
}

function registerCommand<A extends unknown[]>(
    context: vscode.ExtensionContext,
    name: string,
    handler: (...args: A) => Promise<void>,
): void {
    context.subscriptions.push(vscode.commands.registerCommand(name, async (...args: A) => {
        try {
            await handler(...args);
        } catch (error) {
            const detail = error instanceof Error ? error.message : String(error);
            void vscode.window.showErrorMessage(`Kit: ${detail}`);
        }
    }));
}

export function activate(context: vscode.ExtensionContext): Promise<void> {
    deactivating = false;
    statusItem = vscode.window.createStatusBarItem("kit.server", vscode.StatusBarAlignment.Right, 0);
    statusItem.name = "Kit Language Server";
    statusItem.command = "kit.restartServer";
    statusItem.show();
    setStatus("starting");
    context.subscriptions.push(new vscode.Disposable(() => {
        statusItem?.dispose();
        statusItem = undefined;
    }));
    context.subscriptions.push(vscode.workspace.onDidChangeConfiguration((event) => {
        if (event.affectsConfiguration("kit.path")) {
            void queueRestart();
        }
    }));
    registerCommand(context, "kit.runFile", runFile);
    registerCommand(context, "kit.runTest", runTest);
    registerCommand(context, "kit.restartServer", queueRestart);
    registerCommand(context, "kit.formatFix", formatFix);
    registerCommand(context, "kit.showDoc", showDoc);
    context.subscriptions.push(
        vscode.window.onDidCloseTerminal((closed) => {
            for (const [cwd, terminal] of terminals) {
                if (terminal === closed) {
                    terminals.delete(cwd);
                }
            }
        }),
        new vscode.Disposable(() => documentation?.dispose()),
    );
    registerTasks(context, kitCommand);
    registerTestExplorer(context, kitCommand, isValidCommand);
    return queueRestart();
}

export async function deactivate(): Promise<void> {
    deactivating = true;
    await queued;
    await stopClient();
}
