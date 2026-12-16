import { execFile } from "node:child_process";
import { homedir } from "node:os";
import { isAbsolute, resolve } from "node:path";
import { promisify } from "node:util";
import * as vscode from "vscode";
import { LanguageClient, TransportKind } from "vscode-languageclient/node";

const probe = promisify(execFile);
let current: { client: LanguageClient; watcher: vscode.FileSystemWatcher } | undefined;
let queued = Promise.resolve();
let deactivating = false;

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

async function stopClient(): Promise<void> {
    const previous = current;
    current = undefined;
    if (previous) {
        try {
            await previous.client.dispose();
        } finally {
            previous.watcher.dispose();
        }
    }
}

async function restartClient(): Promise<void> {
    await stopClient();
    if (deactivating) {
        return;
    }

    try {
        const command = kitCommand();
        await probe(command, ["--version"], { timeout: 5000, windowsHide: true });
        if (deactivating) {
            return;
        }

        const watcher = vscode.workspace.createFileSystemWatcher("**/kit.toml");
        const client = new LanguageClient(
            "kit",
            "Kit Language Server",
            { command, args: ["lsp"], transport: TransportKind.stdio },
            {
                documentSelector: [
                    { scheme: "file", language: "kit" },
                    { scheme: "untitled", language: "kit" },
                ],
                synchronize: { fileEvents: watcher },
                initializationFailedHandler: () => false,
            },
        );
        current = { client, watcher };
        await client.start();
    } catch (error) {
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

export function activate(context: vscode.ExtensionContext): Promise<void> {
    deactivating = false;
    context.subscriptions.push(vscode.workspace.onDidChangeConfiguration((event) => {
        if (event.affectsConfiguration("kit.path")) {
            void queueRestart();
        }
    }));
    return queueRestart();
}

export async function deactivate(): Promise<void> {
    deactivating = true;
    await queued;
    await stopClient();
}
