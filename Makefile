# Convenience targets. The real build is CMake (see README.md); this drives it.
#   make                build the Release tree (build-rel)
#   make test           tiered, cached Debug + sanitizer check (tools/check.sh)
#   make test-full      unconditional full Debug + sanitizer check (--full --no-cache)
#   make kitc-next      build the next self-hosted kit generation with the current one,
#                       verify it (fixed point, examples, unit suite) and promote it; the
#                       previous generations are kept in stage/ (QUICK=1 skips the unit suite)
#   make kitc-rollback  make the previous generation current again
#   make kitc-list      list generations (* = current)
#   make kitc-seed      create a new generation from bootstrap/kit.kimg
#   make kitc-promote   update bootstrap/kit.kimg from the current generation
#   make kitc-prune     keep only the newest 5 generations (KEEP=N)
#   make iterate-report show local timing history and expected durations
#   make iterate-verified list locally archived verified compiler images
#   make iterate-stats  show local cache sizes
#   make iterate-prune  remove old cached results/blobs (keeps verified compilers)
# The current compiler is stage/current/kit.

KIT_BUILD ?= build-rel
KEEP ?= 5
export KIT_BUILD

.PHONY: all release test test-full hooks kitc-next kitc-rollback kitc-list kitc-seed kitc-promote kitc-prune \
	iterate-report iterate-verified iterate-stats iterate-prune

all: release

release:
	@[ -d $(KIT_BUILD) ] || cmake -S . -B $(KIT_BUILD) -DCMAKE_BUILD_TYPE=Release
	. tools/limits.sh && cmake --build $(KIT_BUILD) -j"$$JOBS"

test:
	@tools/check.sh

test-full:
	@tools/check.sh --full --no-cache

hooks:
	@tools/install-git-hooks.sh

kitc-next:
	@tools/kitc-gen.sh next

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
