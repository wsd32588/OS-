# Keep .gitignore patterns compatible with rsync --exclude-from (no ! rules).
SYNC_EXCLUDES = --exclude='.git' --exclude-from="$(CURDIR)/.gitignore"

sync:
	@mkdir -p "$(SYNC_DEST)"
	rsync -av $(SYNC_EXCLUDES) "$(CURDIR)/" "$(SYNC_DEST)/"
	@echo "[+] Synced source files to $(SYNC_DEST)"

sync-dry-run:
	rsync -av --dry-run --stats $(SYNC_EXCLUDES) "$(CURDIR)/" "$(SYNC_DEST)/"

# Optional local analysis: does not participate in kernel/test builds.
ARCHITECTURE_SCOPE ?= kernel
ARCHITECTURE_PYTHON ?= .cache/architecture/venv/bin/python
.PHONY: architecture-install architecture architecture-libclang architecture-uml architecture-joern architecture-test
architecture-install:
	python3 tools/architecture/install.py

architecture: architecture-libclang architecture-uml architecture-joern

architecture-libclang:
	$(ARCHITECTURE_PYTHON) tools/architecture/analyze.py libclang --scope $(ARCHITECTURE_SCOPE)

architecture-uml:
	$(ARCHITECTURE_PYTHON) tools/architecture/analyze.py uml --scope $(ARCHITECTURE_SCOPE)

architecture-joern:
	$(ARCHITECTURE_PYTHON) tools/architecture/analyze.py joern --scope $(ARCHITECTURE_SCOPE)

architecture-test:
	$(ARCHITECTURE_PYTHON) -B tools/architecture/test_analyze.py
	$(ARCHITECTURE_PYTHON) -B tools/architecture/test_export.py

.PHONY: architecture-export
architecture-export:
	$(ARCHITECTURE_PYTHON) -B tools/architecture/export.py --scope $(ARCHITECTURE_SCOPE)
