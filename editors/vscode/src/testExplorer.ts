import { execFile } from "node:child_process";
import { existsSync, statSync } from "node:fs";
import { basename, dirname, join, relative, resolve, sep } from "node:path";
import * as vscode from "vscode";

/** Directories that never hold sources worth listing. */
export const excludedGlob = "**/{build*,node_modules,.git,target,stage}/**";
const excludedDirectory = /^(build.*|node_modules|\.git|target|stage)$/;
const testAnnotation = /@Test\b/;

export interface KitOutput {
    /** True when the process ran and exited with status 0. */
    ok: boolean;
    stdout: string;
    stderr: string;
    /** Why the process did not produce an exit status (not found, killed, ...). */
    failure?: string;
}

/** Runs kit and captures its output. A non-zero exit is a result, not an exception. */
export function runKit(
    command: string,
    args: string[],
    cwd: string,
    token?: vscode.CancellationToken,
    timeout = 0,
): Promise<KitOutput> {
    return new Promise((done) => {
        let cancellation: vscode.Disposable | undefined;
        try {
            const child = execFile(
                command,
                args,
                { cwd, timeout, windowsHide: true, encoding: "utf8", maxBuffer: 32 * 1024 * 1024 },
                (error, stdout, stderr) => {
                    cancellation?.dispose();
                    const exited = !error || typeof error.code === "number";
                    done({ ok: !error, stdout, stderr, failure: exited ? undefined : error?.message });
                },
            );
            cancellation = token?.onCancellationRequested(() => child.kill());
            if (token?.isCancellationRequested) {
                child.kill();
            }
        } catch (error) {
            done({ ok: false, stdout: "", stderr: "", failure: error instanceof Error ? error.message : String(error) });
        }
    });
}

/**
 * The argument kit should get for `uri`: the nearest directory holding a kit.toml,
 * or the file itself when it belongs to no project.
 */
export function resolveTargetForUri(uri: vscode.Uri): string {
    const path = uri.fsPath;
    if (basename(path) === "kit.toml") {
        return dirname(path);
    }
    if (existsSync(join(path, "kit.toml"))) {
        return path;
    }
    let directory = dirname(path);
    for (;;) {
        if (existsSync(join(directory, "kit.toml"))) {
            return directory;
        }
        const parent = dirname(directory);
        if (parent === directory) {
            return path;
        }
        directory = parent;
    }
}

/** The working directory to run kit in for a target returned by `resolveTargetForUri`. */
export function directoryOfTarget(target: string): string {
    try {
        return statSync(target).isDirectory() ? target : dirname(target);
    } catch {
        return dirname(target);
    }
}

interface ReportedTest {
    name: string;
    file: string;
    line: number;
    col: number;
    status?: "pass" | "fail";
    message?: string;
}

interface Report {
    tests: ReportedTest[];
    error?: string;
}

/** Finds the JSON report in stdout. Whatever the tests printed comes before it. */
function parseReport(stdout: string): { report: Report; output: string } | undefined {
    for (let at = stdout.indexOf("{\""); at >= 0; at = stdout.indexOf("{\"", at + 1)) {
        try {
            const report = JSON.parse(stdout.slice(at)) as Report;
            if (Array.isArray(report.tests)) {
                return { report, output: stdout.slice(0, at) };
            }
        } catch {
            // Not the start of the report.
        }
    }
    return undefined;
}

function describeFailure(result: KitOutput): string {
    return result.failure ?? (result.stderr.trim() || result.stdout.trim() || "kit printed no test report.");
}

function terminalText(text: string): string {
    return text.replace(/\r?\n/g, "\r\n");
}

interface ItemData {
    target: string;
    /** Set on test items only; project and file items group them. */
    test?: { name: string; file: string };
}

class TestExplorer implements vscode.Disposable {
    private readonly controller = vscode.tests.createTestController("kitTests", "Kit Tests");
    private readonly profile: vscode.TestRunProfile;
    /** Same tests, run with `kit test --gc-stress` (collect at every allocation). */
    private readonly stressProfile: vscode.TestRunProfile;
    private readonly data = new WeakMap<vscode.TestItem, ItemData>();
    private readonly disposables: vscode.Disposable[] = [];
    private readonly changed = new Map<string, vscode.Uri>();
    private fullRefresh = false;
    private timer: NodeJS.Timeout | undefined;
    private queue: Promise<void> = Promise.resolve();

    constructor(
        private readonly resolveCommand: () => string,
        private readonly isValidCommand: (command: string) => Promise<boolean>,
    ) {
        this.profile = this.controller.createRunProfile(
            "Run",
            vscode.TestRunProfileKind.Run,
            (request, token) => this.run(request, token),
            true,
        );
        this.stressProfile = this.controller.createRunProfile(
            "Run with GC stress",
            vscode.TestRunProfileKind.Run,
            (request, token) => this.run(request, token),
            false,
        );
        this.controller.refreshHandler = (token) => this.enqueue(() => this.discover(token));
        this.controller.resolveHandler = (item) => {
            // Items arrive with their children, so only the initial request has work to do.
            if (!item && this.controller.items.size === 0) {
                return this.enqueue(() => this.discover());
            }
            return undefined;
        };

        const sources = vscode.workspace.createFileSystemWatcher("**/*.kit");
        const manifests = vscode.workspace.createFileSystemWatcher("**/kit.toml");
        this.disposables.push(
            this.controller,
            sources,
            manifests,
            sources.onDidCreate((uri) => this.schedule(uri)),
            sources.onDidChange((uri) => this.schedule(uri)),
            sources.onDidDelete((uri) => this.schedule(uri)),
            // A manifest appearing or disappearing moves files between targets.
            manifests.onDidCreate((uri) => this.schedule(uri, true)),
            manifests.onDidChange((uri) => this.schedule(uri)),
            manifests.onDidDelete((uri) => this.schedule(uri, true)),
            vscode.workspace.onDidChangeWorkspaceFolders(() => this.refresh()),
        );
    }

    dispose(): void {
        clearTimeout(this.timer);
        for (const disposable of this.disposables) {
            disposable.dispose();
        }
    }

    /** Re-discovers every target after a short delay. */
    refresh(): void {
        this.fullRefresh = true;
        this.arm();
    }

    async runUri(uri: vscode.Uri, testName?: string): Promise<void> {
        const target = resolveTargetForUri(uri);
        const select = (): vscode.TestItem[] => {
            const root = this.controller.items.get(target);
            if (!root) {
                return [];
            }
            return testName === undefined ? [root] : this.leaves(root).filter((item) => item.label === testName);
        };
        let include = select();
        if (include.length === 0) {
            await this.enqueue(() => this.refreshTarget(target));
            include = select();
        }
        if (include.length === 0) {
            throw new Error(`No test ${testName ?? ""} found in ${target}.`);
        }
        const source = new vscode.CancellationTokenSource();
        try {
            await this.run(new vscode.TestRunRequest(include, undefined, this.profile), source.token);
        } finally {
            source.dispose();
        }
    }

    private enqueue(job: () => Promise<void>): Promise<void> {
        const next = this.queue.then(job);
        this.queue = next.catch(console.error);
        return this.queue;
    }

    private schedule(uri: vscode.Uri, full = false): void {
        const folder = vscode.workspace.getWorkspaceFolder(uri);
        if (!folder || relative(folder.uri.fsPath, uri.fsPath).split(sep).slice(0, -1).some((part) => excludedDirectory.test(part))) {
            return;
        }
        this.fullRefresh ||= full;
        this.changed.set(uri.fsPath, uri);
        this.arm();
    }

    private arm(): void {
        clearTimeout(this.timer);
        this.timer = setTimeout(() => {
            const full = this.fullRefresh;
            const changed = [...this.changed.values()];
            this.fullRefresh = false;
            this.changed.clear();
            void this.enqueue(() => (full ? this.discover() : this.update(changed)));
        }, 750);
    }

    private async update(changed: vscode.Uri[]): Promise<void> {
        const targets = new Set<string>();
        for (const uri of changed) {
            const target = resolveTargetForUri(uri);
            if (!existsSync(target)) {
                this.controller.items.delete(target);
            } else if (this.controller.items.get(target) || (await this.hasTests(uri))) {
                targets.add(target);
            }
        }
        for (const target of targets) {
            await this.refreshTarget(target);
        }
    }

    private async hasTests(uri: vscode.Uri): Promise<boolean> {
        if (!uri.fsPath.endsWith(".kit")) {
            return false;
        }
        try {
            const bytes = await vscode.workspace.fs.readFile(uri);
            return testAnnotation.test(Buffer.from(bytes).toString("utf8"));
        } catch {
            return false;
        }
    }

    /** Lists the projects and standalone files that contain `@Test`, compiling nothing else. */
    private async discover(token?: vscode.CancellationToken): Promise<void> {
        const targets = new Set<string>();
        for (const uri of await vscode.workspace.findFiles("**/*.kit", excludedGlob, undefined, token)) {
            if (uri.scheme !== "file") {
                continue;
            }
            const target = resolveTargetForUri(uri);
            if (!targets.has(target) && (await this.hasTests(uri))) {
                targets.add(target);
            }
        }
        if (token?.isCancellationRequested) {
            return;
        }
        const stale: string[] = [];
        this.controller.items.forEach((item) => {
            if (!targets.has(item.id)) {
                stale.push(item.id);
            }
        });
        for (const id of stale) {
            this.controller.items.delete(id);
        }
        for (const target of [...targets].sort()) {
            if (token?.isCancellationRequested) {
                return;
            }
            await this.refreshTarget(target, token);
        }
    }

    private async refreshTarget(target: string, token?: vscode.CancellationToken): Promise<void> {
        let command: string;
        try {
            command = this.resolveCommand();
        } catch {
            return;
        }
        if (!(await this.isValidCommand(command))) {
            this.controller.items.delete(target);
            return;
        }
        const cwd = directoryOfTarget(target);
        const result = await runKit(command, ["test", "--list", "--json", target], cwd, token, 60_000);
        if (token?.isCancellationRequested) {
            return;
        }
        const report = parseReport(result.stdout)?.report;
        if (!report || report.error !== undefined) {
            // Keep the last good tree while the sources do not compile.
            const root = this.root(target);
            root.error = report?.error ?? describeFailure(result);
            return;
        }
        if (report.tests.length === 0) {
            this.controller.items.delete(target);
            return;
        }
        this.populate(this.root(target), target, cwd, report.tests);
    }

    private root(target: string): vscode.TestItem {
        const existing = this.controller.items.get(target);
        if (existing) {
            return existing;
        }
        const isFile = target.endsWith(".kit") && directoryOfTarget(target) !== target;
        const uri = vscode.Uri.file(isFile ? target : join(target, "kit.toml"));
        const item = this.controller.createTestItem(target, basename(target), uri);
        const parent = vscode.workspace.asRelativePath(dirname(target));
        if (vscode.workspace.getWorkspaceFolder(vscode.Uri.file(dirname(target)))) {
            item.description = parent;
        }
        item.range = new vscode.Range(0, 0, 0, 0);
        this.data.set(item, { target });
        this.controller.items.add(item);
        return item;
    }

    private populate(root: vscode.TestItem, target: string, cwd: string, tests: ReportedTest[]): void {
        root.error = undefined;
        const files = new Map<string, ReportedTest[]>();
        for (const test of tests) {
            const file = resolve(cwd, test.file);
            const inFile = files.get(file);
            if (inFile) {
                inFile.push(test);
            } else {
                files.set(file, [test]);
            }
        }

        const testItems = (parent: vscode.TestItem, file: string, inFile: ReportedTest[]): vscode.TestItem[] =>
            inFile.map((test) => {
                const id = `${file}::${test.name}`;
                const item = parent.children.get(id) ?? this.controller.createTestItem(id, test.name, vscode.Uri.file(file));
                const start = new vscode.Position(Math.max(0, test.line - 1), Math.max(0, test.col - 1));
                item.range = new vscode.Range(start, start);
                this.data.set(item, { target, test: { name: test.name, file } });
                return item;
            });

        // A standalone file is its own group.
        if (target.endsWith(".kit") && files.size === 1 && files.has(resolve(target))) {
            root.children.replace(testItems(root, resolve(target), files.get(resolve(target)) ?? []));
            return;
        }

        const groups: vscode.TestItem[] = [];
        for (const [file, inFile] of files) {
            const id = `${target}::${file}`;
            let group = root.children.get(id);
            if (!group) {
                group = this.controller.createTestItem(id, relative(cwd, file), vscode.Uri.file(file));
                group.range = new vscode.Range(0, 0, 0, 0);
                this.data.set(group, { target });
            }
            group.children.replace(testItems(group, file, inFile));
            groups.push(group);
        }
        root.children.replace(groups);
    }

    private leaves(item: vscode.TestItem, excluded?: ReadonlySet<vscode.TestItem>): vscode.TestItem[] {
        if (excluded?.has(item)) {
            return [];
        }
        if (this.data.get(item)?.test) {
            return [item];
        }
        const found: vscode.TestItem[] = [];
        item.children.forEach((child) => found.push(...this.leaves(child, excluded)));
        return found;
    }

    private async run(request: vscode.TestRunRequest, token: vscode.CancellationToken): Promise<void> {
        const run = this.controller.createTestRun(request);
        const cancel = new vscode.CancellationTokenSource();
        const listeners = [token, run.token].map((source) => source.onCancellationRequested(() => cancel.cancel()));
        if (token.isCancellationRequested) {
            cancel.cancel();
        }
        try {
            let include = request.include;
            if (!include) {
                const all: vscode.TestItem[] = [];
                this.controller.items.forEach((item) => all.push(item));
                include = all;
            }
            const excluded = new Set(request.exclude ?? []);
            const targets = new Map<string, Set<vscode.TestItem>>();
            const broken: vscode.TestItem[] = [];
            for (const item of include) {
                const data = this.data.get(item);
                if (!data || excluded.has(item)) {
                    continue;
                }
                const found = this.leaves(item, excluded);
                if (found.length === 0) {
                    if (item.error !== undefined) {
                        broken.push(item);
                    }
                    continue;
                }
                const selected = targets.get(data.target) ?? new Set<vscode.TestItem>();
                for (const leaf of found) {
                    selected.add(leaf);
                    run.enqueued(leaf);
                }
                targets.set(data.target, selected);
            }
            for (const item of broken) {
                const error = item.error;
                run.errored(item, new vscode.TestMessage(typeof error === "string" ? error : (error?.value ?? "")));
            }
            for (const [target, selected] of targets) {
                if (cancel.token.isCancellationRequested) {
                    selected.forEach((item) => run.skipped(item));
                } else {
                    await this.runTarget(run, target, [...selected], cancel.token, request.profile === this.stressProfile);
                }
            }
        } finally {
            for (const listener of listeners) {
                listener.dispose();
            }
            cancel.dispose();
            run.end();
        }
    }

    private async runTarget(
        run: vscode.TestRun,
        target: string,
        items: vscode.TestItem[],
        token: vscode.CancellationToken,
        gcStress = false,
    ): Promise<void> {
        const errorAll = (message: string): void => {
            run.appendOutput(terminalText(`${message}\n`));
            for (const item of items) {
                run.errored(item, new vscode.TestMessage(message));
            }
        };

        let command: string;
        try {
            command = this.resolveCommand();
        } catch (error) {
            errorAll(error instanceof Error ? error.message : String(error));
            return;
        }

        const args = ["test", "--json", target];
        if (gcStress) {
            args.push("--gc-stress");
        }
        const root = this.controller.items.get(target);
        // --filter takes one substring, so larger subsets run everything and report the selection.
        if (items.length === 1 && root && this.leaves(root).length > 1) {
            args.push("--filter", items[0].label);
        }

        items.forEach((item) => run.started(item));
        const cwd = directoryOfTarget(target);
        const result = await runKit(command, args, cwd, token);
        if (token.isCancellationRequested) {
            items.forEach((item) => run.skipped(item));
            return;
        }
        const parsed = parseReport(result.stdout);
        const printed = (parsed ? parsed.output : result.stdout) + result.stderr;
        if (printed) {
            run.appendOutput(terminalText(printed));
        }
        if (!parsed || parsed.report.error !== undefined) {
            errorAll(parsed?.report.error ?? describeFailure(result));
            return;
        }

        const results = new Map(parsed.report.tests.map((test) => [`${resolve(cwd, test.file)}::${test.name}`, test]));
        for (const item of items) {
            const test = this.data.get(item)?.test;
            const reported = test && results.get(`${test.file}::${test.name}`);
            const location = item.uri && item.range ? new vscode.Location(item.uri, item.range) : undefined;
            if (!reported) {
                run.errored(item, new vscode.TestMessage("kit did not report this test. Refresh the test list."));
            } else if (reported.status === "pass") {
                run.appendOutput(`PASS ${item.label}\r\n`, location, item);
                run.passed(item);
            } else {
                const message = new vscode.TestMessage(reported.message ?? "Test failed.");
                message.location = location;
                run.appendOutput(terminalText(`FAIL ${item.label}\n${reported.message ?? ""}\n`), location, item);
                run.failed(item, message);
            }
        }
    }
}

let explorer: TestExplorer | undefined;

export function registerTestExplorer(
    context: vscode.ExtensionContext,
    resolveCommand: () => string,
    isValidCommand: (command: string) => Promise<boolean> = async () => true,
): void {
    const created = new TestExplorer(resolveCommand, isValidCommand);
    explorer = created;
    context.subscriptions.push(
        created,
        new vscode.Disposable(() => {
            explorer = undefined;
        }),
        vscode.workspace.onDidChangeConfiguration((event) => {
            if (event.affectsConfiguration("kit.path")) {
                created.refresh();
            }
        }),
    );
    created.refresh();
}

/**
 * Runs the tests of the target that owns `uri` through the Test Explorer, or only
 * `testName` (as `kit test --list` spells it). Rejects when there is no such test.
 */
export async function runTestsForUri(uri: vscode.Uri, testName?: string): Promise<void> {
    if (!explorer) {
        throw new Error("The Kit Test Explorer is not active.");
    }
    await explorer.runUri(uri, testName);
}
