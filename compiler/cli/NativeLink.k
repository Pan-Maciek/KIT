// Native project linking: validates the project's static archives, invokes the
// bundled or host toolchain, attaches the compiler image to the linked child,
// and resumes the private `--resume-native` continuation.

import driver.*

import kit.collection.*
import kit.core.*
import kit.io.*

@Native("kit.rt.spawnProcess")
private external fun rtSpawnProcess(argv: ReadOnlyArray<UByte>, argvLen: Int): Int

@Native("kit.rt.lastIoErrorMessage")
private external fun processErrorMessage(): String

// Exit status, including 128 + signal for a terminated child.
private fun toolSpawnProcess(argv: ArrayList<String>): CompileError!Int {
    val buf = ByteBuffer()
    for (arg in argv) {
        buf.putAll(arg)
        buf.put(0.toUByte())
    }
    val bytes = buf.toImmutableArray()
    val result = rtSpawnProcess(bytes, bytes.size)
    if (result == -1) return CompileError("kit: cannot start '${argv[0]}': " + processErrorMessage(), null)
    if (result == -2) return CompileError("kit: waitpid failed: " + processErrorMessage(), null)
    return result
}

private fun linkError(message: String): CompileError = CompileError("kit: $message", null)

private fun startsWithAscii(bytes: ReadOnlyArray<UByte>, text: String): Boolean {
    if (bytes.size < text.length) return false
    for (i in 0 until text.length) {
        if (bytes[i].toInt() != text.byteAt(i).toInt()) return false
    }
    return true
}

private fun hasArchiveMagic(bytes: ReadOnlyArray<UByte>): Boolean =
    startsWithAscii(bytes, "!<arch>\n") || startsWithAscii(bytes, "!<thin>\n")

private fun absolutePath(path: String): String {
    if (path.startsWith("/")) return path
    val cwd = try? currentDir() ?: ""
    return joinPath(cwd, path)
}

private fun writeWorkspaceFile(path: String, bytes: ReadOnlyArray<UByte>): Boolean {
    try writeFile(path, bytes) catch { else -> return false }
    return true
}

// Preserve the compiler image and its resources. The child uses the ordinary
// build/run/test paths, with the project's symbols available even to precompile.
private fun attachCompiler(exe: String): String? {
    val env = toolGetEnv("KIT_IMAGE")
    if (env != null && !env.isEmpty()) return null
    val image = try readEmbeddedImage(toolSelfExePath()) catch { else -> return ex.message }
    if (image == null) return "no embedded compiler image"
    val runtime = try? readFileBytes(exe) ?: return "cannot append compiler image to temporary executable"
    try writeExecutable(runtime, image, exe) catch {
        else -> return "cannot append compiler image to temporary executable"
    }
    return null
}

private fun linkInWorkspace(
    dir: String,
    tmp: String,
    source: String,
    libs: ArrayList<String>,
    program: ReadOnlyArray<UByte>,
    request: String
): CompileError!Int {
    val symbolsSource = joinPath(tmp, "symbols.c")
    val symbolsObject = joinPath(tmp, "symbols.o")
    val exe = joinPath(tmp, "kit")
    if (!writeWorkspaceFile(symbolsSource, source.toByteArray())) return linkError("cannot write generated binding table")

    val toolchainPath = joinPath(dir, "toolchain")
    var mode = ""
    val modeText = try? readFileText(toolchainPath)
    if (modeText != null) {
        val fields = modeText.splitWhitespace()
        if (!fields.isEmpty()) mode = fields[0]
    }
    if (mode != "llvm" && mode != "host") return linkError("missing or invalid native toolchain configuration: $toolchainPath")
    val llvm = joinPath(dir, "llvm")
    val sys = joinPath(llvm, "sysroot")
    val ccText = toolGetEnv("CC")
    val cxxText = toolGetEnv("CXX")
    val cc = if (ccText != null && !ccText.isEmpty()) ccText else ""
    val cxx = if (cxxText != null && !cxxText.isEmpty()) cxxText else ""
    val bundledCc = mode == "llvm" && cc.isEmpty()
    val bundledLd = mode == "llvm" && cxx.isEmpty()

    val compile = ArrayList<String>()
    if (bundledCc) {
        compile.add("/lib64/ld-linux-x86-64.so.2")
        compile.add("--library-path")
        compile.add(joinPath(llvm, "lib"))
        compile.add(joinPath(llvm, "clang"))
        compile.add("-ffreestanding")
        compile.add("-nostdinc")
        compile.add("-isystem")
        compile.add(joinPath(llvm, "include"))
        compile.add("-fPIC")
    } else {
        compile.add(if (cc.isEmpty()) "cc" else cc)
    }
    compile.add("-I")
    compile.add(dir)
    compile.add("-c")
    compile.add(symbolsSource)
    compile.add("-o")
    compile.add(symbolsObject)
    if (toolHostIsApple()) {
        compile.add("-arch")
        compile.add("x86_64")
    }
    if (try toolSpawnProcess(compile) != 0) {
        return linkError("failed to compile generated native bindings with " +
            (if (bundledCc) joinPath(llvm, "clang") else compile[0]))
    }

    val link = ArrayList<String>()
    val afterProject = ArrayList<String>()
    if (bundledLd) {
        link.add("/lib64/ld-linux-x86-64.so.2")
        link.add("--library-path")
        link.add(joinPath(llvm, "lib"))
        link.add(joinPath(llvm, "ld.lld"))
        for (flag in arrayOf(
            "-pie", "--eh-frame-hdr", "--strip-debug", "-z", "relro", "-z", "now",
            "--dynamic-linker", "/lib64/ld-linux-x86-64.so.2"
        )) link.add(flag)
        val manifest = joinPath(llvm, "link.inputs")
        val inputs = try? readFileText(manifest) ?: return linkError("cannot read $manifest")
        var seenProject = false
        for (input in inputs.lines()) {
            if (input.isEmpty()) continue
            if (input == "@project") {
                if (seenProject) return linkError("duplicate @project in $manifest")
                seenProject = true
                continue
            }
            val arg = if (input.startsWith("-")) input else joinPath(sys, input)
            if (seenProject) afterProject.add(arg) else link.add(arg)
        }
        if (!seenProject) return linkError("missing @project in $manifest")
    } else {
        link.add(if (cxx.isEmpty()) "c++" else cxx)
    }
    link.add("-o")
    link.add(exe)
    link.add(symbolsObject)
    link.add(joinPath(dir, "kitrt.o"))
    link.add(joinPath(dir, "libkitcore.a"))
    link.add(joinPath(dir, "libkitnative.a"))
    link.add(joinPath(dir, "libasmjit.a"))
    for (lib in libs) link.add(lib)
    if (bundledLd) {
        for (arg in afterProject) link.add(arg)
    } else {
        val flagsText = try? readFileText(joinPath(dir, "link.flags"))
        if (flagsText == null) return linkError("cannot read runtime link.flags")
        for (flag in flagsText.lines()) {
            if (!flag.isEmpty()) link.add(flag)
        }
    }
    if (try toolSpawnProcess(link) != 0) {
        return linkError("failed to link project static libraries with " +
            (if (bundledLd) joinPath(llvm, "ld.lld") else link[0]))
    }
    val attachError = attachCompiler(exe)
    if (attachError != null) return linkError(attachError)

    // Keep the compiled image and operation metadata private to this invocation.
    // Neither project sources nor potentially large test lists go through argv.
    val kimgPath = joinPath(tmp, "program.kimg")
    val jsonPath = joinPath(tmp, "request.json")
    if (!writeWorkspaceFile(kimgPath, program) ||
        !writeWorkspaceFile(jsonPath, request.toByteArray())) {
        return linkError("cannot write native project handoff")
    }
    val child = ArrayList<String>()
    child.add(exe)
    child.add("--resume-native")
    child.add(kimgPath)
    child.add(jsonPath)
    return try toolSpawnProcess(child)
}

internal fun runLinkedCompiler(
    source: String,
    archives: ArrayList<String>,
    program: ReadOnlyArray<UByte>,
    request: String
): CompileError!Int {
    val canonicalSelf = try? canonicalPath(toolSelfExePath()) ?: toolSelfExePath()
    val dir = joinPath(parentPath(canonicalSelf), "kit-native")
    for (name in arrayOf("bundled.h", "kitrt.o", "libkitcore.a", "libkitnative.a", "libasmjit.a", "link.flags")) {
        if (!isFile(joinPath(dir, name))) return linkError("missing runtime artifact: " + joinPath(dir, name))
    }
    val libs = ArrayList<String>()
    for (lib in archives) {
        if (lib.isEmpty() || !isFile(lib)) return linkError("missing static archive: $lib")
        val magic = toolReadFileRange(lib, 0L, 8)
        if (magic == null || !hasArchiveMagic(magic)) return linkError("invalid static archive: $lib")
        libs.add(absolutePath(lib))
    }
    val tmp = toolMakeTempDirectory() ?: return linkError("cannot create temporary directory")
    val result = try linkInWorkspace(dir, tmp, source, libs, program, request) catch {
        else -> {
            toolRemoveTree(tmp)
            return ex
        }
    }
    toolRemoveTree(tmp)
    return result
}
