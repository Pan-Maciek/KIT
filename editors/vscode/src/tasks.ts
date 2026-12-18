import { dirname, relative, resolve } from "node:path";
import * as vscode from "vscode";
import { directoryOfTarget, excludedGlob } from "./testExplorer";

interface KitTaskDefinition extends vscode.TaskDefinition {
    command: string;
    target?: string;
    args?: string[];
}

/** The ready-made tasks, as `[command, extra arguments]`. */
const standardTasks: ReadonlyArray<readonly [string, readonly string[]]> = [
    ["build", []],
    ["run", []],
    ["test", []],
    ["check", []],
    ["fmt", ["--check"]],
];

export class KitTaskProvider implements vscode.TaskProvider {
    static readonly type = "kit";

    constructor(private readonly resolveCommand: () => string) {}

    async provideTasks(): Promise<vscode.Task[]> {
        const tasks: vscode.Task[] = [];
        for (const folder of vscode.workspace.workspaceFolders ?? []) {
            if (folder.uri.scheme !== "file") {
                continue;
            }
            const manifests = await vscode.workspace.findFiles(
                new vscode.RelativePattern(folder, "**/kit.toml"),
                excludedGlob,
                50,
            );
            const projects = manifests.map((uri) => relative(folder.uri.fsPath, dirname(uri.fsPath)) || ".");
            let loose = false;
            if (projects.length === 0) {
                const sources = await vscode.workspace.findFiles(
                    new vscode.RelativePattern(folder, "**/*.kit"),
                    excludedGlob,
                    1,
                );
                loose = sources.length > 0;
            }

            // Without a project the tasks work on the file in the active editor.
            const targets = loose ? ["${file}"] : projects.sort();
            for (const project of targets) {
                for (const [command, args] of standardTasks) {
                    // Formatting a check of a whole folder needs no active file.
                    const target = loose && command === "fmt" ? "." : project;
                    const definition: KitTaskDefinition = { type: KitTaskProvider.type, command, target };
                    if (args.length > 0) {
                        definition.args = [...args];
                    }
                    const label = [command, ...args].join(" ");
                    const suffix = target === "." || target === "${file}" ? "" : ` (${target})`;
                    const task = this.createTask(folder, definition, label + suffix);
                    if (task) {
                        tasks.push(task);
                    }
                }
            }
        }
        return tasks;
    }

    resolveTask(task: vscode.Task): vscode.Task | undefined {
        const definition = task.definition as KitTaskDefinition;
        const scope = task.scope;
        const folder = typeof scope === "object" ? scope : vscode.workspace.workspaceFolders?.[0];
        if (!folder || typeof definition.command !== "string") {
            return undefined;
        }
        // VS Code requires the resolved task to keep the very same definition object.
        return this.createTask(folder, definition, task.name);
    }

    private createTask(
        folder: vscode.WorkspaceFolder,
        definition: KitTaskDefinition,
        name: string,
    ): vscode.Task | undefined {
        let executable: string;
        try {
            executable = this.resolveCommand();
        } catch {
            return undefined;
        }

        const root = folder.uri.fsPath;
        const extra = definition.args ?? [];
        // Variables such as ${file} are substituted by VS Code. Absolute targets make
        // kit print absolute paths, which the problem matcher can always open.
        const absolute = (path: string): string => (path.includes("${") ? path : resolve(root, path));
        let cwd = root;
        let args: string[];
        if (definition.command === "doc") {
            const path = definition.target ? ["--path", absolute(definition.target)] : [];
            args = ["doc", ...path, ...extra];
        } else {
            const target = absolute(definition.target ?? ".");
            if (!target.includes("${")) {
                cwd = directoryOfTarget(target);
            }
            args = [definition.command, target, ...extra];
            // A lone file has no module name to call the executable after.
            const isFile = target === "${file}" || target.endsWith(".kit");
            if (definition.command === "build" && isFile && !extra.includes("-o")) {
                const output =
                    target === "${file}" ? "${fileDirname}/${fileBasenameNoExtension}" : target.slice(0, -4);
                args.push("-o", output);
            }
        }

        const task = new vscode.Task(
            definition,
            folder,
            name,
            KitTaskProvider.type,
            new vscode.ProcessExecution(executable, args, { cwd }),
            ["$kit"],
        );
        if (definition.command === "build" || definition.command === "check") {
            task.group = vscode.TaskGroup.Build;
        } else if (definition.command === "test") {
            task.group = vscode.TaskGroup.Test;
        }
        return task;
    }
}

export function registerTasks(context: vscode.ExtensionContext, resolveCommand: () => string): void {
    context.subscriptions.push(
        vscode.tasks.registerTaskProvider(KitTaskProvider.type, new KitTaskProvider(resolveCommand)),
    );
}
