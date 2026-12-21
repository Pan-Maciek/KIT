# Standard library

The standard library lives in `std/kit/<package>/` and `std/test/`. Each file declares its package,
and every file imports the packages it uses (`import kit.collection.*`). Scalar types, `String`, `Any`
and `println` are builtins and need no import. Language rules are in [reference.md](reference.md).
Adding a file or a declaration is covered in [changes.md](../changes.md#change-the-standard-library).

| Package | Location | Contents |
|---|---|---|
| `kit.core` | `std/kit/core/` | Root types, `String`, `StringBuilder`, conversions, math, exceptions |
| `kit.collection` | `std/kit/collection/` | Lists, maps, sets, deques, priority queues, counters, grids, `Result` |
| `kit.text` | `std/kit/text/` | ASCII helpers |
| `kit.io` | `std/kit/io/` | Printing, stdin, files, `ByteBuffer` |
| `kit.json` | `std/kit/json/` | JSON values, builders and parser |
| `kit.toml` | `std/kit/toml/` | Small TOML parser (tables, strings, integers, booleans, inline tables) |
| `kit.zip` | `std/kit/zip/` | Deterministic stored-entry ZIP writer/reader and CRC-32 |
| `kit.console` | `std/kit/console/` | Terminal output, styles, command-line apps, shell completion |
| `kit.native` | `std/kit/native/` | Native (C) buffers, pointers and handles |
| `kit.test` | `std/test/` | Assertions, visible to test builds only |

std is one module. It is compiled once, when kit is built, into a module part that every program links
with, and programs are type-checked against its sources. Removing unused std code at link time is not
done yet.

## kit.core

- **Ordering.** `Comparable<T>` declares `operator fun compareTo(other: T): Ordering`.
  The signed `Int8` enum has entries `Less = -1`, `Equal = 0` and `Greater = 1`.
  `then { ... }` evaluates the next comparison only on a tie. `reversed()` swaps
  less and greater. `String` implements `Comparable<String>` in UTF-8 byte order.
  Built-in integer types, `Char`, `Boolean` and `Double` provide the same method directly.
  Primitive types cannot yet satisfy nominal trait bounds. `false` precedes `true`.
  `Double.compareTo` puts NaNs last and ties them with one another. Primitive relational
  operators retain their usual floating-point behavior.

- **Root types.** `Any` (the root trait of every class and of every reference type), `ValueType` (the
  marker trait of structs), `Tuple` (formats tuples), `Error` (the root of error values) and `Exception`
  with `message`, `cause` (set with `causedBy`) and `stackTrace`.
- **Exceptions.** `IllegalArgumentException`, `IllegalStateException`, `IndexOutOfBoundsException`,
  `NullPointerException`, `ClassCastException`, `ArithmeticException`, `PanicException`,
  `UnhandledErrorException`. Preconditions: `require(condition[, message])`, `check(condition[, message])`,
  `panic(message)`, and `TODO()` / `TODO(reason)`, which return `Nothing` and panic "not implemented".
- **`String`** is a class backed by a byte array. `length` is the UTF-8 byte count; also `isEmpty()`,
  `isNotEmpty()`, `byteAt(i)`, `toByteArray()`, `equals`, `compareTo`, `hashCode`, `plus`, `substring(start[, end])`,
  `startsWith`, `endsWith`, `removePrefix`, `removeSuffix`, `replace(old, new)` (non-overlapping; `old` must
  be non-empty), `indexOf` / `lastIndexOf` (a `Char`, a `String` or a `UByte` byte, optionally from an
  offset), `contains` (a `String` or `Char`), `substringBefore` / `substringAfter` and `...Last` (a `Char`
  or `String` delimiter, optionally with a missing-delimiter value), `repeat(n)`, ASCII-only
  `toLowerCase()` / `toUpperCase()`, `trim()` / `trimStart()` / `trimEnd()` (ASCII whitespace),
  `split(separator)` (a `Char` or a non-empty `String`; empty fields kept), `splitWhitespace()` (no empty
  fields), and `lines()` (CRLF, LF or CR; a final terminator adds no empty line). `==`, `!=`, `+` and
  `when` on strings are built in. `substring` with an index inside a UTF-8 character throws
  `IllegalArgumentException`.
- **`StringBuilder`** (`withCapacity(n)` reserves `n` bytes): `append` of a `String` (or a UTF-8 byte range
  `append(s, start, end)` copied without a temporary substring), `Int`, `Long`, `UInt`, `ULong`, `Double`,
  `Boolean` or `Char`; `appendByte`; `appendJoined`.
- **Conversions.** `stringOf(x)` for a primitive (an `Int8` prints as a number), `byteToString`,
  `stringFromBytes` (`InvalidUtf8!String`), `isValidUtf8`, `doubleToBits`, `joinToString(parts, separator)`,
  and `parseInt` / `parseUnsignedInt` / `parseLong` / `parseUnsignedLong` / `parseDouble` (`ParseError!T`,
  where `error set ParseError = { InvalidNumber, NumberOverflow }`). The whole text must be a number with
  an optional sign, so `""`, `"-"` and `"12x"` are `InvalidNumber`; the `parseUnsigned*` functions take
  decimal digits only, with no sign. A value outside the type's range is `NumberOverflow`. A `Double` too
  small to represent is 0.
- **Bits.** `popcount()`, `leadingZeros()` and `trailingZeros()` on `Int`, `UInt`, `Long` and `ULong`.
- **Hashing.** `hashBytes(bytes, start, len)` is the hash of a range of bytes, equal to `hashCode()` of the
  `String` made of them (64-bit rapidhash, the same in every run; `String` does not cache it). `Fnv1a64.hash(bytes)` is the 64-bit FNV-1a hash of a byte array; `hashZeroed(bytes, from, to)`
  reads a range as zero, and `offset` / `step(h, byte)` let streaming callers continue a hash incrementally.
- **Math.** `min(a, b)` and `max(a, b)` for the numeric types.
- **`Lazy<T>`** / `lazy { ... }`: a property delegate that runs its initializer on the first read and
  keeps the result (also `null`): `val config by lazy { load() }`. It is a struct, stored inline in the
  object, and drops the initializer after running it. `isInitialized()` says whether it has run.
- **Primitives** are classes declared by std (`class Int { fun toString(): String = ... }`), so each has
  `toString()`, `hashCode()` and `equals()`.

## kit.collection

- **`List`** (`List` / `MutableList` / `ArrayList`). `List` requires only `size()` and `get(index)`. It
  provides `isEmpty`, `isNotEmpty`, `indexOf`, `contains`, `toArray`, `first`, `last`, `getOrNull`,
  `firstOrNull`, `lastOrNull`, and the higher-order `forEach`, `map`, `filter`, `any`, `all`, `none`,
  `fold`, `indexOfFirst` and stable bottom-up merge `sortedWith(compare)` (`(T, T) -> Ordering`),
  which an implementation may override. `map` and `filter` return `List` and fail with the errors of their
  function argument, stopping at the first one: `try paths.map { try readFile(it) }`.
  Each has an error parameter, so an override declares it too:
  `override fun <R, error E = {}> map(transform: (T) -> E!R): E!List<R>`. `MutableList` adds `addAll`,
  `remove(element)`, `pop` and stable in-place bottom-up merge `sortWith(compare)` (O(n log n)
  time, O(n) temporary memory; `ArrayList` overrides it with direct array access). `ArrayList.withCapacity(n)`
  reserves space. Use `items.sortWith { a, b -> a.key.compareTo(b.key) }` for ascending order.
  Return `Ordering.Equal` to keep tied elements in their original order.
- **`Map`** (`Map` / `MutableMap` / `HashMap`): `get` returns `V?`, `entries()` of `MapEntry`s,
  `containsValue`, `forEach`, `any`, `all`, `none`, and `MutableMap.getOrPut(key) { ... }`.
- **`Set`** (`Set` / `MutableSet` / `HashSet`): the same higher-order methods, plus `toList`.
- **`Deque`** (`Deque` / `MutableDeque` / `ArrayDeque`): `first`, `last`, `firstOrNull`, `lastOrNull`,
  `addFirst`, `addLast`, `add`, `removeFirst`, `removeLast` (and their `...OrNull` forms), and `clear`, all
  O(1) at both ends.
- **`PriorityQueue<T>`**: a binary heap ordered by a `(T, T) -> Boolean` "comes before" function passed to
  its constructor. `add`, `peek`, `remove` / `removeOrNull`, `size`, `isEmpty` / `isNotEmpty`, `clear`.
- **`Counter<T>`**: a mutable frequency table of non-negative counts. `add`, `addAll`, `remove`, `clear`,
  `size`, `total`, `keys`, `entries`, `get` / `set` / `contains` operators (`c[x]`, `c[x] = n`, `x in c`), and
  `topK` / `bottomK`. `get` gives 0 for an absent key.
- **`Grid<T>`**: a fixed rectangular 2D array with `width`, `height`, `size`, `inBounds`, `fill`, and
  bounds-checked `grid[row, col]` get and set.
- **`BitSet`**: a fixed-capacity packed set of non-negative `Int` indices, with its words stored inline in the object. `capacity`, `size`,
  `isEmpty` / `isNotEmpty`, `x in bits`, `set(i)` / `set(i, value)`, `clear(i)`, `setAll`, `clearAll`, `copy`, `copyFrom`,
  `toList` (set bits ascending), and in-place `unionWith`, `intersectWith`, `andNot` (same capacity required).
- **`Result<T, error E>`**: a fallible call's outcome as a value. `resultOf { try f() }` runs a function and
  keeps its result or its error; `resultOk(value)` and `resultErr(e)` build one directly. Members: `isOk()`,
  `isError()`, `valueOrNull()`, `errorOrNull()` and `unwrap()` (fails with the stored error). A success
  holding `null` is not a failure. `T` cannot be `Unit`.
- There is no `Pair`: use a tuple.

## kit.text

ASCII helpers, each taking a `Char` or an `Int`: `isAsciiDigit`, `isAsciiLetter`, `isAsciiLetterOrDigit`,
`isAsciiHexDigit`, `isAsciiIdentStart`, `isAsciiIdentPart`, and `hexDigitValue`.

## kit.io

- **Output and input.** `print` (takes only a `String`), `eprint`, `eprintln`, `flushStdout`,
  `readStdin`, `readStdinAll`, `readStdinText`. `println` is a builtin that accepts any value a string
  template accepts (primitives, `String`, `null`, objects, structs and enums, nullable or not).
- **Process and directories.** `exitProcess(code)`, `currentDir()`, `absolutePath(path)`, `isFile(path)`,
  `isDirectory(path)`, `canonicalPath(path)`, `listDirectory(path)` (`IoError!List<DirEntry>`, sorted by
  name; a symlink to a directory is not one).
- **Files.** `readFileBytes` (`IoError!Array<UByte>`), `readFileText` (`IoError!String`; a file that is
  not UTF-8 gives `InvalidUtf8`), `writeFile` (`IoError!Unit`, of a `String` or an array of `UByte`), and
  `File`, whose `readBytes`, `readText`, `writeBytes` and `writeText` do the same.
  The errors form `error set IoError = { NotFound, PermissionDenied, IsDirectory, NotDirectory,
  InvalidUtf8, IoFailure }`; `IoFailure(path, message)` covers any other failure. Where the reason does
  not matter, write `try? readFileText(path) ?: default`.
- **`ByteBuffer`**: `withCapacity(n)` (zero is valid; a negative capacity throws `IllegalArgumentException`),
  `put` of a `UByte`, little-endian `putUShort`, `putUInt`, `putULong`, `putAll`, `clear()` (keeps the
  allocation), and `toImmutableArray()`. Arrays of `UByte` have `readUShort`, `readUInt`, `readULong` and
  `copyOfRange`.
- **Paths.** Pure text helpers: `joinPath(dir, path)`, `fileName(path)`, `parentPath(path)`,
  `hasExtension(path, extension)` and `normalizePath(path)`.

## kit.json

`parseJson` (`JsonParseError` on failure) gives a `JsonValue`, a sealed trait with the JSON value
classes. `JsonObject()` and `JsonArray()` build values. `JsonArray.items` and `JsonObject.entries` are
read-only `List` views, and `addAll` appends existing values.

## kit.toml

`parseToml(text, filename)` (`TomlError!TomlDocument` on failure) parses the subset used by `kit.toml`:
`[table]` headers, `key = value` with string, integer, boolean, string-array and inline-table values,
and `#` comments. `TomlDocument` is a `SortedMap` of tables (`""` holds keys before any header) to
`SortedMap<TomlValue>`; values are `TomlString`, `TomlInteger`, `TomlBoolean`, `TomlArray` and
`TomlInlineTable`. `SortedMap.keys` iterates in byte order.

## kit.zip

- **`ZipEntry(name, data)`** and `validEntryName(name)`, which accepts relative '/'-separated names
  without `.`/`..` parts, backslashes, colons or control bytes.
- **`writeZip(entries)`** makes a deterministic, uncompressed archive with fixed timestamps.
  **`readZip(bytes)`** returns entries in central-directory order and rejects encryption, compression,
  data descriptors, zip64, duplicate or unsafe names, out-of-bounds records and checksum mismatches,
  failing with `ZipError`. `crc32(bytes)` computes the checksum.

## kit.console

`import kit.console.*`. Prompts are not implemented yet ([console design](../design/console.md)).

- **Terminal.** `isTty(fd)`, `terminalWidth(fd): Int?`, `getEnv(name): String?`, `setEcho(on)`,
  `readLine(): String?`.
- **Styles.** `Style` is immutable. The top-level `plain`, `bold`, `dim`, `underline`, `red`, `green`, and
  the other colours are styles; combine them with `+`, and render with `Style.render(s)`. `Color` names the colours.
- **Colour policy.** `ColorMode` (`Auto`, `Always`, `Never`; `parseColorMode`) and `colorEnabled(...)`,
  which honours `--color`, `NO_COLOR`, `CLICOLOR_FORCE`, `TERM=dumb`, and whether the stream is a terminal.
- **Streams.** `out` and `err` are `Stream`s: `isTty`, `width` (80 when unknown), a mutable `mode`,
  `usesColor()`, `paint(style, s)`, the shortcuts `out.green("ok")`, `print`, `println`, and `wrap(text, indent)`.
- **Command-line apps.** Declare arguments with `flag(name, about)`, `option(name, about, parser)` and
  `positional(name, about, parser)`. The parsers are `stringValue`, `intValue`, `longValue`,
  `doubleValue`, `pathValue`, `boolValue`, `intRange(min, max)` and `choiceValue(names, values)`. Chain
  `.short(c)`, `.default("text")`, `.required()` and `.many()`.
- **Command trees.** `Command("kit", "about").version("1")`, with `.args(arrayOf(a, b))` (or `.arg(a)`),
  `.example(...)` and `.action { m -> ... m.get(a) ... }`. Compose commands as values: build each one, then
  `root.subcommand(child)` or `root.subcommands(arrayOf(c1, c2))`, which return the parent.
  `root.subcommand(name, about)` creates and returns the child. Attaching a command twice, into itself, or
  under a duplicate name or alias throws `IllegalArgumentException`.
- **Running.** `exitProcess(root.run(args))`. `run` parses the arguments, prints help (`-h`, `--help`,
  `help CMD`), the version and usage errors (with did-you-mean), and returns the status: 0, or 2 for a usage
  error. `--color=auto|always|never` is built in. `root.parse(args)` is the pure form, returning
  `UsageError!ParseOutcome`.
- **Shell completion.** `root.completions()` (call it last, on the root) adds `completions bash|zsh|fish`,
  which prints a script generated from the command tree. Each argument can give a value hint with
  `.hint(ValueHint.File | Dir | None)`, `.choices(arrayOf(...))`, or `.complete { prefix -> ArrayList<String> }`,
  which the script calls back through the hidden `PROGRAM __complete -- WORDS...`. A `choiceValue`
  parser exposes its names itself. The pure forms are `completionScript(root, shell)` and
  `completeWords(root, words)`.

## kit.native

Rules for `@C` functions and native pointers are in [reference.md §1](reference.md#1-files-packages-visibility-globals).

- **`NativeBuffer`**: a fixed-size buffer of native memory. `fromCString(text)`, `readCString()`,
  `copyFrom(array, offset)`, `copyInto(array, offset)`, `size`, `close()`.
- **`NativePtr<T>`**: an opaque C resource, typed by its tag `T`. A `null` result means C returned `NULL`.
- **`NativeHandle<T>`**: owns a pointer that C transferred to Kit. `NativeHandle.adopt(ptr, destroy)`,
  `use { p -> ... }`, `ptr`, `close()` (cleanup runs at most once), `release()`, `isClosed`.

## kit.test

Test assertions, visible only to test builds (`kit test`, `--with-tests`) as the `std-test` module.
`assertThat(x)` gives an assertion whose checks depend on the type of `x`:

| `assertThat(x)` where `x` is | checks |
|---|---|
| `Int`, `Long`, `UInt`, `ULong`, `Double` | `isEqualTo`, `isNotEqualTo`, `isGreaterThan`, `isLessThan` |
| `Boolean` | `isEqualTo`, `isTrue`, `isFalse` |
| `Char` | `isEqualTo`, `isNotEqualTo` |
| `String`, `String?` | `isEqualTo`, `isNotEqualTo`, `isNull`, `isNotNull`, `isEmpty`, `contains`, `startsWith`, `endsWith` |
| anything else | `isEqualTo`, `isNotEqualTo` (with `==`; the values are not printed) |

`assertThat` is [overloaded](overloading.md), and each result implements `Assert<T>`.
`assertThat(result)` of a `Result<T, error E>` gives a `ResultAssert`: `isOk()` returns the value and
`isError()` the error (each fails the test otherwise), and `hasValue(v)` and `hasError(e)` compare it.
`assertThrows { ... }` runs the body, which must throw, and returns the `Exception`; a body that returns
normally fails the test.
