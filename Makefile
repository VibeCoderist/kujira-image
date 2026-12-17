# Simple Linux build & install wrapper around CMake.
#
# Usage:
#   make                        Build Kujira Image (Release) into build/
#   make test                   Build and run unit tests
#   sudo make install           Install to /usr/local (override with PREFIX=...)
#   make install PREFIX=~/.local  Install for current user (no root needed)
#   sudo make uninstall         Remove installed files
#   make snap                   Build .snap package (requires snapcraft)
#   make snap-clean             Clean snapcraft build artifacts
#   make clean                  Remove build/

PREFIX     ?= /usr/local
DESTDIR    ?=
BUILD_DIR  ?= build
BUILD_TYPE ?= Release
BINDIR      = $(DESTDIR)$(PREFIX)/bin
DATADIR     = $(DESTDIR)$(PREFIX)/share
KUJIRADIR   = $(DATADIR)/kujira
APPSDIR     = $(DATADIR)/applications
ICONSDIR    = $(DATADIR)/icons/hicolor/256x256/apps
DOCDIR      = $(DATADIR)/doc/kujira

CMAKE_GEN  := $(shell command -v ninja >/dev/null 2>&1 && echo "-G Ninja")
NPROC      := $(shell nproc 2>/dev/null || echo 4)

.PHONY: all build configure test install uninstall snap snap-clean clean

all: build

configure:
	cmake -B $(BUILD_DIR) $(CMAKE_GEN) -DCMAKE_BUILD_TYPE=$(BUILD_TYPE)

build:
	@if [ ! -f "$(BUILD_DIR)/CMakeCache.txt" ]; then \
		cmake -B $(BUILD_DIR) $(CMAKE_GEN) -DCMAKE_BUILD_TYPE=$(BUILD_TYPE); \
	fi
	cmake --build $(BUILD_DIR) -j$(NPROC)

$(BUILD_DIR)/kujira:
	$(MAKE) build

test: build
	ctest --test-dir $(BUILD_DIR) --output-on-failure

install: $(BUILD_DIR)/kujira
	install -Dm755 $(BUILD_DIR)/kujira $(BINDIR)/kujira
	install -dm755 $(KUJIRADIR)/lang
	install -m644 assets/lang/*.lang $(KUJIRADIR)/lang/
	install -dm755 $(APPSDIR)
	sed -e 's|^Exec=kujira |Exec=$(PREFIX)/bin/kujira |' \
	    -e 's|^TryExec=kujira$$|TryExec=$(PREFIX)/bin/kujira|' \
	    assets/linux/kujira.desktop > $(APPSDIR)/kujira.desktop
	chmod 644 $(APPSDIR)/kujira.desktop
	install -Dm644 assets/linux/kujira.png $(ICONSDIR)/kujira.png
	install -dm755 $(DOCDIR)/LICENSES
	install -m644 LICENSE THIRD_PARTY_LICENSES.md README.md $(DOCDIR)/
	install -m644 LICENSES/* $(DOCDIR)/LICENSES/
	@if [ -z "$(DESTDIR)" ]; then \
		if command -v update-desktop-database >/dev/null 2>&1; then \
			update-desktop-database -q $(APPSDIR) || true; \
			[ -f "$(APPSDIR)/mimeinfo.cache" ] && chmod 644 "$(APPSDIR)/mimeinfo.cache" || true; \
		fi; \
		command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t -f $(DATADIR)/icons/hicolor || true; \
		if [ -n "$$SUDO_USER" ]; then \
			su - "$$SUDO_USER" -c 'command -v kbuildsycoca6 >/dev/null 2>&1 && kbuildsycoca6 || (command -v kbuildsycoca5 >/dev/null 2>&1 && kbuildsycoca5) || true' >/dev/null 2>&1 || true; \
		else \
			command -v kbuildsycoca6 >/dev/null 2>&1 && kbuildsycoca6 || (command -v kbuildsycoca5 >/dev/null 2>&1 && kbuildsycoca5) || true; \
		fi; \
	fi
	@echo "Installed Kujira Image to $(DESTDIR)$(PREFIX)"

uninstall:
	rm -f $(BINDIR)/kujira
	rm -f $(APPSDIR)/kujira.desktop
	rm -f $(ICONSDIR)/kujira.png
	rm -rf $(KUJIRADIR) $(DOCDIR)
	@if [ -z "$(DESTDIR)" ]; then \
		if command -v update-desktop-database >/dev/null 2>&1; then \
			update-desktop-database -q $(APPSDIR) || true; \
			[ -f "$(APPSDIR)/mimeinfo.cache" ] && chmod 644 "$(APPSDIR)/mimeinfo.cache" || true; \
		fi; \
		command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t -f $(DATADIR)/icons/hicolor || true; \
		if [ -n "$$SUDO_USER" ]; then \
			su - "$$SUDO_USER" -c 'command -v kbuildsycoca6 >/dev/null 2>&1 && kbuildsycoca6 || (command -v kbuildsycoca5 >/dev/null 2>&1 && kbuildsycoca5) || true' >/dev/null 2>&1 || true; \
		else \
			command -v kbuildsycoca6 >/dev/null 2>&1 && kbuildsycoca6 || (command -v kbuildsycoca5 >/dev/null 2>&1 && kbuildsycoca5) || true; \
		fi; \
	fi
	@echo "Uninstalled Kujira Image from $(DESTDIR)$(PREFIX)"

snap:
	@command -v snapcraft >/dev/null 2>&1 || { echo "error: snapcraft not found (sudo snap install snapcraft --classic)" >&2; exit 1; }
	@if command -v lxd >/dev/null 2>&1 && id -nG 2>/dev/null | grep -qw lxd; then \
		snapcraft pack; \
	else \
		snapcraft pack --destructive-mode; \
	fi

snap-clean:
	@command -v snapcraft >/dev/null 2>&1 || { echo "error: snapcraft not found" >&2; exit 1; }
	@if command -v lxd >/dev/null 2>&1 && id -nG 2>/dev/null | grep -qw lxd; then \
		snapcraft clean; \
	else \
		snapcraft clean --destructive-mode; \
	fi

clean:
	rm -rf $(BUILD_DIR)
