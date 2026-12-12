PYTHON ?= python3
HOST ?= 127.0.0.1
PORT ?= 8080

.PHONY: run test
run:
	$(PYTHON) -m dara_api --host "$(HOST)" --port "$(PORT)"

test:
	$(PYTHON) -m unittest discover -s tests -v
