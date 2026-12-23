# HomeBot Companion: install as a launchd service at a stable path (not this worktree).
DEST   ?= $(HOME)/HomeServer/Apps/homebot-companion
PYTHON ?= /opt/homebrew/bin/python3
PLIST  := $(HOME)/Library/LaunchAgents/com.homebot.companion.plist
UID    := $(shell id -u)

.PHONY: help test install restart uninstall logs status cinema-plugin

help:
	@echo "make test       run the hub tests"
	@echo "make install    copy to $(DEST), create .env with fresh tokens (once), load the launchd service"
	@echo "make restart    restart the service"
	@echo "make logs       tail the log"
	@echo "make uninstall  unload the service (keeps $(DEST))"

test:
	$(PYTHON) -m unittest -v test_companion test_v2_context test_plugins test_theme test_agents2

install:
	mkdir -p $(DEST)/bin $(DEST)/plugins
	cp $(filter-out test_%.py,$(wildcard *.py)) README.md plugins.example.json $(DEST)/
	cp bin/hb-* $(DEST)/bin/
	cp plugins/*.py $(DEST)/plugins/
	@if [ ! -f $(DEST)/.env ]; then \
	  umask 077; cp env.example $(DEST)/.env; \
	  $(PYTHON) -c 'import secrets,sys; p=sys.argv[1]; t=open(p).read(); t=t.replace("COMPANION_BOARD_TOKEN=", "COMPANION_BOARD_TOKEN="+secrets.token_urlsafe(24),1).replace("COMPANION_CINEMA_TOKEN=", "COMPANION_CINEMA_TOKEN="+secrets.token_urlsafe(24),1); open(p,"w").write(t)' $(DEST)/.env; \
	  echo "created $(DEST)/.env with new tokens"; \
	else echo "$(DEST)/.env exists, keeping it"; fi
	sed -e 's#@DEST@#$(DEST)#g' -e 's#@PYTHON@#$(PYTHON)#g' com.homebot.companion.plist.in > $(PLIST)
	-launchctl bootout gui/$(UID)/com.homebot.companion 2>/dev/null; sleep 1
	launchctl bootstrap gui/$(UID) $(PLIST)
	@echo "installed; log: $(DEST)/companion.log"

restart:
	launchctl kickstart -k gui/$(UID)/com.homebot.companion

uninstall:
	-launchctl bootout gui/$(UID)/com.homebot.companion
	rm -f $(PLIST)

logs:
	tail -n 50 -f $(DEST)/companion.log

status:
	launchctl print gui/$(UID)/com.homebot.companion | grep -E "state|pid|last exit" ; tail -n 5 $(DEST)/companion.log

# Cinema side: install the bridge as a private plugin of homebot-cinema (data/plugins/, gitignored)
# and switch it on with the cinema token. Takes effect when the cinema app restarts (~10 s outage),
# which this target does NOT do: run `~/HomeServer/homeserver.sh restart homebot-cinema` after.
CINEMA_DATA ?= $(HOME)/HomeServer/Apps/cinema/data
cinema-plugin:
	node --test cinema-plugin/companion/test/*.nt.js
	mkdir -p $(CINEMA_DATA)/plugins/companion
	cp -R cinema-plugin/companion/plugin.json cinema-plugin/companion/AGENTS.md cinema-plugin/companion/server $(CINEMA_DATA)/plugins/companion/
	$(PYTHON) scripts/enable_cinema_plugin.py $(CINEMA_DATA)/plugins.json $(DEST)/.env
