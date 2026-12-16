package kit.core

// The root of every error (docs/design/errors.md): `error object` and `error class`
// declarations extend it, and no other class can.

/// The root trait of every error value (`docs/design/errors.md`). `error object`
/// and `error class` declarations implement it; no other class can.
trait Error
