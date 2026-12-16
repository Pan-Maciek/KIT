import kit.io.*

import kit.core.*

fun cmdLsp(args: Array<String>) {
    if (args.size > 2 || args.size == 2 && args[1] != "--stdio") {
        eprintln("usage: kit lsp [--stdio]")
        exitProcess(2)
    }
    LspServer().runStdio()
}
