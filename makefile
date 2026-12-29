#
# FILE            makefile
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# corNgsiV2 is an API PLUGIN of the coraine broker - ngsiv2.so, dlopen'd on --apiPlugins ngsiv2: the NGSIv2 API
# on the broker's NGSI-LD entities. It lives in a repo of its own, as the bridges do.
#
#   make                 debug build (traces compiled in)
#   make BUILD=release   release build
#   make install         into $(PLUGIN_DIR) (/opt/seamware/plugins/api)
#   make di / ci         install / clean + install
#   make test            the functional tests (test/funcTests/cases), coraine on PATH
#   make unit            the unit tests (test/unit): no broker, no database
#   make coverage        the lines of each source file, and how many of them the unit and the functional tests ran
#
PLUGIN        = ngsiv2.so
CC           ?= gcc

#
# Built against the headers of the broker it is loaded into: the cor libs (corRest, corNgsild, corTree, ...) and
# coraine's own src/lib (plugin/ApiPlugin.h, the NGSI-LD service routines it calls), in the sibling layout every
# cor repo builds against. The broker is linked -rdynamic: everything the plugin calls resolves from the running
# process at dlopen, and the plugin links nothing.
#
COR_LIBS     ?= ..
CORAINE      ?= $(COR_LIBS)/coraine
PLUGIN_DIR   ?= /opt/seamware/plugins/api

INCLUDE       = -I$(COR_LIBS) -I$(CORAINE)/src/lib -I$(CORAINE)/src/plugins -Isrc

#
# -fvisibility=hidden: the .so exports apiRegister (src/v2Register.c) and its interface stamp apiPluginAbi, nothing else
#
CFLAGS        = -std=gnu11 -Wall -Werror -fPIC -fvisibility=hidden $(INCLUDE) -MMD -MP

BUILD        ?= debug

ifeq ($(BUILD),debug)
CFLAGS       += -g -O0 -DDEBUG -DCOR_T_ON
else
CFLAGS       += -g -O2
endif

SOURCES       = src/v2Register.c src/v2Entities.c src/v2EntityFromLd.c src/v2Headers.c src/v2Problem.c src/v2Q.c src/v2Geo.c src/v2Options.c src/v2Values.c src/v2Builtins.c src/v2OrderBy.c src/v2Types.c src/v2OpQuery.c src/v2Notify.c src/v2EntityToLd.c src/v2EntitiesWrite.c src/v2Subscriptions.c src/v2EntryPoint.c src/v2Jexl.c
OBJS          = $(SOURCES:.c=.o) $(ABI_OBJECT)
DEPS          = $(SOURCES:.c=.d)

#
# The API plugin interface stamp (coraine's doc/plugin-architecture.md, "The API plugin interface stamp"):
# coraine's tools/dbAbiStamp.sh --api - the one definition its CMake uses too - written into src/apiAbiStamp.h
# on every make, rewritten only when it changed. The plugin exports it (apiPluginAbi) from the broker's
# shared/apiPluginAbi.c, and apiRegister checks the broker's against it first: a plugin and a broker built
# against different headers (an older CorNgsild.h) refuse each other instead of corrupting memory.
#
ABI_STAMP_SH  = $(CORAINE)/tools/dbAbiStamp.sh
ABI_PLUGIN    = $(CORAINE)/src/plugins/shared/apiPluginAbi.c
ABI_OBJECT    = src/apiPluginAbi.o

all: $(PLUGIN)

$(PLUGIN): $(OBJS)
	$(CC) -shared $(OBJS) -o $(PLUGIN) -lm

#
# .flags holds the compile line the objects were built with: another one (BUILD=release after a debug build)
# rebuilds them
#
.flags: FORCE
	@echo '$(CFLAGS)' | cmp -s - $@ || echo '$(CFLAGS)' > $@

FORCE:

%.o: %.c .flags | $(CORAINE)/src/lib/plugin/ApiPlugin.h
	$(CC) $(CFLAGS) -c $< -o $@

src/apiAbiStamp.h: FORCE | $(CORAINE)/src/lib/plugin/ApiPlugin.h
	@test -x $(ABI_STAMP_SH) || { echo "no $(ABI_STAMP_SH) - the coraine checkout beside this repo is older than the API plugin interface stamp" >&2; exit 1; }
	@COR_LIBS=$(COR_LIBS) $(ABI_STAMP_SH) --api --header $@

$(ABI_OBJECT): $(ABI_PLUGIN) src/apiAbiStamp.h .flags
	$(CC) $(CFLAGS) -c $< -o $@

$(CORAINE)/src/lib/plugin/ApiPlugin.h:
	@echo "no $(CORAINE)/src/lib/plugin/ApiPlugin.h - clone coraine and the cor libs beside this repo, or name them: make COR_LIBS=<dir> CORAINE=<dir>" >&2
	@exit 1

install: all
	mkdir -p $(PLUGIN_DIR)
	cp -p $(PLUGIN) $(PLUGIN_DIR)/.$(PLUGIN).new && mv -f $(PLUGIN_DIR)/.$(PLUGIN).new $(PLUGIN_DIR)/$(PLUGIN)   # a rename: a running broker keeps the file it mapped

di: install
ci: clean install

CORTEST      ?= $(shell command -v corTest || echo $(COR_LIBS)/corTest/corTest)

test: all
	COR_TEST_NO_REAP=on $(CORTEST) --noColor

#
# The translations of q/mq and of the geo-query (src/v2Q.c, src/v2Geo.c) against the test vectors coraine's migration
# shares with them (its tools/migrate/v2Q.py is the same translation, in Python): both must give what each vector says
#
HARNESS       = test/vectors/v2QHarness

$(HARNESS): test/vectors/v2QHarness.c src/v2Q.c src/v2Geo.c
	$(CC) -std=gnu11 -Wall -Werror -g $(INCLUDE) $< -o $@ -Wl,--unresolved-symbols=ignore-all

vectors: $(HARNESS)
	python3 $(CORAINE)/tools/migrate/test/v2QTest.py --c $(HARNESS)

#
# The unit tests - test/unit/<source>Test.c, one program of them all with the plugin's own sources, the cor libs' archives,
# corBase's runner (corUnitTest.h: each test in a process of its own) and test/unit/broker.c, which stands in for the routines
# of coraine the plugin calls. v2Register.c is the one source left out: it needs the broker's interface stamp.
#
#   make unit                          build and run them; T="<text> ..." - only those with the text in <file>.<test>
#   make unit-san, make unit-valgrind  under the address and undefined-behaviour sanitizers, under valgrind
#
# Objects in obj/<UNIT_BUILD>, apart from the plugin's own: another build's flags never reach the plugin.
#
UNIT_BUILD   ?= debug
UNIT_DIR      = obj/$(UNIT_BUILD)
UNIT_SOURCES  = $(filter-out src/v2Register.c,$(SOURCES)) $(wildcard test/unit/*.c)
UNIT_OBJS     = $(UNIT_SOURCES:%.c=$(UNIT_DIR)/%.o) $(UNIT_DIR)/corUnitTest.o
UNIT_CFLAGS   = -std=gnu11 -Wall -Werror $(INCLUDE) -Itest/unit -MMD -MP -g -O0 -DDEBUG -DCOR_T_ON $(UNIT_EXTRA)
UNIT_LIB_DIRS = corNgsild corJsonld corRest corHttp corProm corPlugin corJson corTree corAlloc corLog corHash corBase
UNIT_LIBS     = $(foreach d,$(UNIT_LIB_DIRS),$(COR_LIBS)/$(d)/lib$(d).a)
UNIT_LDLIBS   = -lssl -lcrypto -lm -lpthread
UNIT_MOCKS    = $(shell awk -F', *' '/^COR_MOCK/ { print $$2 }' test/unit/mocks.h)

$(UNIT_DIR)/.flags: FORCE
	@mkdir -p $(UNIT_DIR)
	@echo '$(CC) $(UNIT_CFLAGS)' | cmp -s - $@ || echo '$(CC) $(UNIT_CFLAGS)' > $@

$(UNIT_DIR)/%.o: %.c $(UNIT_DIR)/.flags
	@mkdir -p $(@D)
	$(CC) $(UNIT_CFLAGS) -c $< -o $@

$(UNIT_DIR)/corUnitTest.o: $(COR_LIBS)/corBase/corUnitTest.c $(UNIT_DIR)/.flags
	$(CC) $(UNIT_CFLAGS) -D_GNU_SOURCE -c $< -o $@

$(UNIT_DIR)/unitTest: $(UNIT_OBJS) $(UNIT_LIBS)
	$(CC) $(UNIT_EXTRA) -o $@ $(UNIT_OBJS) -Wl,--start-group $(UNIT_LIBS) -Wl,--end-group $(UNIT_LDLIBS) $(UNIT_MOCKS:%=-Wl,--wrap=%)

unit: $(UNIT_DIR)/unitTest
	$(UNIT_DIR)/unitTest $(T)

unit-san:
	$(MAKE) UNIT_BUILD=san UNIT_EXTRA="-fsanitize=address,undefined -fno-sanitize-recover=undefined" T="$(T)" unit

unit-valgrind: $(UNIT_DIR)/unitTest
	valgrind -q --leak-check=full --errors-for-leak-kinds=definite,indirect --error-exitcode=9 $(UNIT_DIR)/unitTest $(T)

#
# coverage - the plugin built with gcov's counters in obj/covPlugin, the functional tests run on it, the unit tests built with
#            them in obj/cov, and the lines of both together, per source file (test/coverage.sh). The source with the count
#            of each line, "#####" on one nothing ran: obj/coverage/<source>.gcov
#
COV_PLUGIN    = obj/covPlugin/$(PLUGIN)
COV_OBJS      = $(SOURCES:%.c=obj/covPlugin/%.o) obj/covPlugin/apiPluginAbi.o
COV_CFLAGS    = -std=gnu11 -Wall -Werror -fPIC -fvisibility=hidden $(INCLUDE) -MMD -MP -g -O0 -DDEBUG -DCOR_T_ON --coverage

obj/covPlugin/%.o: %.c | $(CORAINE)/src/lib/plugin/ApiPlugin.h
	@mkdir -p $(@D)
	$(CC) $(COV_CFLAGS) -c $< -o $@

obj/covPlugin/apiPluginAbi.o: $(ABI_PLUGIN) src/apiAbiStamp.h
	@mkdir -p $(@D)
	$(CC) $(COV_CFLAGS) -c $< -o $@

$(COV_PLUGIN): $(COV_OBJS)
	$(CC) -shared --coverage $(COV_OBJS) -o $@ -lm

coverage: $(COV_PLUGIN)
	$(MAKE) UNIT_BUILD=cov UNIT_EXTRA=--coverage obj/cov/unitTest
	find obj/cov obj/covPlugin -name '*.gcda' -delete
	obj/cov/unitTest > obj/cov/unit.log || { cat obj/cov/unit.log; exit 1; }
	COR_TEST_NO_REAP=on V2_PLUGIN=$(CURDIR)/$(COV_PLUGIN) $(CORTEST) --noColor > obj/covPlugin/test.log 2>&1 || { cat obj/covPlugin/test.log; exit 1; }
	@test/coverage.sh $(SOURCES)

clean:
	rm -f src/*.o src/*.d src/apiAbiStamp.h *.so *~ .flags $(HARNESS)
	rm -f $(wildcard obj/*/.flags obj/*/*.* obj/*/unitTest obj/*/src/* obj/*/test/unit/*)

-include $(DEPS) $(UNIT_OBJS:.o=.d) $(COV_OBJS:.o=.d)

.PHONY: all install di ci clean test unit unit-san unit-valgrind coverage vectors FORCE
