FTLC ?= ftlc
OPT ?= -O3
CXXFLAGS ?= -std=gnu++23 $(OPT) -Wall -Isrc -Ithird_party/sqlite
SQLITE_FLAGS ?= -DSQLITE_ENABLE_FTS5 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_THREADSAFE=1
SQLITE_VER ?= 3550000
SQLITE_YEAR ?= 2026

BIN ?= build/pastebin.cgi
TEST_BIN ?= build/pastebin_tests
SQLITE_OBJ ?= build/sqlite3.o

LIB_SRCS := src/http_parse.cpp src/store.cpp src/render.cpp
APP_SRCS := $(LIB_SRCS) src/main.cpp
TEST_SRCS := $(LIB_SRCS) tests/pastebin_tests.cpp
HEADERS := src/http_parse.hpp src/store.hpp src/render.hpp

DEPLOY_DIR ?= $(HOME)/public_html/cgi-bin
DATA_DIR ?= $(HOME)/appdata/pastebin
TARGET_CGI ?= $(DEPLOY_DIR)/pastebin.cgi
CLI_DIR ?= $(HOME)/.local/bin
PORT ?= 8080

.PHONY: all build test check fetch-sqlite install install-cli dev clean

all: build

build: $(BIN)

$(SQLITE_OBJ): third_party/sqlite/sqlite3.c third_party/sqlite/sqlite3.h
	@mkdir -p build
	$(FTLC) $(OPT) $(SQLITE_FLAGS) -c third_party/sqlite/sqlite3.c -o $(SQLITE_OBJ)

$(BIN): $(APP_SRCS) $(HEADERS) $(SQLITE_OBJ)
	@mkdir -p build
	$(FTLC) $(CXXFLAGS) -o $(BIN) $(APP_SRCS) $(SQLITE_OBJ) -lpthread -lm
	chmod 755 $(BIN)

$(TEST_BIN): $(TEST_SRCS) $(HEADERS) $(SQLITE_OBJ)
	@mkdir -p build
	$(FTLC) $(CXXFLAGS) -o $(TEST_BIN) $(TEST_SRCS) $(SQLITE_OBJ) -lpthread -lm

test: $(TEST_BIN)
	./$(TEST_BIN)

check: third_party/sqlite/sqlite3.h
	$(FTLC) $(CXXFLAGS) -fsyntax-only $(APP_SRCS) tests/pastebin_tests.cpp

fetch-sqlite:
	@mkdir -p third_party/sqlite
	curl -fsSL https://sqlite.org/$(SQLITE_YEAR)/sqlite-amalgamation-$(SQLITE_VER).zip -o /tmp/sqlite-amalg.zip
	unzip -q -o -j /tmp/sqlite-amalg.zip \
		'sqlite-amalgamation-$(SQLITE_VER)/sqlite3.c' \
		'sqlite-amalgamation-$(SQLITE_VER)/sqlite3.h' \
		'sqlite-amalgamation-$(SQLITE_VER)/sqlite3ext.h' \
		-d third_party/sqlite
	rm -f /tmp/sqlite-amalg.zip

install: build install-cli
	mkdir -p $(DEPLOY_DIR) $(DATA_DIR) $(DATA_DIR)/files
	chmod 700 $(DATA_DIR) $(DATA_DIR)/files
	cp $(BIN) $(TARGET_CGI)
	chmod 755 $(TARGET_CGI)
	@echo "Installed CGI to $(TARGET_CGI)"
	@echo "Data dir (SQLite + files): $(DATA_DIR)"
	@echo "CLI helper: $(CLI_DIR)/bloop"

install-cli:
	mkdir -p $(CLI_DIR)
	cp bloop $(CLI_DIR)/bloop
	chmod 755 $(CLI_DIR)/bloop

# Local smoke test using Python's built-in CGI server
dev: build
	@mkdir -p build/dev_root/cgi-bin build/dev_data/files
	cp $(BIN) build/dev_root/cgi-bin/pastebin.cgi
	chmod 755 build/dev_root/cgi-bin/pastebin.cgi
	@echo "Serving at http://127.0.0.1:$(PORT)/cgi-bin/pastebin.cgi"
	PASTEBIN_DATA_DIR=$(CURDIR)/build/dev_data python3 -m http.server $(PORT) --cgi --bind 127.0.0.1 --directory build/dev_root

clean:
	rm -rf build
