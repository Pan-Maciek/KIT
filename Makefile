# Convenience targets. The real build is CMake (see README.md); this drives it.
#   make                build the Release tree (build/release)
#   make debug|asan     build the Debug tree (build/) or the sanitizer tree (build/asan)
#   make test           tiered, cached Debug + sanitizer check (tools/check.sh)
#   make test-full      unconditional full Debug + sanitizer check (--full --no-cache)
#   make kitc-next      build the next self-hosted kit generation with the current one,
#                       verify it (fixed point, examples, unit suite) and promote it; the
#                       previous generations are kept in build/stage/ (QUICK=1 skips the unit
#                       suite; a no-op while the current generation matches the sources,
#                       FORCE=1 rebuilds anyway)
#   make clean          remove build/release, build/asan and the logs (keeps build/stage and the Debug tree)
#   make distclean      remove all of build/ (including the generations in build/stage)
#   make kitc-rollback  make the previous generation current again
#   make kitc-list      list generations (* = current)
#   make kitc-seed      create a new generation from bootstrap/kit.kimg
#   make kitc-promote   update bootstrap/kit.kimg from the current generation
#   make kitc-prune     keep only the newest 5 generations (KEEP=N)
#   make iterate-report show local timing history and expected durations
#   make iterate-verified list locally archived verified compiler images
#   make iterate-stats  show local cache sizes
#   make iterate-prune  remove old cached results/blobs (keeps verified compilers)
#   make extension      package editors/vscode into a .vsix (pnpm install + vsce)
#   make extension-install  install that .vsix into Cursor or VS Code
#                       (EDITOR=cursor|code to force a CLI; otherwise prefers cursor, then code)
# Everything generated lives under build/ (trees, build/stage, build/logs). The current
# compiler is build/stage/current/kit.

KIT_BUILD ?= build/release
KEEP ?= 5
FORCE ?=
EXT_DIR := editors/vscode
EXT_VERSION := $(shell node -p "require('./$(EXT_DIR)/package.json').version" 2>/dev/null)
EXT_VSIX := $(EXT_DIR)/kit-lang-$(EXT_VERSION).vsix
export KIT_BUILD

.PHONY: all release debug asan clean distclean test test-full hooks kitc-next kitc-rollback kitc-list kitc-seed \
	kitc-promote kitc-prune iterate-report iterate-verified iterate-stats iterate-prune extension extension-install

all: release

release:
	@tools/build.sh release

debug:
	@tools/build.sh debug

asan:
	@tools/build.sh asan

clean:
	rm -rf build/release build/asan build/logs

distclean:
	rm -rf build

test:
	@tools/check.sh

test-full:
	@tools/check.sh --full --no-cache

hooks:
	@tools/install-git-hooks.sh

kitc-next:
	@tools/kitc-gen.sh next $(if $(FORCE),--force)

kitc-rollback:
	@tools/kitc-gen.sh rollback

kitc-list:
	@tools/kitc-gen.sh list

kitc-seed:
	@tools/kitc-gen.sh seed

kitc-promote:
	@tools/kitc-gen.sh promote

kitc-prune:
	@tools/kitc-gen.sh prune $(KEEP)

iterate-report:
	@tools/iterate.py report

iterate-verified:
	@tools/iterate.py verified

iterate-stats:
	@tools/iterate.py cache-stats

iterate-prune:
	@tools/iterate.py prune

extension:
	@cd $(EXT_DIR) && pnpm install && pnpm run package

extension-install: extension
	@cli="$(EDITOR)"; \
	if [ -z "$$cli" ]; then \
		if command -v cursor >/dev/null 2>&1; then cli=cursor; \
		elif command -v code >/dev/null 2>&1; then cli=code; \
		else echo "neither cursor nor code found on PATH; set EDITOR=cursor|code" >&2; exit 1; fi; \
	fi; \
	echo "Installing $(EXT_VSIX) with $$cli"; \
	"$$cli" --install-extension "$(EXT_VSIX)"
