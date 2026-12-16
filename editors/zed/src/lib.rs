use zed::settings::LspSettings;
use zed_extension_api as zed;

struct KitExtension;

impl zed::Extension for KitExtension {
    fn new() -> Self {
        Self
    }

    fn language_server_command(
        &mut self,
        _language_server_id: &zed::LanguageServerId,
        worktree: &zed::Worktree,
    ) -> zed::Result<zed::Command> {
        let binary = LspSettings::for_worktree("kit-lsp", worktree)
            .unwrap_or_default()
            .binary;
        let (path, arguments) =
            binary.map_or((None, None), |binary| (binary.path, binary.arguments));

        let command = path.or_else(|| worktree.which("kit")).ok_or_else(|| {
            "Kit executable was not found on PATH. Install Kit or set lsp.kit-lsp.binary.path."
                .to_string()
        })?;

        Ok(zed::Command {
            command,
            args: arguments.unwrap_or_else(|| vec!["lsp".to_string()]),
            env: worktree.shell_env(),
        })
    }
}

zed::register_extension!(KitExtension);
