# Convenience targets. The real build is CMake (see README.md); this drives it.
#   make                build the Release tree (build-rel)
#   make test           Debug build + ctest, then the sanitizer build + ctest
#   make kitc-next      build the next self-hosted kitc generation with the current one,
#                       verify it (fixed point, examples, unit suite) and promote it; the
#                       previous generations are kept in stage/ (QUICK=1 skips the unit suite)
#   make kitc-rollback  make the previous generation current again
#   make kitc-list      list generations (* = current)
#   make kitc-seed      create a new generation from bootstrap/kitc.kir
#   make kitc-promote   update bootstrap/kitc.kir from the current generation
#   make kitc-prune     keep only the newest 5 generations (KEEP=N)
# The current compiler is stage/current/kitc.

KIT_BUILD ?= build-rel
KEEP ?= 5
export KIT_BUILD

.PHONY: all release test kitc-next kitc-rollback kitc-list kitc-seed kitc-promote kitc-prune

all: release

release:
	@[ -d $(KIT_BUILD) ] || cmake -S . -B $(KIT_BUILD) -DCMAKE_BUILD_TYPE=Release
	cmake --build $(KIT_BUILD) -j

test:
	cmake --build build -j && ctest --test-dir build -j8
	cmake --build build-asan -j && ctest --test-dir build-asan -j8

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
