package driver

import kit.core.*

// What went wrong when reading a manifest, a bundle or a project: a complete
// message for the user, such as `kit.toml:3: error: key 'name' is defined twice`.
error class DriverError(val message: String)
